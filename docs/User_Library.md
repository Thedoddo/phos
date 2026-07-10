# User Library (`libphos`)

The `user/libphos.h` header acts as a single-header standard C library for phOS. It provides everything a basic ring-3 application needs to interact with the kernel.

## Core Services

- **Syscall Wrappers:** Convenient C functions mapping to `int 0x80`, such as `write`, `exit`, `yield`, and the newly added `waitpid`.
- **Window Management:** API for creating and managing GUI windows: `wm_create`, `wm_present`, `wm_destroy`, `wm_poll`, and `wm_get_buf`.
- **File I/O (VFS):** Direct system calls for file manipulation: `fs_open`, `fs_read`, `fs_write`, `fs_close`, `fs_seek`, `fs_creat`, `fs_unlink`, `fs_stat`, and `fs_readdir`.
- **Memory & Time:** `phos_mmap` and `phos_gettime`.

## Standard C Library Implementation

`libphos` implements a significant portion of standard libc functionality from scratch:

- **Memory Allocation (`stdlib.h`):** `malloc`, `free`, `calloc`, and `realloc`. This allocator is first-fit and backed by the `SYS_SBRK` system call.
- **Formatted Print (`stdio.h`):** `printf`, `sprintf`, `snprintf`, `fprintf`, and `vsnprintf`. Note: `printf` currently truncates output at 512 bytes.
- **Buffered I/O (`stdio.h`):** Full `FILE*` operations, including `fopen`, `fclose`, `fread`, `fwrite`, `fgets`, `fputs`, and more.
- **String Manipulation (`string.h`):** `strlen`, `strcpy`, `strcmp`, `strncmp`, `strcat`, `strchr`, `strstr`, `strdup`, etc.
- **Memory Blocks (`string.h`):** `memset`, `memcpy`, `memmove`, and `memcmp`.
- **Utilities (`stdlib.h`):** `qsort`, `bsearch`, `atoi`, `atol`, `strtol`, `strtoul`, `rand`, `srand`, `abs`, `labs`, `llabs`.
- **Error Handling (`errno.h`):** Global `errno` and `strerror`.
- **Non-local Jumps (`setjmp.h`):** `setjmp` and `longjmp` (implemented natively in `user/setjmp.asm`). *Note: Jumping across `sched_yield` is undefined behaviour.*

## Graphics Helpers

To assist with rendering, the library includes:
- A built-in bitmap 5x7 font.
- Pixel-drawing helpers like `px_fill_rect` and `px_str` for drawing directly to window buffers.
