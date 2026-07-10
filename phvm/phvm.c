/* phvm.c — phVM bytecode interpreter
 *
 * Compiles for:
 *   Windows/Linux:  clang phvm.c phc.c -o phvm.exe
 *   phOS user ELF:  clang --target=x86_64-elf -DPHOS_TARGET ... phvm.c phc.c -o phvm.elf
 */
#include "ph_platform.h"
#include "ph_bytecode.h"

/* ── Configuration ──────────────────────────────────────────────────── */
#define PH_STACK_MAX   1024
#define PH_LOCALS_MAX  256
#define PH_FRAMES_MAX  64
#define PH_HEAP_STR    65536   /* total bytes for string heap           */
#define PH_GC_ARR_MAX  2048    /* max tracked heap arrays               */
#define PH_GC_STR_MAX  4096    /* max tracked malloc'd overflow strings  */

/* ── Value type ─────────────────────────────────────────────────────── */
typedef struct ph_array ph_array_t;

typedef struct {
    uint8_t type;   /* VAL_* */
    union {
        int64_t   i;
        double    f;
        char     *s;    /* pointer into string heap or malloc'd         */
        ph_array_t *arr;
        uint32_t  fn;   /* code offset for VAL_FN                       */
    };
} ph_val_t;

struct ph_array {
    ph_val_t *items;
    uint32_t  len;
    uint32_t  cap;
};

/* ph_const_t is defined in ph_bytecode.h */

/* ── Call frame ─────────────────────────────────────────────────────── */
typedef struct {
    uint32_t  ret_ip;     /* IP to return to                           */
    uint32_t  base;       /* stack base for this frame (bp)            */
    ph_val_t  locals[PH_LOCALS_MAX];
} ph_frame_t;

/* ── VM state ────────────────────────────────────────────────────────── */
typedef struct {
    /* Code */
    uint8_t  *code;
    uint32_t  code_len;
    uint32_t  ip;

    /* Constant pool */
    ph_const_t *consts;
    uint16_t    const_count;

    /* Value stack */
    ph_val_t  stack[PH_STACK_MAX];
    int       sp;   /* index of next free slot */

    /* Call stack */
    ph_frame_t frames[PH_FRAMES_MAX];
    int        fp;  /* current frame index (-1 = top-level) */

    /* String heap (small bump allocator) */
    char     str_heap[PH_HEAP_STR];
    uint32_t str_hp;

    /* GC tracking: all heap-allocated objects registered here so
     * ph_vm_cleanup() can free them all in one pass at shutdown. */
    ph_array_t *gc_arrays[PH_GC_ARR_MAX];
    int         gc_arr_cnt;
    char       *gc_strings[PH_GC_STR_MAX]; /* overflow malloc'd strings only */
    int         gc_str_cnt;
} ph_vm_t;

/* ── String heap alloc ──────────────────────────────────────────────── */
static char *ph_strdup(ph_vm_t *vm, const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    n++;  /* include NUL */
    if (vm->str_hp + n > PH_HEAP_STR) {
        /* fallback: use malloc — track pointer for cleanup */
        char *p = (char *)malloc(n);
        if (!p) { printf("phvm: out of memory\n"); ph_exit(1); }
        for (uint32_t i = 0; i < n; i++) p[i] = s[i];
        if (vm->gc_str_cnt < PH_GC_STR_MAX)
            vm->gc_strings[vm->gc_str_cnt++] = p;
        return p;
    }
    char *p = vm->str_heap + vm->str_hp;
    for (uint32_t i = 0; i < n; i++) p[i] = s[i];
    vm->str_hp += n;
    return p;
}

static char *ph_stradd(ph_vm_t *vm, const char *a, const char *b) {
    uint32_t la = 0, lb = 0;
    while (a[la]) la++;
    while (b[lb]) lb++;
    uint32_t total = la + lb + 1;
    char *out;
    if (vm->str_hp + total <= PH_HEAP_STR) {
        out = vm->str_heap + vm->str_hp;
        vm->str_hp += total;
    } else {
        out = (char *)malloc(total);
        if (!out) { printf("phvm: out of memory\n"); ph_exit(1); }
        if (vm->gc_str_cnt < PH_GC_STR_MAX)
            vm->gc_strings[vm->gc_str_cnt++] = out;
    }
    for (uint32_t i = 0; i < la; i++) out[i]      = a[i];
    for (uint32_t i = 0; i < lb; i++) out[la + i]  = b[i];
    out[la + lb] = '\0';
    return out;
}

/* ── Stack helpers ──────────────────────────────────────────────────── */
static void ph_push(ph_vm_t *vm, ph_val_t v) {
    if (vm->sp >= PH_STACK_MAX) { printf("phvm: stack overflow\n"); ph_exit(1); }
    vm->stack[vm->sp++] = v;
}
static ph_val_t ph_pop(ph_vm_t *vm) {
    if (vm->sp <= 0) { printf("phvm: stack underflow\n"); ph_exit(1); }
    return vm->stack[--vm->sp];
}
static ph_val_t ph_peek(ph_vm_t *vm) {
    if (vm->sp <= 0) { printf("phvm: stack underflow\n"); ph_exit(1); }
    return vm->stack[vm->sp - 1];
}

/* ── Value helpers ──────────────────────────────────────────────────── */
static int64_t ph_to_int(ph_val_t v) {
    if (v.type == VAL_INT)   return v.i;
    if (v.type == VAL_FLOAT) return (int64_t)v.f;
    if (v.type == VAL_STR) {
        int64_t r = 0;
        const char *s = v.s;
        int neg = 0;
        if (*s == '-') { neg = 1; s++; }
        while (*s >= '0' && *s <= '9') { r = r * 10 + (*s - '0'); s++; }
        return neg ? -r : r;
    }
    return 0;
}
static double ph_to_float(ph_val_t v) {
    if (v.type == VAL_FLOAT) return v.f;
    if (v.type == VAL_INT)   return (double)v.i;
    return 0.0;
}
static int ph_truthy(ph_val_t v) {
    if (v.type == VAL_NIL)   return 0;
    if (v.type == VAL_INT)   return v.i != 0;
    if (v.type == VAL_FLOAT) return v.f != 0.0;
    if (v.type == VAL_STR)   return v.s && v.s[0] != '\0';
    return 1;
}

/* ── Value printer ──────────────────────────────────────────────────── */
static void ph_print_val(ph_val_t v) {
    if (v.type == VAL_NIL)   { printf("nil"); return; }
    if (v.type == VAL_INT)   { printf("%lld", (long long)v.i); return; }
    if (v.type == VAL_FLOAT) {
        /* Print with up to 6 sig figs, strip trailing zeros */
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "%.6g", v.f);
        (void)n;
        printf("%s", buf);
        return;
    }
    if (v.type == VAL_STR)   { printf("%s", v.s ? v.s : ""); return; }
    if (v.type == VAL_ARRAY) {
        ph_array_t *a = v.arr;
        printf("[");
        for (uint32_t i = 0; i < a->len; i++) {
            if (i) printf(", ");
            ph_print_val(a->items[i]);
        }
        printf("]");
        return;
    }
    printf("<fn@%u>", v.fn);
}

/* ── Bytecode reader helpers ─────────────────────────────────────────── */
static uint8_t  rd8 (ph_vm_t *vm) { return vm->code[vm->ip++]; }
static uint16_t rd16(ph_vm_t *vm) { uint16_t v = (uint16_t)(vm->code[vm->ip] | (vm->code[vm->ip+1]<<8)); vm->ip+=2; return v; }
static uint64_t rd64(ph_vm_t *vm) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)vm->code[vm->ip++] << (i*8);
    return v;
}

/* ── Locals (current frame or top-level) ──────────────────────────── */
static ph_val_t *ph_local(ph_vm_t *vm, int slot) {
    if (vm->fp < 0) {
        /* top-level: use frame 0 locals as globals */
        return &vm->frames[0].locals[slot];
    }
    return &vm->frames[vm->fp].locals[slot];
}

/* ── Run ──────────────────────────────────────────────────────────── */
static void ph_run(ph_vm_t *vm) {
    for (;;) {
        if (vm->ip >= vm->code_len) break;
        uint8_t op = rd8(vm);

        switch (op) {

        case OP_NOP: break;
        case OP_HALT: return;

        /* ── Constants ──────────────────────────────────────────── */
        case OP_PUSH_CONST: {
            uint16_t idx = rd16(vm);
            ph_const_t *c = &vm->consts[idx];
            ph_val_t v;
            if (c->type == CONST_INT)   { v.type = VAL_INT;   v.i = c->i; }
            else if (c->type == CONST_FLOAT) { v.type = VAL_FLOAT; v.f = c->f; }
            else { v.type = VAL_STR; v.s = c->s; }
            ph_push(vm, v);
            break;
        }
        case OP_PUSH_INT: {
            uint64_t raw = rd64(vm);
            ph_val_t v; v.type = VAL_INT; v.i = (int64_t)raw;
            ph_push(vm, v);
            break;
        }
        case OP_PUSH_NIL:   { ph_val_t v; v.type = VAL_NIL; v.i = 0; ph_push(vm, v); break; }
        case OP_PUSH_TRUE:  { ph_val_t v; v.type = VAL_INT; v.i = 1; ph_push(vm, v); break; }
        case OP_PUSH_FALSE: { ph_val_t v; v.type = VAL_INT; v.i = 0; ph_push(vm, v); break; }

        /* ── Locals ─────────────────────────────────────────────── */
        case OP_LOAD:   { uint8_t  s = rd8 (vm); ph_push(vm, *ph_local(vm, s)); break; }
        case OP_STORE:  { uint8_t  s = rd8 (vm); *ph_local(vm, s) = ph_pop(vm); break; }
        case OP_LOAD_W: { uint16_t s = rd16(vm); ph_push(vm, *ph_local(vm, s)); break; }
        case OP_STORE_W:{ uint16_t s = rd16(vm); *ph_local(vm, s) = ph_pop(vm); break; }

        /* ── Arithmetic ─────────────────────────────────────────── */
        case OP_ADD: {
            ph_val_t b = ph_pop(vm), a = ph_pop(vm);
            if (a.type == VAL_STR || b.type == VAL_STR) {
                /* string coerce both sides */
                char ta[64], tb[64];
                const char *sa = a.type == VAL_STR ? a.s : (snprintf(ta, sizeof(ta), "%lld", (long long)ph_to_int(a)), ta);
                const char *sb = b.type == VAL_STR ? b.s : (snprintf(tb, sizeof(tb), "%lld", (long long)ph_to_int(b)), tb);
                ph_val_t v; v.type = VAL_STR; v.s = ph_stradd(vm, sa, sb);
                ph_push(vm, v);
            } else if (a.type == VAL_FLOAT || b.type == VAL_FLOAT) {
                ph_val_t v; v.type = VAL_FLOAT; v.f = ph_to_float(a) + ph_to_float(b);
                ph_push(vm, v);
            } else {
                ph_val_t v; v.type = VAL_INT; v.i = ph_to_int(a) + ph_to_int(b);
                ph_push(vm, v);
            }
            break;
        }
        case OP_SUB: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); if(a.type==VAL_FLOAT||b.type==VAL_FLOAT){ph_val_t v;v.type=VAL_FLOAT;v.f=ph_to_float(a)-ph_to_float(b);ph_push(vm,v);}else{ph_val_t v;v.type=VAL_INT;v.i=ph_to_int(a)-ph_to_int(b);ph_push(vm,v);}break;}
        case OP_MUL: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); if(a.type==VAL_FLOAT||b.type==VAL_FLOAT){ph_val_t v;v.type=VAL_FLOAT;v.f=ph_to_float(a)*ph_to_float(b);ph_push(vm,v);}else{ph_val_t v;v.type=VAL_INT;v.i=ph_to_int(a)*ph_to_int(b);ph_push(vm,v);}break;}
        case OP_DIV: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); if(b.type==VAL_FLOAT||a.type==VAL_FLOAT){ph_val_t v;v.type=VAL_FLOAT;v.f=ph_to_float(a)/ph_to_float(b);ph_push(vm,v);}else{int64_t d=ph_to_int(b);ph_val_t v;v.type=VAL_INT;v.i=d?ph_to_int(a)/d:0;ph_push(vm,v);}break;}
        case OP_MOD: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); int64_t d=ph_to_int(b); ph_val_t v;v.type=VAL_INT;v.i=d?ph_to_int(a)%d:0;ph_push(vm,v);break;}
        case OP_NEG: { ph_val_t a=ph_pop(vm); if(a.type==VAL_FLOAT){a.f=-a.f;}else{a.type=VAL_INT;a.i=-ph_to_int(a);}ph_push(vm,a);break;}

        /* ── Comparison ─────────────────────────────────────────── */
        #define CMPOP(OP, expr) case OP: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_val_t r; r.type=VAL_INT; \
            if(a.type==VAL_FLOAT||b.type==VAL_FLOAT) r.i=(expr##_f)?1:0; \
            else r.i=(expr##_i)?1:0; ph_push(vm,r); break; }

        case OP_EQ: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_val_t r; r.type=VAL_INT;
            if(a.type==VAL_STR&&b.type==VAL_STR){ const char*x=a.s,*y=b.s; int eq=1; while(*x&&*y){if(*x!=*y){eq=0;break;}x++;y++;} r.i=eq&&*x==*y; }
            else if(a.type==VAL_FLOAT||b.type==VAL_FLOAT) r.i=ph_to_float(a)==ph_to_float(b);
            else r.i=ph_to_int(a)==ph_to_int(b); ph_push(vm,r); break; }
        case OP_NEQ:{ ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_val_t r; r.type=VAL_INT;
            if(a.type==VAL_FLOAT||b.type==VAL_FLOAT) r.i=ph_to_float(a)!=ph_to_float(b);
            else r.i=ph_to_int(a)!=ph_to_int(b); ph_push(vm,r); break; }
        case OP_LT: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_val_t r;r.type=VAL_INT; if(a.type==VAL_FLOAT||b.type==VAL_FLOAT)r.i=ph_to_float(a)<ph_to_float(b); else r.i=ph_to_int(a)<ph_to_int(b); ph_push(vm,r);break;}
        case OP_LE: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_val_t r;r.type=VAL_INT; if(a.type==VAL_FLOAT||b.type==VAL_FLOAT)r.i=ph_to_float(a)<=ph_to_float(b); else r.i=ph_to_int(a)<=ph_to_int(b); ph_push(vm,r);break;}
        case OP_GT: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_val_t r;r.type=VAL_INT; if(a.type==VAL_FLOAT||b.type==VAL_FLOAT)r.i=ph_to_float(a)>ph_to_float(b); else r.i=ph_to_int(a)>ph_to_int(b); ph_push(vm,r);break;}
        case OP_GE: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_val_t r;r.type=VAL_INT; if(a.type==VAL_FLOAT||b.type==VAL_FLOAT)r.i=ph_to_float(a)>=ph_to_float(b); else r.i=ph_to_int(a)>=ph_to_int(b); ph_push(vm,r);break;}

        /* ── Logic ──────────────────────────────────────────────── */
        case OP_AND: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_val_t r;r.type=VAL_INT;r.i=ph_truthy(a)&&ph_truthy(b);ph_push(vm,r);break;}
        case OP_OR:  { ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_val_t r;r.type=VAL_INT;r.i=ph_truthy(a)||ph_truthy(b);ph_push(vm,r);break;}
        case OP_NOT: { ph_val_t a=ph_pop(vm); ph_val_t r;r.type=VAL_INT;r.i=!ph_truthy(a);ph_push(vm,r);break;}

        /* ── Stack manip ─────────────────────────────────────────── */
        case OP_POP:  ph_pop(vm); break;
        case OP_DUP:  ph_push(vm, ph_peek(vm)); break;
        case OP_SWAP: { ph_val_t b=ph_pop(vm),a=ph_pop(vm); ph_push(vm,b); ph_push(vm,a); break; }

        /* ── Jumps ───────────────────────────────────────────────── */
        case OP_JMP: { int16_t off = (int16_t)rd16(vm); vm->ip = (uint32_t)((int32_t)vm->ip + off); break; }
        case OP_JT:  { int16_t off = (int16_t)rd16(vm); if ( ph_truthy(ph_pop(vm))) vm->ip=(uint32_t)((int32_t)vm->ip+off); break; }
        case OP_JF:  { int16_t off = (int16_t)rd16(vm); if (!ph_truthy(ph_pop(vm))) vm->ip=(uint32_t)((int32_t)vm->ip+off); break; }

        /* ── Function call ───────────────────────────────────────── */
        case OP_CALL: {
            uint16_t cidx = rd16(vm);
            uint8_t  argc = rd8(vm);
            /* Constant at cidx must be CONST_INT holding code offset,
             * or we support VAL_FN on stack too.
             * Compiler emits the fn offset as CONST_INT. */
            if (vm->fp + 1 >= PH_FRAMES_MAX) { printf("phvm: call stack overflow\n"); ph_exit(1); }
            uint32_t fn_ip = (uint32_t)vm->consts[cidx].i;
            vm->fp++;
            vm->frames[vm->fp].ret_ip = vm->ip;
            vm->frames[vm->fp].base   = (uint32_t)(vm->sp - argc);
            /* Zero locals */
            for (int i = 0; i < PH_LOCALS_MAX; i++) {
                vm->frames[vm->fp].locals[i].type = VAL_NIL;
                vm->frames[vm->fp].locals[i].i    = 0;
            }
            /* Copy args into locals */
            for (int i = 0; i < argc; i++)
                vm->frames[vm->fp].locals[i] = vm->stack[vm->frames[vm->fp].base + i];
            vm->sp = (int)vm->frames[vm->fp].base;  /* pop args from stack */
            vm->ip = fn_ip;
            break;
        }
        case OP_RET: {
            ph_val_t retval = ph_pop(vm);
            if (vm->fp < 0) { ph_push(vm, retval); return; }
            uint32_t ret_ip = vm->frames[vm->fp].ret_ip;
            vm->sp = (int)vm->frames[vm->fp].base;
            vm->fp--;
            vm->ip = ret_ip;
            ph_push(vm, retval);
            break;
        }
        case OP_RET_NIL: {
            ph_val_t retval; retval.type = VAL_NIL; retval.i = 0;
            if (vm->fp < 0) return;
            uint32_t ret_ip = vm->frames[vm->fp].ret_ip;
            vm->sp = (int)vm->frames[vm->fp].base;
            vm->fp--;
            vm->ip = ret_ip;
            ph_push(vm, retval);
            break;
        }

        /* ── Builtins ────────────────────────────────────────────── */
        case OP_BUILTIN: {
            uint8_t bid = rd8(vm);
            switch (bid) {
            case BI_PRINT: {
                ph_val_t v = ph_pop(vm);
                ph_print_val(v);
                printf("\n");
                ph_val_t nil; nil.type=VAL_NIL; nil.i=0; ph_push(vm, nil);
                break;
            }
            case BI_PRINT_NL: { printf("\n"); ph_val_t n; n.type=VAL_NIL; n.i=0; ph_push(vm,n); break; }
            case BI_INT: {
                ph_val_t v = ph_pop(vm);
                ph_val_t r; r.type = VAL_INT; r.i = ph_to_int(v);
                ph_push(vm, r); break;
            }
            case BI_FLOAT: {
                ph_val_t v = ph_pop(vm);
                ph_val_t r; r.type = VAL_FLOAT; r.f = ph_to_float(v);
                ph_push(vm, r); break;
            }
            case BI_STR: {
                ph_val_t v = ph_pop(vm);
                char buf[64];
                if (v.type == VAL_STR) { ph_push(vm, v); break; }
                if (v.type == VAL_INT)   snprintf(buf, sizeof(buf), "%lld", (long long)v.i);
                else if (v.type == VAL_FLOAT) snprintf(buf, sizeof(buf), "%.6g", v.f);
                else if (v.type == VAL_NIL) { buf[0]='n';buf[1]='i';buf[2]='l';buf[3]='\0'; }
                else buf[0] = '\0';
                ph_val_t r; r.type = VAL_STR; r.s = ph_strdup(vm, buf);
                ph_push(vm, r); break;
            }
            case BI_TYPE: {
                ph_val_t v = ph_pop(vm);
                const char *t = "nil";
                if (v.type==VAL_INT)   t="int";
                else if (v.type==VAL_FLOAT) t="float";
                else if (v.type==VAL_STR)   t="str";
                else if (v.type==VAL_ARRAY) t="array";
                else if (v.type==VAL_FN)    t="fn";
                ph_val_t r; r.type=VAL_STR; r.s=(char*)t;
                ph_push(vm, r); break;
            }
            case BI_EXIT: {
                ph_val_t v = ph_pop(vm);
                ph_exit((int)ph_to_int(v));
                /* unreachable, but push nil for type consistency */
                break;
            }
            case BI_ASSERT: {
                ph_val_t v = ph_pop(vm);
                if (!ph_truthy(v)) { printf("phvm: assertion failed\n"); ph_exit(1); }
                ph_val_t nil; nil.type=VAL_NIL; nil.i=0; ph_push(vm,nil);
                break;
            }
            case BI_ABS: {
                ph_val_t v = ph_pop(vm);
                if (v.type == VAL_FLOAT) { if (v.f < 0) v.f = -v.f; }
                else { v.type = VAL_INT; if (v.i < 0) v.i = -v.i; }
                ph_push(vm, v); break;
            }
            case BI_INPUT: {
#ifdef PHOS_TARGET
                /* phOS: use fgets from stdin */
                static char _ibuf[256];
                int n = 0;
                int c;
                while (n < 255 && (c = fgetc(stdin)) != '\n' && c != -1)
                    _ibuf[n++] = (char)c;
                _ibuf[n] = '\0';
                ph_val_t r; r.type = VAL_STR; r.s = ph_strdup(vm, _ibuf);
#else
                char _ibuf[256];
                if (!fgets(_ibuf, sizeof(_ibuf), stdin)) _ibuf[0] = '\0';
                /* strip trailing newline */
                int n = 0; while (_ibuf[n] && _ibuf[n] != '\n') n++;
                _ibuf[n] = '\0';
                ph_val_t r; r.type = VAL_STR; r.s = ph_strdup(vm, _ibuf);
#endif
                ph_push(vm, r); break;
            }
            default:
                printf("phvm: unknown builtin %d\n", bid); ph_exit(1);
            }
            break;
        }

        /* ── String ops ──────────────────────────────────────────── */
        case OP_CONCAT: {
            ph_val_t b=ph_pop(vm), a=ph_pop(vm);
            ph_val_t r; r.type=VAL_STR;
            r.s = ph_stradd(vm, a.type==VAL_STR?a.s:"", b.type==VAL_STR?b.s:"");
            ph_push(vm, r); break;
        }
        case OP_STR_LEN: {
            ph_val_t a=ph_pop(vm);
            uint32_t n=0;
            if (a.type==VAL_STR&&a.s) { const char*p=a.s; while(*p)p++; n=(uint32_t)(p-a.s); }
            ph_val_t r; r.type=VAL_INT; r.i=n; ph_push(vm,r); break;
        }

        /* ── Array ops ───────────────────────────────────────────── */
        case OP_ARRAY_NEW: {
            uint16_t cap = rd16(vm);
            ph_array_t *a = (ph_array_t *)malloc(sizeof(ph_array_t));
            a->items = (ph_val_t *)malloc(sizeof(ph_val_t) * (cap ? cap : 4));
            a->len = 0; a->cap = cap ? cap : 4;
            /* Register for GC cleanup */
            if (vm->gc_arr_cnt < PH_GC_ARR_MAX)
                vm->gc_arrays[vm->gc_arr_cnt++] = a;
            ph_val_t v; v.type=VAL_ARRAY; v.arr=a; ph_push(vm,v); break;
        }
        case OP_ARRAY_GET: {
            ph_val_t idx=ph_pop(vm), arr=ph_pop(vm);
            if (arr.type!=VAL_ARRAY) { printf("phvm: not an array\n"); ph_exit(1); }
            int64_t i=ph_to_int(idx);
            if (i<0||i>=(int64_t)arr.arr->len) { ph_val_t n;n.type=VAL_NIL;n.i=0;ph_push(vm,n);break;}
            ph_push(vm, arr.arr->items[i]); break;
        }
        case OP_ARRAY_SET: {
            ph_val_t val=ph_pop(vm), idx=ph_pop(vm), arr=ph_pop(vm);
            if (arr.type!=VAL_ARRAY) { printf("phvm: not an array\n"); ph_exit(1); }
            int64_t i=ph_to_int(idx);
            if (i>=0&&i<(int64_t)arr.arr->len) arr.arr->items[i]=val;
            break;
        }
        case OP_ARRAY_LEN: {
            ph_val_t a=ph_pop(vm);
            ph_val_t r;r.type=VAL_INT;
            r.i=(a.type==VAL_ARRAY)?a.arr->len:0;
            ph_push(vm,r); break;
        }
        case OP_ARRAY_PUSH: {
            ph_val_t val=ph_pop(vm), arr=ph_pop(vm);
            if (arr.type!=VAL_ARRAY) { printf("phvm: not an array\n"); ph_exit(1); }
            if (arr.arr->len >= arr.arr->cap) {
                uint32_t new_cap = arr.arr->cap * 2;
                ph_val_t *new_items = (ph_val_t*)malloc(sizeof(ph_val_t)*new_cap);
                for (uint32_t j = 0; j < arr.arr->len; j++) new_items[j] = arr.arr->items[j];
                free(arr.arr->items);
                arr.arr->items = new_items;
                arr.arr->cap = new_cap;
            }
            arr.arr->items[arr.arr->len++] = val;
            ph_push(vm, arr); break;
        }

        default:
            printf("phvm: unknown opcode 0x%02x at ip=%u\n", op, vm->ip - 1);
            ph_exit(1);
        }
    }
}

/* ── GC cleanup ─────────────────────────────────────────────────────── */
/* Free all heap objects tracked during VM execution.  Call once after
 * ph_run() returns and before freeing the vm struct itself. */
static void ph_vm_cleanup(ph_vm_t *vm) {
    /* Free tracked arrays and their backing item buffers */
    for (int i = 0; i < vm->gc_arr_cnt; i++) {
        ph_array_t *a = vm->gc_arrays[i];
        if (a) {
            free(a->items);
            free(a);
        }
    }
    vm->gc_arr_cnt = 0;

    /* Free tracked overflow strings (those that spilled from str_heap) */
    for (int i = 0; i < vm->gc_str_cnt; i++) {
        free(vm->gc_strings[i]);
    }
    vm->gc_str_cnt = 0;

    /* Free constant pool strings and the pool itself */
    if (vm->consts) {
        for (int i = 0; i < vm->const_count; i++) {
            if (vm->consts[i].type == CONST_STR && vm->consts[i].s)
                free(vm->consts[i].s);
        }
        free(vm->consts);
        vm->consts = (ph_const_t *)0;
    }

    /* Free code buffer */
    if (vm->code) { free(vm->code); vm->code = (uint8_t *)0; }
}

/* ── .pbc loader ─────────────────────────────────────────────────────── */
typedef struct {
    uint8_t  *data;
    uint32_t  pos;
    uint32_t  size;
} ph_reader_t;

static uint8_t  pbc_r8 (ph_reader_t *r) { return r->data[r->pos++]; }
static uint16_t pbc_r16(ph_reader_t *r) { uint16_t v=(uint16_t)(r->data[r->pos]|(r->data[r->pos+1]<<8)); r->pos+=2; return v; }
static uint32_t pbc_r32(ph_reader_t *r) { uint32_t v=(uint32_t)(r->data[r->pos]|(r->data[r->pos+1]<<8)|(r->data[r->pos+2]<<16)|((uint32_t)r->data[r->pos+3]<<24)); r->pos+=4; return v; }
static uint64_t pbc_r64(ph_reader_t *r) { uint64_t v=0; for(int i=0;i<8;i++) v|=(uint64_t)r->data[r->pos++]<<(i*8); return v; }

static int ph_load_pbc(ph_vm_t *vm, uint8_t *data, uint32_t size) {
    ph_reader_t r; r.data=data; r.pos=0; r.size=size;
    /* magic */
    if (size < 4 || data[0]!='P'||data[1]!='H'||data[2]!='B'||data[3]!='C') {
        printf("phvm: not a .pbc file\n"); return 0;
    }
    r.pos = 4;
    uint8_t ver = pbc_r8(&r);
    if (ver != PBC_VERSION) { printf("phvm: unsupported version %d\n", ver); return 0; }
    uint16_t nc = pbc_r16(&r);
    uint32_t code_len = pbc_r32(&r);
    uint32_t entry    = pbc_r32(&r);

    /* Read constant pool */
    vm->const_count = nc;
    vm->consts = (ph_const_t *)malloc(sizeof(ph_const_t) * (nc ? nc : 1));
    for (int i = 0; i < nc; i++) {
        uint8_t t = pbc_r8(&r);
        vm->consts[i].type = t;
        if (t == CONST_INT)        { vm->consts[i].i = (int64_t)pbc_r64(&r); }
        else if (t == CONST_FLOAT) {
            uint64_t raw = pbc_r64(&r);
            double f; memcpy(&f, &raw, 8);
            vm->consts[i].f = f;
        } else { /* CONST_STR */
            uint16_t slen = pbc_r16(&r);
            char *s = (char *)malloc(slen + 1);
            for (int j = 0; j < slen; j++) s[j] = (char)pbc_r8(&r);
            s[slen] = '\0';
            vm->consts[i].s = s;
        }
    }

    /* Copy code */
    vm->code = (uint8_t *)malloc(code_len);
    for (uint32_t i = 0; i < code_len; i++) vm->code[i] = pbc_r8(&r);
    vm->code_len = code_len;
    vm->ip = entry;
    return 1;
}

/* ── main ────────────────────────────────────────────────────────────── */
int phvm_main(int argc, char **argv) {
    if (argc < 2) {
        printf("usage: phvm <file.pbc>\n");
        return 1;
    }

    /* Read file */
    FILE *f = fopen(argv[1], "rb");
    if (!f) { printf("phvm: cannot open '%s'\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = (uint8_t *)malloc((uint32_t)fsz);
    fread(data, 1, (uint32_t)fsz, f);
    fclose(f);

    /* Init VM */
    ph_vm_t *vm = (ph_vm_t *)malloc(sizeof(ph_vm_t));
    memset(vm, 0, sizeof(ph_vm_t));
    vm->fp = -1;
    /* Init frame 0 locals (globals) */
    for (int i = 0; i < PH_LOCALS_MAX; i++) {
        vm->frames[0].locals[i].type = VAL_NIL;
        vm->frames[0].locals[i].i   = 0;
    }

    if (!ph_load_pbc(vm, data, (uint32_t)fsz)) { free(data); free(vm); return 1; }
    ph_run(vm);
    ph_vm_cleanup(vm);
    free(vm);
    free(data);
    return 0;
}

#ifndef PHVM_NO_MAIN
int main(int argc, char **argv) { return phvm_main(argc, argv); }
#endif
