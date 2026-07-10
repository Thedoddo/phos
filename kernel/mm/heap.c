/* heap.c — Kernel heap backed by an adapted liballoc + the PMM.
 *
 * liballoc original: https://github.com/blanham/liballoc
 * Author: Durand (public-domain / MIT)
 * Adaptations for phOS x86_64:
 *   - All pointer arithmetic uses uintptr_t (not unsigned int) for 64-bit safety.
 *   - boundary_tag.size and .real_size use size_t.
 *   - Functions renamed: malloc→kmalloc, free→kfree, calloc→kcalloc,
 *     realloc→krealloc.
 *   - Lock/unlock hooks use no-ops (single-threaded kernel for now).
 *   - liballoc_alloc / liballoc_free backed by the PMM.
 */

#include <kernel.h>
#include <mm/pmm.h>
#include <mm/heap.h>

/* ── liballoc hooks ──────────────────────────────────────────────────────── */

static uint64_t s_heap_rflags;
static int s_heap_lock_depth = 0;

static int liballoc_lock(void) {
    uint64_t rflags;
    __asm__ volatile("pushfq; pop %0" : "=r"(rflags));
    cpu_disable_interrupts();
    if (s_heap_lock_depth++ == 0) {
        s_heap_rflags = rflags;
    }
    return 0;
}

static int liballoc_unlock(void) {
    if (--s_heap_lock_depth == 0) {
        if (s_heap_rflags & (1ULL << 9)) {
            cpu_enable_interrupts();
        }
    }
    return 0;
}

static void *liballoc_alloc(int pages) {
    void *phys = pmm_alloc_pages((uint64_t)pages);
    return phys ? PHYS_TO_VIRT(phys) : NULL;
}

static int liballoc_free(void *ptr, int pages) {
    void *phys = (void *)(uintptr_t)VIRT_TO_PHYS(ptr);
    pmm_free_pages(phys, (uint64_t)pages);
    return 0;
}

/* ── liballoc internals ──────────────────────────────────────────────────── */

#define LIBALLOC_MAGIC   0xc001c0deUL
#define MAXCOMPLETE      5
#define MAXEXP           32
#define MINEXP           8
#define MODE_BEST        0
#define MODE             MODE_BEST

struct boundary_tag {
    unsigned long        magic;
    size_t               size;        /* requested allocation size        */
    size_t               real_size;   /* total block size (incl. header)  */
    int                  index;       /* free-list bucket index, -1=inuse */
    struct boundary_tag *split_left;
    struct boundary_tag *split_right;
    struct boundary_tag *next;
    struct boundary_tag *prev;
};

static struct boundary_tag *l_freePages[MAXEXP];
static int                  l_completePages[MAXEXP];
static int                  l_initialized = 0;
static const int            l_pageSize    = 4096;
static const int            l_pageCount   = 16;   /* min pages per call */

/* Returns the highest power-of-two exponent e such that 2^e <= size. */
static inline int getexp(size_t size) {
    if (size < (size_t)(1u << MINEXP)) return -1;
    int shift = MINEXP;
    while (shift < MAXEXP) {
        if ((size_t)(1ULL << shift) > size) break;
        shift++;
    }
    return shift - 1;
}

static void *la_memset(void *s, int c, size_t n) {
    unsigned char *p = (unsigned char *)s;
    for (size_t i = 0; i < n; i++) p[i] = (unsigned char)c;
    return s;
}

static void *la_memcpy(void *dst, const void *src, size_t n) {
    unsigned char       *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

/* ── Free-list management ────────────────────────────────────────────────── */

static void insert_tag(struct boundary_tag *tag, int index) {
    int ri;
    if (index < 0) {
        ri = getexp(tag->real_size - sizeof(struct boundary_tag));
        if (ri < MINEXP) ri = MINEXP;
    } else {
        ri = index;
    }
    tag->index = ri;
    if (l_freePages[ri] != NULL) {
        l_freePages[ri]->prev = tag;
        tag->next = l_freePages[ri];
    }
    l_freePages[ri] = tag;
}

static void remove_tag(struct boundary_tag *tag) {
    if (l_freePages[tag->index] == tag)
        l_freePages[tag->index] = tag->next;
    if (tag->prev != NULL) tag->prev->next = tag->next;
    if (tag->next != NULL) tag->next->prev = tag->prev;
    tag->next  = NULL;
    tag->prev  = NULL;
    tag->index = -1;
}

static struct boundary_tag *melt_left(struct boundary_tag *tag) {
    struct boundary_tag *left = tag->split_left;
    left->real_size  += tag->real_size;
    left->split_right = tag->split_right;
    if (tag->split_right != NULL)
        tag->split_right->split_left = left;
    return left;
}

static struct boundary_tag *absorb_right(struct boundary_tag *tag) {
    struct boundary_tag *right = tag->split_right;
    remove_tag(right);
    tag->real_size   += right->real_size;
    tag->split_right  = right->split_right;
    if (right->split_right != NULL)
        right->split_right->split_left = tag;
    return tag;
}

static struct boundary_tag *split_tag(struct boundary_tag *tag) {
    size_t remainder = tag->real_size - sizeof(struct boundary_tag) - tag->size;

    struct boundary_tag *new_tag =
        (struct boundary_tag *)
            ((uintptr_t)tag + sizeof(struct boundary_tag) + tag->size);

    new_tag->magic       = LIBALLOC_MAGIC;
    new_tag->real_size   = remainder;
    new_tag->next        = NULL;
    new_tag->prev        = NULL;
    new_tag->split_left  = tag;
    new_tag->split_right = tag->split_right;

    if (new_tag->split_right != NULL)
        new_tag->split_right->split_left = new_tag;

    tag->split_right  = new_tag;
    tag->real_size   -= new_tag->real_size;

    insert_tag(new_tag, -1);
    return new_tag;
}

static struct boundary_tag *allocate_new_tag(size_t size) {
    size_t usage = size + sizeof(struct boundary_tag);
    size_t pages = usage / (size_t)l_pageSize;
    if ((usage % (size_t)l_pageSize) != 0) pages++;
    if (pages < (size_t)l_pageCount)        pages = (size_t)l_pageCount;

    struct boundary_tag *tag =
        (struct boundary_tag *)liballoc_alloc((int)pages);
    if (tag == NULL) return NULL;

    tag->magic       = LIBALLOC_MAGIC;
    tag->size        = size;
    tag->real_size   = pages * (size_t)l_pageSize;
    tag->index       = -1;
    tag->next        = NULL;
    tag->prev        = NULL;
    tag->split_left  = NULL;
    tag->split_right = NULL;
    return tag;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void heap_init(void) {
    for (int i = 0; i < MAXEXP; i++) {
        l_freePages[i]    = NULL;
        l_completePages[i] = 0;
    }
    l_initialized = 1;
}

void *kmalloc(size_t size) {
    if (size == 0) return NULL;

    liballoc_lock();

    if (!l_initialized) heap_init();

    int index = getexp(size) + MODE;
    if (index < MINEXP) index = MINEXP;

    /* Search existing free blocks in this bucket */
    struct boundary_tag *tag = l_freePages[index];
    while (tag != NULL) {
        if ((tag->real_size - sizeof(struct boundary_tag)) >=
            (size + sizeof(struct boundary_tag)))
            break;
        tag = tag->next;
    }

    if (tag == NULL) {
        tag = allocate_new_tag(size);
        if (tag == NULL) { liballoc_unlock(); return NULL; }
        index = getexp(tag->real_size - sizeof(struct boundary_tag));
    } else {
        remove_tag(tag);
        if ((tag->split_left == NULL) && (tag->split_right == NULL))
            l_completePages[index]--;
    }

    tag->size = size;

    /* Split off any excess */
    size_t remainder =
        tag->real_size - size - sizeof(struct boundary_tag) * 2;
    if ((ptrdiff_t)remainder > 0 && getexp(remainder) >= 0)
        split_tag(tag);

    void *ptr = (void *)((uintptr_t)tag + sizeof(struct boundary_tag));
    liballoc_unlock();
    return ptr;
}

void kfree(void *ptr) {
    if (ptr == NULL) return;

    liballoc_lock();

    struct boundary_tag *tag =
        (struct boundary_tag *)((uintptr_t)ptr - sizeof(struct boundary_tag));

    if (tag->magic != LIBALLOC_MAGIC) {
        liballoc_unlock();
        kernel_panic("kfree: bad magic at %p (got 0x%lx)\n", ptr, tag->magic);
    }

    /* Merge with any free left neighbours */
    while ((tag->split_left != NULL) && (tag->split_left->index >= 0)) {
        tag = melt_left(tag);
        remove_tag(tag);
    }

    /* Merge with any free right neighbours */
    while ((tag->split_right != NULL) && (tag->split_right->index >= 0))
        tag = absorb_right(tag);

    int index = getexp(tag->real_size - sizeof(struct boundary_tag));
    if (index < MINEXP) index = MINEXP;

    /* If this is a whole, empty block, maybe return pages to the PMM */
    if ((tag->split_left == NULL) && (tag->split_right == NULL)) {
        if (l_completePages[index] == MAXCOMPLETE) {
            size_t pages = tag->real_size / (size_t)l_pageSize;
            if ((tag->real_size % (size_t)l_pageSize) != 0) pages++;
            if (pages < (size_t)l_pageCount) pages = (size_t)l_pageCount;
            liballoc_free(tag, (int)pages);
            liballoc_unlock();
            return;
        }
        l_completePages[index]++;
    }

    insert_tag(tag, index);
    liballoc_unlock();
}

void *kcalloc(size_t n, size_t size) {
    size_t total = n * size;
    void  *p     = kmalloc(total);
    if (p != NULL) la_memset(p, 0, total);
    return p;
}

void *krealloc(void *p, size_t size) {
    if (size == 0)  { kfree(p); return NULL; }
    if (p == NULL)  return kmalloc(size);

    struct boundary_tag *tag =
        (struct boundary_tag *)((uintptr_t)p - sizeof(struct boundary_tag));
    size_t old_size = tag->size;
    if (old_size > size) old_size = size;

    void *np = kmalloc(size);
    if (np != NULL) la_memcpy(np, p, old_size);
    kfree(p);
    return np;
}
