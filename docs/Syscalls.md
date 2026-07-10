# Syscalls and ABI

phOS provides a hybrid syscall interface, handling system calls via the `int 0x80` dispatcher. It supports both a custom native ABI and a partial Linux x86-64 SYSCALL ABI compatibility layer to allow running statically linked (e.g., musl-libc) Linux executables.

## Custom phOS ABI (int 0x80)

The native phOS ABI uses the following syscall numbers:

| Number | Name | Description / Status |
|--------|--------------|----------------------|
| 1 | `SYS_WRITE` | Serial output / terminal out |
| 2 | `SYS_YIELD` | Cooperative yield |
| 10–14 | `SYS_WM_*` | Window manager interactions |
| 20–27 | `SYS_OPEN` … `SYS_STAT`| VFS operations |
| 28 | `SYS_SBRK` | Heap extension |
| 29 | `SYS_READDIR`| Directory reading |
| 30 | `SYS_GETTIME`| RTC timestamp retrieval |
| 31 | `SYS_MMAP` | Anonymous memory mapping |
| 32 | `SYS_WAITPID`| Wait for child process (Yield-spins until child zombifies) |
| 60 | `SYS_EXIT` | Process termination |

## Linux x86-64 SYSCALL ABI Compatibility

To support porting standard C applications (compiled via `x86_64-elf-gcc` and a libc), phOS partially implements the Linux x86-64 SYSCALL ABI.

### Supported Linux Syscalls

- **File I/O:**
  - `read(0)`
  - `write(1)`
  - `open(2)`
  - `close(3)`
  - `fstat(5)`
  - `lseek(8)`
  - `writev(20)`
  - `openat(257)`
  - `newfstatat(262)`
- **Memory Management:**
  - `mmap(9)` (Anonymous mapping only)
  - `mprotect(10)` (Stubbed, always succeeds without enforcement)
  - `munmap(11)` (Walks PML4, clears PTEs, and frees PMM pages)
  - `brk(12)`
- **Process & Control:**
  - `ioctl(16)`
  - `getpid(39)`
  - `exit(60)`
  - `wait4(61)` (Maps internally to `sched_waitpid`)
  - `exit_group(231)`
- **System Info & Threading:**
  - `uname(63)`
  - `arch_prctl(158)` (FS/GS base via WRMSR/RDMSR)
  - `futex(202)`
  - `set_tid_address(218)`
  - `clock_gettime(228)`
  - `set_robust_list(273)`
  - `getrandom(318)`

This compatibility layer allows many standard programs to run unmodified, though advanced networking and multi-threading features may be incomplete or stubbed out.
