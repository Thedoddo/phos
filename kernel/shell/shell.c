/* shell.c — phOS interactive kernel shell
 *
 * Reads one line at a time from the PS/2 keyboard ring buffer,
 * dispatches to built-in command handlers, and loops forever.
 */

#include <kernel.h>
#include <fb/fb.h>
#include <drivers/keyboard.h>
#include <drivers/serial.h>
#include <drivers/pit.h>
#include <drivers/vga.h>
#include <drivers/driver_manager.h>
#include <drivers/kmod.h>
#include <mm/pmm.h>
#include <vfs/vfs.h>
#include <sched/sched.h>
#include <shell/shell.h>
#include <fb/png.h>
#include <mm/heap.h>
#include <wm/wm.h>
#include <net/net.h>

#define LINE_MAX 256

static char line_buf[LINE_MAX];
static int  line_len = 0;

/* ── Tiny string helpers ─────────────────────────────────────────────────── */

static int sh_streq(const char *a, const char *b) {
    while (*a && *b)
        if (*a++ != *b++) return 0;
    return *a == *b;
}

/* ── Color parser ────────────────────────────────────────────────────────── */

static int sh_isxdigit(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
static int sh_xtoi(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
}

/* Returns 0xFFRRGGBB, or 0 on failure (sets *ok = 0). */
static uint32_t parse_color(const char *s, int *ok) {
    *ok = 1;
    /* Hex: #rrggbb */
    if (s[0] == '#') {
        const char *h = s + 1;
        for (int i = 0; i < 6; i++) if (!sh_isxdigit(h[i])) { *ok = 0; return 0; }
        uint32_t r = (uint32_t)(sh_xtoi(h[0]) << 4 | sh_xtoi(h[1]));
        uint32_t g = (uint32_t)(sh_xtoi(h[2]) << 4 | sh_xtoi(h[3]));
        uint32_t b = (uint32_t)(sh_xtoi(h[4]) << 4 | sh_xtoi(h[5]));
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    /* Named colors */
    static const struct { const char *name; uint32_t val; } tbl[] = {
        { "black",    0xFF000000u }, { "white",    0xFFFFFFFFu },
        { "red",      0xFFFF0000u }, { "green",    0xFF00CC44u },
        { "blue",     0xFF4488FFu }, { "yellow",   0xFFFFFF00u },
        { "cyan",     0xFF00FFFFu }, { "magenta",  0xFFFF00FFu },
        { "orange",   0xFFFF8800u }, { "purple",   0xFF9944FFu },
        { "pink",     0xFFFF88CCu }, { "gray",     0xFF888888u },
        { "darkgray", 0xFF444444u }, { "lime",     0xFF88FF00u },
        { "teal",     0xFF008888u }, { "navy",     0xFF000088u },
    };
    for (int i = 0; i < (int)(sizeof tbl / sizeof *tbl); i++)
        if (sh_streq(s, tbl[i].name)) return tbl[i].val;
    *ok = 0; return 0;
}

static void cmd_theme(const char *arg) {
    /* Split arg into two tokens */
    char tok1[32], tok2[32];
    int i = 0;
    while (*arg == ' ') arg++;
    while (*arg && *arg != ' ' && i < 31) tok1[i++] = *arg++;
    tok1[i] = '\0';
    while (*arg == ' ') arg++;
    i = 0;
    while (*arg && *arg != ' ' && i < 31) tok2[i++] = *arg++;
    tok2[i] = '\0';

    if (tok1[0] == '\0') {
        kprintf("  usage: theme <fg> <bg>\n");
        kprintf("  colors: black white red green blue yellow cyan magenta\n");
        kprintf("          orange purple pink gray darkgray lime teal navy\n");
        kprintf("          or #rrggbb hex  (e.g. theme #cdd6f4 #1e1e2e)\n");
        return;
    }
    if (tok2[0] == '\0') {
        kprintf("  theme: need two colors (fg and bg)\n");
        return;
    }

    int ok1, ok2;
    uint32_t fg = parse_color(tok1, &ok1);
    uint32_t bg = parse_color(tok2, &ok2);
    if (!ok1) { kprintf("  theme: unknown color '%s'\n", tok1); return; }
    if (!ok2) { kprintf("  theme: unknown color '%s'\n", tok2); return; }

    fbcon_set_colors(fg, bg);
    kprintf("phOS shell  (type 'help' for commands)\nphOS> ");
}

/* ── Built-in commands ───────────────────────────────────────────────────── */

static void cmd_help(void) {
    kprintf("  help              show this message\n");
    kprintf("  mem               physical memory statistics\n");
    kprintf("  uptime            time since boot\n");
    kprintf("  ls [path]         list files (default: root)\n");
    kprintf("  cat <path>        print a file\n");
    kprintf("  imgview <path>    display a PNG image\n");
    kprintf("  exec <file>       run an ELF (searches bin/ automatically)\n");
    kprintf("  ps                list tasks\n");
    kprintf("  kill <tid>        terminate a task by id\n");
    kprintf("  windows           list open WM windows\n");
    kprintf("  write <file> <t>  write text to a file (user/ prefix for phFS)\n");
    kprintf("  rm <file>         delete a file\n");
    kprintf("  mkdir <path>      create a directory\n");
    kprintf("  rmdir <path>      remove an empty directory\n");
    kprintf("  spawn             start a background demo task\n");
    kprintf("  drivers           list registered drivers\n");
    kprintf("  modprobe <name>   load drivers/<name>.driv from initrd\n");
    kprintf("  clear             clear the screen\n");
    kprintf("  reboot            reboot the system\n");
    kprintf("  kbtest            show PS/2 IRQ1 fire count\n");
    kprintf("  banner            show phOS banner and version info\n");
    kprintf("  theme <fg> <bg>   set terminal colors (name or #rrggbb)\n");
    kprintf("  ping <host>       send ICMP echo requests\n");
    kprintf("  panic [msg]       trigger a test kernel panic\n");
    kprintf("  crash             trigger a deliberate Page Fault to test the new BSOD\n");
    kprintf("  sectest           run security hardening self-test\n");
}

static void cmd_mem(void) {
    uint64_t fp  = pmm_free_page_count();
    uint64_t tp  = pmm_total_page_count();
    uint64_t used = tp - fp;
    kprintf("  Total : %5llu MB  (%llu pages)\n",
            tp   * 4096ULL / (1024ULL * 1024ULL), tp);
    kprintf("  Used  : %5llu MB  (%llu pages)\n",
            used * 4096ULL / (1024ULL * 1024ULL), used);
    kprintf("  Free  : %5llu MB  (%llu pages)\n",
            fp   * 4096ULL / (1024ULL * 1024ULL), fp);
}

static void cmd_uptime(void) {
    uint64_t ticks = pit_ticks();
    uint64_t sec   = ticks / 100;
    uint64_t cs    = ticks % 100;        /* centiseconds */
    kprintf("  %llu.%02llu seconds\n", sec, cs);
}

static void cmd_clear(void) {
    vga_clear();
    fbcon_clear();
}

static void cmd_banner(void) {
    kprintf("\n");
    kprintf("   ____  _      ___  ____\n");
    kprintf("  |  _ \\| |__  / _ \\/ ___|\n");
    kprintf("  | |_) | '_ \\| | | \\___ \\\n");
    kprintf("  |  __/| | | | |_| |___) |\n");
    kprintf("  |_|   |_| |_|\\___/|____/\n");
    kprintf("\n");
    kprintf("  Version  : 0.1.0-dev  (x86_64)\n");
    kprintf("  Kernel   : phOS -- Personal Hobby OS\n");
    kprintf("  Compiler : Clang  --target=x86_64-elf\n");
    kprintf("  Display  : %dx%d @ 32bpp (VBE linear framebuffer)\n",
            (int)fb_width(), (int)fb_height());
    kprintf("  Built    : " __DATE__ " " __TIME__ "\n");
    kprintf("\n");
}

static void cmd_reboot(void) {
    kprintf("  Rebooting...\n");
    /* Pulse the CPU reset line via the PS/2 controller */
    while (inb(0x64) & 0x02) {}
    outb(0x64, 0xFE);
    for (;;) __asm__ volatile("cli; hlt");   /* should not reach here */
}

typedef struct { int count; } ls_ctx_t;

static void ls_print(const char *name, vfs_node_type_t type,
                     uint32_t size, void *ctx) {
    ls_ctx_t *c = (ls_ctx_t *)ctx;
    c->count++;
    if (type == VFS_DIR)
        kprintf("  %s/\n", name);
    else
        kprintf("  %-24s  %u bytes\n", name, (unsigned)size);
}

static void cmd_ls(const char *arg) {
    ls_ctx_t c = {0};
    int r = vfs_readdir(arg, ls_print, &c);
    if (r < 0) { kprintf("  ls: not found\n"); return; }
    if (c.count == 0) kprintf("  (empty)\n");
}

static void cmd_cat(const char *arg) {
    if (*arg == '\0') { kprintf("  usage: cat <path>\n"); return; }
    int fd = vfs_open(arg);
    if (fd < 0) { kprintf("  cat: %s: not found\n", arg); return; }
    char buf[64];
    int n;
    char last = '\n';
    while ((n = vfs_read(fd, buf, sizeof(buf))) > 0) {
        for (int i = 0; i < n; i++) kputchar(buf[i]);
        last = buf[n - 1];
    }
    vfs_close(fd);
    if (last != '\n') kputchar('\n');
}

/* ── PNG image viewer ───────────────────────────────────────────────────── */

static void cmd_imgview(const char *arg)
{
    if (*arg == '\0') { kprintf("  usage: imgview <path>\n"); return; }

    vfs_stat_t st;
    if (vfs_stat(arg, &st) < 0) {
        kprintf("  imgview: %s: not found\n", arg);
        return;
    }
    if (st.size == 0) {
        kprintf("  imgview: %s: empty file\n", arg);
        return;
    }

    void *buf = kmalloc(st.size);
    if (!buf) { kprintf("  imgview: out of memory\n"); return; }

    int fd = vfs_open(arg);
    if (fd < 0) {
        kfree(buf);
        kprintf("  imgview: %s: open failed\n", arg);
        return;
    }

    uint32_t total = 0;
    int n;
    while (total < st.size &&
           (n = vfs_read(fd, (uint8_t *)buf + total, st.size - total)) > 0)
        total += (uint32_t)n;
    vfs_close(fd);

    /* Blit PNG to desktop background, then redraw window chrome on top */
    int err = png_blit_centered(0, 0, (int)fb_width(), (int)fb_height(),
                                buf, total);
    wm_redraw_chrome();
    kfree(buf);

    if (err)
        kprintf("  imgview: decode error %d\n", err);
    else
        kprintf("  %s\n", arg);
}

/* ── Multitasking commands ───────────────────────────────────────────────── */

static void cmd_ps(void) {
    sched_ps();
}

static void bg_task(void) {
    uint64_t last = pit_ticks();
    uint32_t n    = 0;
    for (;;) {
        uint64_t now = pit_ticks();
        if (now - last >= 100) {   /* every ~1 second at 100 Hz */
            last = now;
            n++;
            kprintf("  [bg tid=%u] heartbeat #%u  (uptime %llus)\n",
                    sched_current()->tid, n, now / 100);
        }
        sched_yield();
    }
}

static void cmd_spawn(void) {
    int tid = sched_spawn(bg_task, "bg");
    if (tid < 0) { kprintf("  spawn: no free task slots\n"); return; }
    kprintf("  spawned background task [tid=%d]\n", tid);
}

static int sh_has_slash(const char *s) {
    while (*s) if (*s++ == '/') return 1; return 0;
}

static void cmd_exec(const char *arg);  /* forward declaration */

static void cmd_sectest(void) {
    kprintf("  === Security Hardening Self-Test ===\n\n");

    /* ── 1. Verify EFER.NXE is set ──────────────────────────────────── */
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080U));
    kprintf("  [1] EFER.NXE (MSR 0xC0000080 bit 11) : %s\n",
            (lo & (1U << 11)) ? "SET   [PASS]" : "CLEAR [FAIL]");

    /* ── 2. Report user stack layout ────────────────────────────────── */
    uint32_t stack_base = 0x2000000U - (uint32_t)USER_STACK_PAGES * 4096U;
    uint32_t guard_page = stack_base - 4096U;
    kprintf("  [2] User stack layout (%u KB):\n",
            (unsigned)(USER_STACK_PAGES * 4));
    kprintf("      guard (unmapped): 0x%08x  <- overflow triggers #PF\n",
            (unsigned)guard_page);
    kprintf("      stack base      : 0x%08x\n", (unsigned)stack_base);
    kprintf("      stack top (RSP) : 0x02000000\n");

    /* ── 3. Userspace tests via sectest.elf ──────────────────────────── */
    kprintf("\n  [3] Launching sectest.elf ...\n");
    kprintf("      Positive tests print PASS/FAIL.\n");
    kprintf("      NX heap test: if NX works the task is killed by #PF\n");
    kprintf("      and serial.log shows: [FAULT] #PF in 'sectest'\n\n");
    cmd_exec("sectest.elf");

    /* ── 4. Canary test instructions ─────────────────────────────────── */
    kprintf("  [4] Heap canary: run 'exec canarytest.elf'\n");
    kprintf("      Expected: task exits and serial shows canary violation.\n");
}

static void cmd_exec(const char *arg) {
    if (*arg == '\0') { kprintf("  usage: exec <file>\n"); return; }

    /* If no slash given, search bin/ automatically */
    char path[128];
    if (!sh_has_slash(arg)) {
        path[0]='b'; path[1]='i'; path[2]='n'; path[3]='/';
        int i = 4, j = 0;
        while (arg[j] && i < 127) path[i++] = arg[j++];
        path[i] = '\0';
    } else {
        int i = 0;
        while (arg[i] && i < 127) { path[i] = arg[i]; i++; }
        path[i] = '\0';
    }

    vfs_stat_t st;
    if (vfs_stat(path, &st) < 0 || st.type != VFS_FILE) {
        kprintf("  exec: %s: not found\n", arg); return;
    }

    uint32_t size   = st.size;
    uint32_t npages = (size + 4095) / 4096;
    if (npages == 0) npages = 1;
    uint8_t *buf_phys = (uint8_t *)pmm_alloc_pages(npages);
    if (!buf_phys) { kprintf("  exec: out of memory\n"); return; }
    uint8_t *buf = (uint8_t *)PHYS_TO_VIRT(buf_phys);

    int fd = vfs_open(path);
    if (fd < 0) { pmm_free_pages(buf_phys, npages); kprintf("  exec: open failed\n"); return; }
    uint32_t got = 0;
    int n;
    while ((n = vfs_read(fd, buf + got, size - got)) > 0) got += (uint32_t)n;
    vfs_close(fd);

    kprintf("  exec: loading '%s' (%u bytes)\n", path, (unsigned)size);
    int tid = sched_spawn_user(buf, size, arg);
    pmm_free_pages(buf_phys, npages);
    if (tid < 0) { kprintf("  exec: failed\n"); return; }
    kprintf("  exec: started [tid=%d]  (waiting...)\n", tid);
    /* Wait for the process to exit — sched_waitpid yield-spins until it
     * transitions to TASK_ZOMBIE, then reaps the slot. */
    int32_t exit_code = 0;
    sched_waitpid(tid, &exit_code);
    kprintf("  exec: [tid=%d] exited  code=%d\n", tid, (int)exit_code);
}

static void cmd_ping(const char *arg) {
    if (*arg == '\0') { kprintf("  usage: ping <host_or_ip>\n"); return; }
    
    uint32_t target_ip = 0;
    
    /* Simple IPv4 dotted decimal parser */
    int is_ip = 1;
    int octets[4] = {0};
    int oct_idx = 0;
    for (int i = 0; arg[i]; i++) {
        if (arg[i] >= '0' && arg[i] <= '9') {
            octets[oct_idx] = octets[oct_idx] * 10 + (arg[i] - '0');
        } else if (arg[i] == '.') {
            oct_idx++;
            if (oct_idx > 3) { is_ip = 0; break; }
        } else {
            is_ip = 0; break;
        }
    }
    if (is_ip && oct_idx == 3) {
        target_ip = ((uint32_t)octets[0] << 24) | ((uint32_t)octets[1] << 16) |
                    ((uint32_t)octets[2] << 8) | (uint32_t)octets[3];
    } else {
        dns_query(arg);
        int timeout = 0;
        while ((target_ip = dns_get_result()) == 0 && timeout < 200) {
            if (timeout % 50 == 0 && timeout > 0) dns_query(arg); /* Retry every 500ms */
            sched_sleep(1);
            timeout++;
        }
    }
    
    if (target_ip == 0) {
        kprintf("  ping: could not resolve %s\n", arg);
        return;
    }
    
    kprintf("  Pinging %u.%u.%u.%u with 64 bytes of data:\n",
            (target_ip >> 24) & 0xFF, (target_ip >> 16) & 0xFF,
            (target_ip >> 8) & 0xFF, target_ip & 0xFF);
            
    for (int i = 0; i < 4; i++) {
        icmp_ping(target_ip);
        int timeout = 0;
        while (icmp_get_reply() == 0 && timeout < 100) {
            sched_sleep(1); /* 10ms * 100 = 1000ms */
            timeout++;
        }
        if (icmp_get_reply() == 0) {
            kprintf("  Request timed out.\n");
        }
        sched_sleep(100); /* 1 second between pings */
    }
}

/* ── Dispatch ────────────────────────────────────────────────────────────── */

static void dispatch(void) {
    /* skip leading spaces */
    char *p = line_buf;
    while (*p == ' ') p++;
    if (*p == '\0') return;

    /* extract command word */
    char cmd[64] = {0};
    int ci = 0;
    while (*p && *p != ' ' && ci < 63) cmd[ci++] = *p++;

    /* skip spaces; remainder is the argument */
    while (*p == ' ') p++;
    const char *arg = p;

    if (sh_streq(cmd, "help"))     { cmd_help();       return; }
    if (sh_streq(cmd, "mem"))      { cmd_mem();        return; }
    if (sh_streq(cmd, "uptime"))   { cmd_uptime();     return; }
    if (sh_streq(cmd, "ls"))       { cmd_ls(arg);      return; }
    if (sh_streq(cmd, "cat"))      { cmd_cat(arg);     return; }
    if (sh_streq(cmd, "imgview"))  { cmd_imgview(arg); return; }
    if (sh_streq(cmd, "exec"))     { cmd_exec(arg);    return; }
    if (sh_streq(cmd, "ps"))       { cmd_ps();         return; }
    if (sh_streq(cmd, "kill")) {
        if (*arg == '\0') { kprintf("  usage: kill <tid>\n"); return; }
        int tid = 0;
        const char *np = arg;
        while (*np >= '0' && *np <= '9') tid = tid * 10 + (*np++ - '0');
        if (sched_kill(tid) == 0)
            kprintf("  killed task [tid=%d]\n", tid);
        else
            kprintf("  kill: tid %d not found (or protected)\n", tid);
        return;
    }
    if (sh_streq(cmd, "windows"))  { wm_list();        return; }
    if (sh_streq(cmd, "write")) {
        /* write <file> <text ...> */
        if (*arg == '\0') { kprintf("  usage: write <file> <text>\n"); return; }
        const char *sp = arg;
        /* find end of filename token */
        while (*sp && *sp != ' ') sp++;
        if (*sp == '\0') { kprintf("  write: no text given\n"); return; }
        char fname[128]; int fi = 0;
        for (const char *q = arg; q < sp && fi < 127; q++) fname[fi++] = *q;
        fname[fi] = '\0';
        while (*sp == ' ') sp++; /* skip spaces before text */
        vfs_unlink(fname);
        int wfd = vfs_creat(fname);
        if (wfd < 0) { kprintf("  write: failed to create %s\n", fname); return; }
        uint32_t tlen = 0; const char *t = sp; while (t[tlen]) tlen++;
        vfs_write(wfd, sp, tlen);
        vfs_close(wfd);
        kprintf("  wrote %u bytes to %s\n", (unsigned)tlen, fname);
        return;
    }
    if (sh_streq(cmd, "rm")) {
        if (*arg == '\0') { kprintf("  usage: rm <file>\n"); return; }
        if (vfs_unlink(arg) == 0)
            kprintf("  removed %s\n", arg);
        else
            kprintf("  rm: %s: not found\n", arg);
        return;
    }
    if (sh_streq(cmd, "mkdir")) {
        if (*arg == '\0') { kprintf("  usage: mkdir <path>\n"); return; }
        if (vfs_mkdir(arg) == 0)
            kprintf("  created directory %s\n", arg);
        else
            kprintf("  mkdir: %s: failed (exists or parent missing)\n", arg);
        return;
    }
    if (sh_streq(cmd, "rmdir")) {
        if (*arg == '\0') { kprintf("  usage: rmdir <path>\n"); return; }
        if (vfs_rmdir(arg) == 0)
            kprintf("  removed directory %s\n", arg);
        else
            kprintf("  rmdir: %s: not found or not empty\n", arg);
        return;
    }
    if (sh_streq(cmd, "spawn"))    { cmd_spawn();      return; }
    if (sh_streq(cmd, "clear"))    { cmd_clear();          return; }
    if (sh_streq(cmd, "banner"))   { cmd_banner();         return; }
    if (sh_streq(cmd, "theme"))    { cmd_theme(arg);       return; }
    if (sh_streq(cmd, "ping"))     { cmd_ping(arg);        return; }
    if (sh_streq(cmd, "panic"))    {
        kernel_panic("%s", *arg ? arg : "test panic from shell");
        return;
    }
    if (sh_streq(cmd, "crash"))    {
        kprintf("Triggering a deliberate Page Fault...\n");
        volatile int *ptr = NULL;
        *ptr = 0xDEADBEEF; // This will trigger a Page Fault exception
        return;
    }
    if (sh_streq(cmd, "sectest"))  { cmd_sectest();        return; }
    if (sh_streq(cmd, "reboot"))   { cmd_reboot();         return; }
    if (sh_streq(cmd, "kbtest"))   {
        kprintf("  KB IRQ1 count : %d\n", kb_irq_count());
        kprintf("  serial ready  : %d\n", serial_received());
        kprintf("  PIC1 mask     : 0x%x\n", (unsigned)inb(0x21));
        kprintf("  PIC2 mask     : 0x%x\n", (unsigned)inb(0xA1));
        /* read 8042 command byte */
        while (inb(0x64) & 0x02);
        outb(0x64, 0x20);
        int _t = 100000; while (--_t && !(inb(0x64) & 0x01));
        kprintf("  8042 cmd byte : 0x%x%s\n",
                _t ? (unsigned)inb(0x60) : 0u,
                _t ? "" : " (TIMEOUT)");
        return;
    }
    if (sh_streq(cmd, "drivers"))  { drvm_list();      return; }
    if (sh_streq(cmd, "modprobe")) {
        if (*arg == '\0') { kprintf("  usage: modprobe <name>\n"); return; }
        /* Build path: drivers/<name>.driv */
        char path[128];
        int pi = 0;
        const char *pfx = "drivers/";
        while (*pfx) path[pi++] = *pfx++;
        const char *p2 = arg;
        while (*p2 && pi < 118) path[pi++] = *p2++;
        const char *sfx = ".driv";
        while (*sfx && pi < 127) path[pi++] = *sfx++;
        path[pi] = '\0';
        if (kmod_load(path) != 0)
            kprintf("  modprobe: failed to load %s\n", path);
        return;
    }

    kprintf("  '%s': unknown command (try 'help')\n", cmd);
}

/* ── Main loop ───────────────────────────────────────────────────────────── */

void shell_run(void) {
    kprintf("\nphOS shell  (type 'help' for commands)\n");
    kprintf("phOS> ");

    for (;;) {
        /* Accept input from PS/2 keyboard OR COM1 serial console */
        while (!kb_available() && !serial_received()) sched_sleep(1);

        char c = kb_available() ? kb_getchar() : serial_getchar();

        if (c == '\n' || c == '\r') {
            kputchar('\n');
            line_buf[line_len] = '\0';
            dispatch();
            line_len = 0;
            kprintf("phOS> ");

        } else if (c == '\b') {
            if (line_len > 0) {
                line_len--;
                kputchar('\b');
                kputchar(' ');
                kputchar('\b');
            }

        } else if ((unsigned char)c >= 0x20 && line_len < LINE_MAX - 1) {
            line_buf[line_len++] = c;
            kputchar(c);
        }
    }
}
