/* linux_compat.c — Linux x86-64 syscall ABI dispatcher
 *
 * Called from syscall_entry.asm when user code executes the SYSCALL
 * instruction.  Maps Linux syscall numbers to phOS kernel operations so
 * programs compiled against musl libc (or any Linux-targeting toolchain)
 * can run on phOS without modification.
 *
 * Supported syscalls: read(0), write(1), open(2), close(3), fstat(5),
 *   lseek(8), mmap(9), mprotect(10), munmap(11), brk(12), ioctl(16),
 *   writev(20), getpid(39), exit(60), arch_prctl(158), set_tid_address(218),
 *   futex(202), exit_group(231), clock_gettime(228), set_robust_list(273),
 *   openat(257), newfstatat(262), getrandom(318)
 */

#include <syscall/syscall.h>
#include <arch/idt.h>
#include <sched/sched.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <vfs/vfs.h>
#include <drivers/rtc.h>
#include <drivers/serial.h>
#include <kernel.h>

/* ── Linux syscall numbers ──────────────────────────────────────────────── */
#define LNX_read             0
#define LNX_write            1
#define LNX_open             2
#define LNX_close            3
#define LNX_fstat            5
#define LNX_lseek            8
#define LNX_mmap             9
#define LNX_mprotect         10
#define LNX_munmap           11
#define LNX_brk              12
#define LNX_ioctl            16
#define LNX_writev           20
#define LNX_getpid           39
#define LNX_exit             60
#define LNX_uname            63
#define LNX_arch_prctl       158
#define LNX_clock_gettime    228
#define LNX_exit_group       231
#define LNX_set_tid_address  218
#define LNX_futex            202
#define LNX_set_robust_list  273
#define LNX_openat           257
#define LNX_newfstatat       262
#define LNX_wait4            61
#define LNX_getrandom        318

/* ── MSR addresses for FS/GS base (TLS) ─────────────────────────────────── */
#define MSR_FS_BASE  0xC0000100U
#define MSR_GS_BASE  0xC0000101U

/* ── arch_prctl codes ───────────────────────────────────────────────────── */
#define ARCH_SET_GS  0x1001
#define ARCH_SET_FS  0x1002
#define ARCH_GET_FS  0x1003
#define ARCH_GET_GS  0x1004

/* ── mmap flags ─────────────────────────────────────────────────────────── */
#define MAP_SHARED    0x01
#define MAP_PRIVATE   0x02
#define MAP_FIXED     0x10
#define MAP_ANON      0x20

/* ── MSR helpers ────────────────────────────────────────────────────────── */
static inline void lnx_wrmsr(uint32_t msr, uint64_t val) {
    __asm__ volatile("wrmsr"
        :: "c"(msr), "a"((uint32_t)val), "d"((uint32_t)(val >> 32)));
}

static inline uint64_t lnx_rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

/* ── User VA → kernel PA translation ───────────────────────────────────── */
static uint64_t lnx_to_phys(uint64_t va) {
    if (!va) return 0;
    task_t *t = sched_current();
    if (!t || !t->cr3) return va;   /* identity mapped */
    uint64_t pa = vmm_translate(t->cr3, va);
    return pa ? pa : va;
}

/* Translate a user pointer to a kernel-accessible pointer */
static void *lnx_ptr(uint64_t va) {
    if (!va) return (void *)0;
    return (void *)(uintptr_t)lnx_to_phys(va);
}

/* Translate a NUL-terminated user string to a kernel pointer */
static const char *lnx_str(uint64_t va) {
    return (const char *)lnx_ptr(va);
}

/* ── Linux stat struct (x86-64, 144 bytes) ──────────────────────────────── */
typedef struct {
    uint64_t st_dev;
    uint64_t st_ino;
    uint64_t st_nlink;
    uint32_t st_mode;
    uint32_t st_uid;
    uint32_t st_gid;
    uint32_t _pad0;
    uint64_t st_rdev;
    int64_t  st_size;
    int64_t  st_blksize;
    int64_t  st_blocks;
    uint64_t st_atime_sec;
    uint64_t st_atime_nsec;
    uint64_t st_mtime_sec;
    uint64_t st_mtime_nsec;
    uint64_t st_ctime_sec;
    uint64_t st_ctime_nsec;
    int64_t  _reserved[3];
} lnx_stat_t;

/* ── brk ────────────────────────────────────────────────────────────────── */
static int64_t lnx_brk(uint64_t addr) {
    task_t *t = sched_current();
    if (!t) return -(int64_t)12;   /* -ENOMEM */

    /* Lazy heap base: use 0x2100000 if not yet initialised */
    if (!t->heap_end)
        t->heap_end = (uint64_t)0x2100000;

    /* Query or request below current break: just return current break */
    if (addr == 0 || addr <= t->heap_end)
        return (int64_t)t->heap_end;

    /* Extend heap to the requested address, rounding up to page boundary */
    uint64_t new_end = (addr + 0xFFFULL) & ~(uint64_t)0xFFF;
    uint64_t old_pgs = (t->heap_end + 0xFFFULL) & ~(uint64_t)0xFFF;

    for (uint64_t pg = old_pgs; pg < new_end; pg += 0x1000) {
        void *pframe = pmm_alloc_pages(1);
        if (!pframe) return (int64_t)t->heap_end;   /* OOM: return old break */
        if (vmm_map_4k(t->cr3, pg, (uint64_t)(uintptr_t)pframe, VMM_USER_RW_NX) < 0) {
            pmm_free_pages(pframe, 1);
            return (int64_t)t->heap_end;
        }
    }
    t->heap_end = new_end;
    return (int64_t)new_end;
}

/* ── anonymous mmap ─────────────────────────────────────────────────────── */
static int64_t lnx_mmap(uint64_t addr, uint64_t length,
                         int prot, int flags, int fd, uint64_t offset) {
    (void)prot; (void)addr; (void)offset;

    /* Only support anonymous private mappings (what musl uses for malloc) */
    if (!(flags & MAP_ANON) || fd != -1)
        return -(int64_t)22;    /* -EINVAL */

    uint64_t size = (length + 0xFFFULL) & ~(uint64_t)0xFFF;
    if (!size) return -(int64_t)22;

    task_t *t = sched_current();
    if (!t) return -(int64_t)12;

    /* Allocate from the task's mmap region (above 0x40000000) */
    uint64_t base = t->mmap_end ? t->mmap_end : (uint64_t)0x40000000;

    for (uint64_t off = 0; off < size; off += 0x1000) {
        void *pframe = pmm_alloc_pages(1);
        if (!pframe) return -(int64_t)12;  /* -ENOMEM */
        if (vmm_map_4k(t->cr3, base + off, (uint64_t)(uintptr_t)pframe, VMM_USER_RW_NX) < 0) {
            pmm_free_pages(pframe, 1);
            return -(int64_t)12;
        }
    }
    t->mmap_end = base + size;
    return (int64_t)base;
}

/* ── Main dispatcher ────────────────────────────────────────────────────── */
void linux_syscall_dispatch(interrupt_frame_t *frame) {
    uint64_t nr   = frame->rax;
    uint64_t arg0 = frame->rdi;
    uint64_t arg1 = frame->rsi;
    uint64_t arg2 = frame->rdx;
    uint64_t arg3 = frame->r10;
    /* arg4 = frame->r8, arg5 = frame->r9 */

    int64_t ret = -(int64_t)38;   /* -ENOSYS default */

    switch (nr) {

    /* ── read ────────────────────────────────────────────────────────── */
    case LNX_read: {
        char *buf = (char *)lnx_ptr(arg1);
        if (!buf || !arg2) { ret = -(int64_t)14; break; }  /* -EFAULT */

        if ((int)arg0 == 0) {
            /* stdin: block until at least one byte available */
            uint32_t got = 0;
            while (got < (uint32_t)arg2) {
                int c = sched_task_stdin_pop();
                if (c < 0) {
                    if (got > 0) break;   /* return what we have */
                    sched_yield();
                    continue;
                }
                buf[got++] = (char)(unsigned char)c;
                if ((char)(unsigned char)c == '\n') break;
            }
            ret = (int64_t)got;
        } else {
            ret = (int64_t)vfs_read((int)arg0, buf, (uint32_t)arg2);
        }
        break;
    }

    /* ── write ───────────────────────────────────────────────────────── */
    case LNX_write: {
        const char *buf = (const char *)lnx_ptr(arg1);
        if (!buf) { ret = -(int64_t)14; break; }
        for (uint64_t i = 0; i < arg2; i++)
            serial_putchar(buf[i]);
        ret = (int64_t)arg2;
        break;
    }

    /* ── open ────────────────────────────────────────────────────────── */
    case LNX_open: {
        const char *path = lnx_str(arg0);
        if (!path) { ret = -(int64_t)14; break; }
        /* O_CREAT = 0x40 in Linux flags */
        if ((int)arg1 & 0x40)
            ret = (int64_t)vfs_creat(path);
        else
            ret = (int64_t)vfs_open(path);
        break;
    }

    /* ── close ───────────────────────────────────────────────────────── */
    case LNX_close:
        vfs_close((int)arg0);
        ret = 0;
        break;

    /* ── fstat ───────────────────────────────────────────────────────── */
    case LNX_fstat: {
        lnx_stat_t *st = (lnx_stat_t *)lnx_ptr(arg1);
        if (!st) { ret = -(int64_t)14; break; }
        for (int i = 0; i < (int)sizeof(lnx_stat_t); i++)
            ((uint8_t *)st)[i] = 0;
        if ((int)arg0 <= 2) {
            st->st_mode    = 0x2000 | 0666u;  /* S_IFCHR | rw-rw-rw- */
            st->st_blksize = 4096;
        } else {
            st->st_mode    = 0x8000 | 0644u;  /* S_IFREG | rw-r--r-- */
            st->st_blksize = 4096;
        }
        ret = 0;
        break;
    }

    /* ── lseek ───────────────────────────────────────────────────────── */
    case LNX_lseek:
        ret = (int64_t)vfs_seek((int)arg0, (uint32_t)arg1);
        break;

    /* ── mmap ────────────────────────────────────────────────────────── */
    case LNX_mmap:
        ret = lnx_mmap(arg0, arg1,
                       (int)arg2, (int)arg3,
                       (int)frame->r8, frame->r9);
        break;

    /* ── mprotect ────────────────────────────────────────────────────── */
    case LNX_mprotect:
        ret = 0;   /* permissions not enforced; always succeed */
        break;

    /* ── munmap ──────────────────────────────────────────────────────── */
    case LNX_munmap: {
        task_t *t = sched_current();
        if (!t || !t->cr3) { ret = 0; break; }
        uint64_t addr = arg0 & ~(uint64_t)0xFFF;            /* page-align down */
        uint64_t size = (arg1 + 0xFFFULL) & ~(uint64_t)0xFFF; /* page-align up */
        for (uint64_t off = 0; off < size; off += 0x1000) {
            uint64_t va = addr + off;
            uint64_t pte = vmm_get_pte(t->cr3, va);
            if (pte & VMM_USER_OWNED) {
                vmm_unmap_4k(t->cr3, va);
                pmm_free_pages((void *)(uintptr_t)(pte & ~(uint64_t)0xFFF), 1);
            }
        }
        ret = 0;
        break;
    }

    /* ── brk ─────────────────────────────────────────────────────────── */
    case LNX_brk:
        ret = lnx_brk(arg0);
        break;

    /* ── ioctl ───────────────────────────────────────────────────────── */
    case LNX_ioctl:
        ret = -(int64_t)25;  /* -ENOTTY */
        break;

    /* ── writev ──────────────────────────────────────────────────────── */
    case LNX_writev: {
        typedef struct { uint64_t base; uint64_t len; } iov_t;
        iov_t *iov = (iov_t *)lnx_ptr(arg1);
        if (!iov) { ret = -(int64_t)14; break; }
        int64_t total = 0;
        for (uint64_t i = 0; i < arg2; i++) {
            const char *buf = (const char *)lnx_ptr(iov[i].base);
            if (buf) {
                for (uint64_t j = 0; j < iov[i].len; j++)
                    serial_putchar(buf[j]);
                total += (int64_t)iov[i].len;
            }
        }
        ret = total;
        break;
    }

    /* ── wait4 ───────────────────────────────────────────────────────── */
    case LNX_wait4: {
        /* wait4(pid, *wstatus, options, *rusage) — we ignore options/rusage */
        if ((int64_t)arg0 <= 0) { ret = -(int64_t)10; break; }  /* -ECHILD */
        int32_t code = 0;
        int r = sched_waitpid((int)arg0, &code);
        if (r < 0) { ret = -(int64_t)10; break; }   /* -ECHILD */
        if (arg1) {
            int *wstatus = (int *)lnx_ptr(arg1);
            if (wstatus) *wstatus = (int)(code & 0xFF) << 8; /* WEXITSTATUS */
        }
        ret = (int64_t)arg0;
        break;
    }

    /* ── getpid ──────────────────────────────────────────────────────── */
    case LNX_getpid:
        ret = (int64_t)sched_current()->tid;
        break;

    /* ── exit / exit_group ───────────────────────────────────────────── */
    case LNX_exit:
    case LNX_exit_group:
        sched_exit();
        /* noreturn */

    /* ── uname ───────────────────────────────────────────────────────── */
    case LNX_uname: {
        /* struct utsname: 6 fields × 65 bytes */
        char *buf = (char *)lnx_ptr(arg0);
        if (!buf) { ret = -(int64_t)14; break; }
        const char *fields[5] = { "phOS", "phOS", "0.2.0", "#1", "x86_64" };
        for (int f = 0; f < 5; f++) {
            const char *s = fields[f];
            int i = 0;
            while (s[i]) { buf[f*65+i] = s[i]; i++; }
            while (i < 65) { buf[f*65+i] = 0; i++; }
        }
        /* 6th field (domainname) */
        for (int i = 0; i < 65; i++) buf[5*65+i] = 0;
        ret = 0;
        break;
    }

    /* ── arch_prctl ──────────────────────────────────────────────────── */
    case LNX_arch_prctl:
        switch ((int)arg0) {
        case ARCH_SET_FS:
            lnx_wrmsr(MSR_FS_BASE, arg1);
            ret = 0;
            break;
        case ARCH_GET_FS: {
            uint64_t *ptr = (uint64_t *)lnx_ptr(arg1);
            if (!ptr) { ret = -(int64_t)14; break; }
            *ptr = lnx_rdmsr(MSR_FS_BASE);
            ret = 0;
            break;
        }
        case ARCH_SET_GS:
            lnx_wrmsr(MSR_GS_BASE, arg1);
            ret = 0;
            break;
        case ARCH_GET_GS: {
            uint64_t *ptr = (uint64_t *)lnx_ptr(arg1);
            if (!ptr) { ret = -(int64_t)14; break; }
            *ptr = lnx_rdmsr(MSR_GS_BASE);
            ret = 0;
            break;
        }
        default:
            ret = -(int64_t)22;  /* -EINVAL */
        }
        break;

    /* ── clock_gettime ───────────────────────────────────────────────── */
    case LNX_clock_gettime: {
        typedef struct { int64_t tv_sec; int64_t tv_nsec; } timespec_t;
        timespec_t *ts = (timespec_t *)lnx_ptr(arg1);
        if (!ts) { ret = -(int64_t)14; break; }
        ts->tv_sec  = (int64_t)(uint64_t)rtc_timestamp();
        ts->tv_nsec = 0;
        ret = 0;
        break;
    }

    /* ── set_tid_address ─────────────────────────────────────────────── */
    case LNX_set_tid_address:
        /* musl calls this at startup; just return our tid */
        ret = (int64_t)sched_current()->tid;
        break;

    /* ── futex ───────────────────────────────────────────────────────── */
    case LNX_futex:
        /* Single-threaded: futex always succeeds immediately */
        ret = 0;
        break;

    /* ── set_robust_list ─────────────────────────────────────────────── */
    case LNX_set_robust_list:
        ret = 0;
        break;

    /* ── openat ──────────────────────────────────────────────────────── */
    case LNX_openat: {
        /* openat(AT_FDCWD, path, flags, ...) — ignore dirfd */
        const char *path = lnx_str(arg1);
        if (!path) { ret = -(int64_t)14; break; }
        if ((int)arg2 & 0x40)
            ret = (int64_t)vfs_creat(path);
        else
            ret = (int64_t)vfs_open(path);
        break;
    }

    /* ── newfstatat ──────────────────────────────────────────────────── */
    case LNX_newfstatat: {
        lnx_stat_t *st = (lnx_stat_t *)lnx_ptr(arg2);
        if (!st) { ret = -(int64_t)14; break; }
        for (int i = 0; i < (int)sizeof(lnx_stat_t); i++)
            ((uint8_t *)st)[i] = 0;
        st->st_mode    = 0x8000 | 0644u;
        st->st_blksize = 4096;
        ret = 0;
        break;
    }

    /* ── getrandom ───────────────────────────────────────────────────── */
    case LNX_getrandom: {
        uint8_t *buf = (uint8_t *)lnx_ptr(arg0);
        if (!buf) { ret = -(int64_t)14; break; }
        /* LCG pseudo-random — sufficient for stack canaries / salts */
        static uint64_t _seed = 0xDEADBEEFCAFE1234ULL;
        for (uint64_t i = 0; i < arg1; i++) {
            _seed = _seed * 6364136223846793005ULL + 1442695040888963407ULL;
            buf[i] = (uint8_t)(_seed >> 33);
        }
        ret = (int64_t)arg1;
        break;
    }

    default:
        kprintf("[LINUX] unhandled syscall %llu\n", (unsigned long long)nr);
        ret = -(int64_t)38;  /* -ENOSYS */
        break;
    }

    frame->rax = (uint64_t)ret;
}
