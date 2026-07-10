# phOS (jarvis) - LLM Context & Workspace Index

This document provides a comprehensive overview of the `phOS` workspace to provide immediate context for any LLM assistant, eliminating the need to re-index or explore the directory structure from scratch.

## Project Overview
**phOS** is a hobby x86-64 operating system written from scratch in C and assembly. It boots into 64-bit long mode, provides a graphical desktop with a window manager, a VFS-backed RAM filesystem, a preemptive round-robin scheduler, ring-3 user processes, and a custom bytecode VM (phVM).

## Directory Structure

### `bootloader/`
Contains the custom two-stage bootloader.
- `stage1.asm`: 512-byte MBR that loads stage 2 via BIOS int 13h.
- `stage2.asm`: Handles the 16-bit to 32-bit to 64-bit long mode transition and loads the kernel ELF from disk.

### `kernel/`
The core operating system kernel.
- `arch/`: Architecture-specific code (GDT, IDT, ISR stubs, PIT, SYSCALL/SYSRET gate).
- `mm/`: Memory management. PMM (bitmap allocator), heap (first-fit), VMM (4-level PML4).
- `sched/`: Preemptive round-robin scheduler, task states (including ZOMBIE), waitpid, and context switching.
- `fs/` & `vfs/`: In-memory RAM filesystem and Virtual File System abstraction layer.
- `initrd/`: Initial RAM disk parser (loads files into RAMFS during boot).
- `wm/` & `fb/`: Window Manager (compositor, window handling) and Framebuffer driver (VESA/GOP).
- `shell/`: Built-in kernel shell (ps, kill, run, ls, cat, etc.).
- `elf/`: Ring-3 user ELF loader (PT_LOAD segments, per-process PML4).
- `syscall/`: int 0x80 dispatcher and Linux x86-64 SYSCALL ABI compatibility layer.
- `drivers/`: Hardware drivers (serial COM1, RTC, PS/2 keyboard, RTL8139 stub).
- `net/`: Network stack (currently rudimentary/stubbed).
- `png/`: A tiny libpng-free PNG decoder for the boot splash.

### `phvm/`
A custom stack-based bytecode virtual machine and compiler.
- `phc.c`: Single-pass compiler (`.ph` source to `.pbc` bytecode).
- `phvm.c`: Bytecode interpreter with GC cleanup for dynamic arrays and strings.
- Can be built for the host (Windows/Linux) or as a phOS ring-3 target.

### `user/`
User-space ring-3 applications and libraries.
- `libphos.h`: A single-header standard C library implementation for user programs (syscall wrappers, malloc/free, printf, file I/O, string manipulation, etc.).
- Various user-space ELF programs that run on top of phOS.

### Scripts & Build Files
- `build.ps1` / `Makefile`: Build scripts for compiling the OS and creating the ISO/img files.
- `run.ps1` / `run_test.ps1`: Scripts to launch the OS in QEMU.
- `limine.conf`: Bootloader configuration (limine is used for the ISO build).
- `make_iso.py`, `generate_initrd.py`, etc.: Helper scripts for building the OS image.

## Architecture Highlights
- **Syscalls:** Supports a custom phOS ABI (int 0x80) and partial Linux x86-64 ABI (for musl-linked ELFs).
- **Memory:** 4 KB pages, NX-bit enabled for user data, cooperative/preemptive yielding.
- **Graphics:** Framebuffer allocated from PMM, mapped into user PML4 (`SYS_WM_GET_BUF`). Keyboard input is routed to the focused window's task stdin ring.

## Build and Run Instructions
The OS is typically built using `build.ps1` or `make` and run in QEMU:
- Windows (Powershell): `.\build.ps1 build` then `.\run.ps1`
- Unix (Make): `make` then `make run`

*For an updated list of what is currently implemented vs what is missing, check `STATUS.md` at the root of the workspace.*
