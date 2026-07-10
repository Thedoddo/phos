# Architecture

The phOS kernel is organized into several distinct subsystems. The core architecture targets x86-64 long mode.

## Boot Sequence

phOS uses a custom two-stage bootloader:
1. **Stage 1 (`bootloader/stage1.asm`)**: A 512-byte Master Boot Record (MBR) that loads Stage 2 via BIOS interrupt 13h.
2. **Stage 2 (`bootloader/stage2.asm`)**: Handles the transition from 16-bit real mode to 32-bit protected mode and finally to 64-bit long mode. It is responsible for loading the kernel ELF from disk, clearing the BSS segment, setting up the initial stack, and jumping to the kernel entry point.

Before the first line of C code executes, the CPUID long-mode checks are complete, and the Global Descriptor Table (GDT) and Interrupt Descriptor Table (IDT) are installed.

## Memory Management

Memory management in phOS is divided into physical memory management, virtual memory management, and heap allocation.

### Physical Memory Manager (PMM)
The PMM (`kernel/mm/pmm.c`) uses a bitmap to track physical page allocation. Memory is managed in 4 KB pages.

### Virtual Memory Manager (VMM)
The VMM (`kernel/mm/vmm.c`) implements a 4-level PML4 paging structure per user process, with the kernel mapped using huge-page identity mapping.
- Functions like `vmm_create`, `vmm_map_4k`, `vmm_unmap_4k` (which uses INVLPG), and `vmm_destroy` manage page tables.
- `vmm_translate` can walk 1 GB, 2 MB, and 4 KB pages.
- The NX-bit (no-execute) is enforced on user data pages to prevent code execution in data segments.

### Heap Allocator
The kernel uses a first-fit heap allocator (`kmalloc` / `kfree`). User-space processes request heap memory via the `SYS_SBRK` syscall, mapped starting at `0x40000000`.

## Process Scheduling & Execution

The scheduler (`kernel/sched/`) implements a preemptive round-robin algorithm driven by the PIT IRQ0 (typically a 10 ms quantum).

- **Task Limits**: The system currently supports a maximum of 16 concurrent tasks (`MAX_TASKS = 16`).
- **Context Switching**: The kernel supports cooperative yielding via `sched_yield`, saving and restoring the Interrupt Flag (IF).
- **Process State**: Tasks can spawn other tasks, resulting in a parent-child relationship (`parent_tid`). When a task exits via `sched_exit()`, it enters the `TASK_ZOMBIE` state, holding its exit code until it is reaped by the parent calling `sched_waitpid`.
- **User Processes**: Ring-3 user tasks are loaded from ELF files. The ELF loader maps `PT_LOAD` segments into a fresh, per-process PML4. The Task State Segment (TSS) RSP0 is updated on every context switch to ensure the correct kernel stack is used for syscall entry.

## Virtual File System (VFS) & RAMFS

Currently, all file storage in phOS is memory-backed.

- **initrd**: During boot, the initial RAM disk (initrd) is parsed, and files (such as the boot logo or user executables) are extracted into the RAMFS.
- **RAMFS**: An in-memory tree representing files and directories (`kernel/fs/`). Note that all data is lost upon reboot since there is currently no persistent block storage.
- **VFS Abstraction**: The VFS layer (`kernel/vfs/`) provides standard file operations: `open`, `read`, `write`, `creat`, `unlink`, `stat`, `readdir`, `seek`, and `close`.
