# phOS

**phOS** (Project Jarvis) is a hobby x86-64 operating system written from scratch in C and assembly. It boots into 64-bit long mode, providing a graphical desktop with a window manager, a VFS-backed RAM filesystem, a preemptive round-robin scheduler, ring-3 user processes, and a custom bytecode VM called phVM.

## Quick Start

### Prerequisites
- `nasm`
- `x86_64-elf-gcc` (or `clang --target=x86_64-elf`)
- `qemu-system-x86_64`

### Build and Run

Using Make (Linux/Unix):
```sh
make            # builds build/os.img
make run        # launches in QEMU with serial → stdio
```

Using PowerShell (Windows):
```powershell
.\build.ps1 build
.\run.ps1
```

## Documentation

The project documentation is split into several detailed modules:

- **[Architecture](docs/Architecture.md):** Boot sequence, Memory Management, Process Scheduling, and Virtual File System.
- **[Syscalls](docs/Syscalls.md):** The custom int 0x80 ABI and Linux x86-64 SYSCALL compatibility layer.
- **[Window Manager](docs/Window_Manager.md):** The GUI, compositor, VESA/GOP framebuffer, and desktop apps.
- **[User Library (libphos)](docs/User_Library.md):** API documentation for the ring-3 single-header C library.
- **[phVM](docs/phVM.md):** The custom stack-based bytecode virtual machine.

For an updated list of what is currently implemented vs what is missing, please check the **[STATUS](STATUS.md)** document.
