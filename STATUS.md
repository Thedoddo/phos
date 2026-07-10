# phOS — Status

**phOS** is a hobby x86-64 operating system written from scratch in C and
assembly.  It boots from a custom two-stage bootloader, runs entirely in
long mode (64-bit), and provides a graphical desktop with a window manager,
a VFS-backed filesystem, a preemptive round-robin scheduler, ring-3 user
processes, and a ported bytecode VM (phVM).

---

## Architecture

```
bootloader/stage1.asm   — 512-byte MBR: loads stage2 via BIOS int 13h
bootloader/stage2.asm   — 16→32→64-bit transition, loads kernel ELF from disk
kernel/
  arch/        — GDT, IDT, ISR stubs, PIT, SYSCALL/SYSRET gate
  mm/          — PMM (bitmap allocator), heap (first-fit), VMM (4-level PML4)
  sched/       — preemptive round-robin scheduler, TASK_ZOMBIE / waitpid
  fs/          — in-memory RAMFS
  vfs/         — VFS layer (open/read/write/stat/readdir/creat/unlink)
  initrd/      — initrd parser (loads files into RAMFS at boot)
  drivers/     — serial (COM1), RTC, PS/2 keyboard, RTL8139 stub
  shell/       — built-in kernel shell (ps, kill, run, ls, cat, …)
  wm/          — framebuffer compositor / window manager
  fb/          — VESA / GOP framebuffer driver
  elf/         — user ELF loader (PT_LOAD, entry point, per-process PML4)
  syscall/     — int 0x80 dispatcher + Linux x86-64 SYSCALL ABI compat layer
  png/         — tiny libpng-free PNG decoder (boot splash)
phvm/          — phVM bytecode VM (runs .pbc scripts, host + phOS targets)
user/          — user-space programs compiled as ring-3 ELFs
```

---

## What Works

### Boot
- [x] Two-stage bootloader (stage1 MBR + stage2 real→long mode)
- [x] Kernel loaded from disk as ELF; BSS cleared, stack set up
- [x] CPUID long-mode check; GDT/IDT installed before first C line

### Memory
- [x] PMM: bitmap physical page allocator (4 KB pages)
- [x] Heap: first-fit kernel allocator (`kmalloc` / `kfree`)
- [x] VMM: 4-level PML4 per user process; kernel huge-page identity map
  - `vmm_create` / `vmm_map_4k` / `vmm_unmap_4k` (+ INVLPG) / `vmm_destroy`
  - `vmm_translate` walks 1 GB / 2 MB / 4 KB pages
  - NX-bit (no-execute) on user data pages

### Scheduler
- [x] Preemptive round-robin via PIT IRQ0 (10 ms quantum)
- [x] Cooperative `sched_yield` with IF save/restore
- [x] `sched_spawn` (kernel tasks) + `sched_spawn_user` (ring-3 ELF tasks)
- [x] **MAX_TASKS = 16** (was 8)
- [x] TASK_ZOMBIE state — zombie tasks keep exit_code alive until reaped
- [x] `sched_exit_code(int)` — saves exit code, transitions to ZOMBIE
- [x] `sched_exit()` — wrapper for `sched_exit_code(0)`
- [x] `sched_waitpid(int tid, int32_t *out)` — yield-spins until child zombifies
- [x] Lazy kernel-stack reaper in `sched_yield` (frees DEAD + ZOMBIE stacks)
- [x] `parent_tid` recorded in `task_t` at spawn time
- [x] Per-task stdin ring buffer (64 bytes); push from WM, pop via `SYS_READ`
- [x] `sched_kill` / `sched_ps` / `sched_snapshot` (task manager feed)

### Ring-3 User Processes
- [x] ELF loader maps PT_LOAD segments into fresh per-process PML4
- [x] TSS RSP0 set on every context switch (kernel stack for syscall entry)
- [x] `gdt_set_kernel_stack` updates TSS before each user task runs
- [x] User stack: 64 KB, mapped NX below 0x2000000
- [x] Heap via `SYS_SBRK`; mmap region starts at 0x40000000

### Syscalls — phOS ABI (int 0x80)
| Number | Name         | Status |
|--------|--------------|--------|
| 1      | SYS_WRITE    | ✓ serial output |
| 2      | SYS_YIELD    | ✓ |
| 10–14  | SYS_WM_*     | ✓ window manager |
| 20–27  | SYS_OPEN … SYS_STAT | ✓ VFS |
| 28     | SYS_SBRK     | ✓ heap extension |
| 29     | SYS_READDIR  | ✓ |
| 30     | SYS_GETTIME  | ✓ RTC |
| 31     | SYS_MMAP     | ✓ anonymous mmap |
| **32** | **SYS_WAITPID** | **✓ new** |
| 60     | SYS_EXIT     | ✓ |

### Syscalls — Linux x86-64 SYSCALL ABI (for musl-linked ELFs)
- [x] read(0), write(1), open(2), close(3), fstat(5), lseek(8)
- [x] mmap(9) — anonymous only
- [x] mprotect(10) — always succeeds (no enforcement)
- [x] **munmap(11)** — **real implementation**: walks PML4, clears PTEs (INVLPG), frees PMM pages
- [x] brk(12), ioctl(16), writev(20)
- [x] **wait4(61)** — **new**: maps to `sched_waitpid`
- [x] getpid(39), exit(60), exit_group(231)
- [x] uname(63), arch_prctl(158) — FS/GS base via WRMSR/RDMSR
- [x] clock_gettime(228), set_tid_address(218), futex(202), set_robust_list(273)
- [x] openat(257), newfstatat(262), getrandom(318)

### Filesystem / VFS
- [x] RAMFS: in-memory tree, files and directories
- [x] initrd: parsed at boot, files extracted into RAMFS
- [x] VFS layer: open / read / write / creat / unlink / stat / readdir / seek / close
- [x] Logo PNG decoded and stored in RAMFS at `/initrd/logo.png`

### Window Manager / Graphics
- [x] VESA/GOP framebuffer (1920×1080 or best available)
- [x] Per-window pixel buffers allocated from PMM; mapped U/S into user PML4
- [x] Desktop compositor with title bar, drag, z-order, focus
- [x] Built-in desktop apps: Terminal, Clock, File Manager, Task Manager
- [x] `SYS_WM_GET_BUF` maps pixel buffer into user address space
- [x] Keyboard input routed to focused window's task stdin ring

### Shell
- [x] Built-in kernel shell with: `ps`, `kill`, `run <file>`, `ls`, `cat`,
      `help`, `clear`, `echo`, `time`, `reboot`

### Drivers
- [x] COM1 serial (debug output + userspace stdout)
- [x] CMOS RTC (`rtc_timestamp` returns seconds since 2000-01-01)
- [x] PS/2 keyboard (scancode set 1, shift/caps handling)
- [x] PIT 100 Hz (preemption timer + `sched_tick`)
- [x] RTL8139 NIC — stub (PCI detected, reset, RX buffer set up; TX not implemented)

### User-space library (`user/libphos.h`)
Single-header C library providing:
- [x] Syscall wrappers: `write`, `exit`, `yield`, `waitpid` (new)
- [x] `wm_create/present/destroy/poll/get_buf`
- [x] File I/O: `fs_open/read/write/close/seek/creat/unlink/stat/readdir`
- [x] `phos_mmap` / `phos_gettime`
- [x] `malloc` / `free` / `calloc` / `realloc` (first-fit, sbrk-backed)
- [x] `printf` / `sprintf` / `snprintf` / `fprintf` / `vsnprintf`
- [x] Full `FILE*` buffered I/O (`fopen/fclose/fread/fwrite/fgets/fputs/…`)
- [x] String: `strlen/strcpy/strcmp/strncmp/strcat/strchr/strstr/strdup/…`
- [x] `memset/memcpy/memmove/memcmp`
- [x] `qsort/bsearch`, `atoi/atol/strtol/strtoul`
- [x] `rand/srand`, `abs/labs/llabs`
- [x] `errno` + `strerror`
- [x] `setjmp/longjmp` (implemented in `user/setjmp.asm`)
- [x] Bitmap 5×7 font + pixel-drawing helpers (`px_fill_rect`, `px_str`, …)

### phVM (phOS native scripting)
- [x] **phc** — single-pass compiler: `.ph` source → `.pbc` bytecode
- [x] **phvm** — stack-based bytecode interpreter
  - Types: int64, float64, string, array, function, nil
  - Ops: arithmetic, comparison, logic, jumps, calls, builtins
  - Arrays: dynamic (tracked by GC)
- [x] **GC cleanup** (new): all `malloc`'d arrays and overflow strings are
      tracked in `gc_arrays[]` / `gc_strings[]` and freed by `ph_vm_cleanup()`
      at shutdown — eliminates all leaks in `phvm.exe` and phOS runs
- [x] Dual build: Windows/Linux host (`clang phvm.c phc.c -o phvm.exe`) and
      phOS ring-3 ELF (`-DPHOS_TARGET`)

---

## Known Gaps / TODO

- [ ] RTL8139 TX + UDP/TCP — network stack not started
- [ ] VFS persistence — all data is lost on reboot (RAMFS only)
- [ ] `SYS_MMAP` / `vmm_unmap_4k` do not track mmap'd regions yet; a
      follow-up realloc that shrinks and remaps could double-free a page if
      the same PA is returned by PMM and mmap'd twice
- [ ] phVM GC is ownership-by-creation, not reference-counted; copying an
      array value and then modifying it via `ARRAY_SET` on the copy mutates
      the original (no copy-on-write)
- [ ] No fork/exec — processes are spawned from the kernel shell with
      `sched_spawn_user`; no POSIX `fork()`
- [ ] No pipe / inter-process communication beyond stdin ring buffer
- [ ] RTL8139 driver stub only (no TX, no IP stack)
- [ ] `setjmp`/`longjmp` across `sched_yield` is undefined behaviour
- [ ] libphos `printf` truncates at 512 bytes

---

## Build

```sh
# Requires: nasm, x86_64-elf-gcc (or clang --target=x86_64-elf), qemu-system-x86_64
make            # builds build/os.img
make run        # launches in QEMU with serial → stdio

# Host phVM (Windows/Linux):
clang phvm/phvm.c phvm/phc.c -o phvm.exe
./phvm.exe phvm/test.pbc
```
