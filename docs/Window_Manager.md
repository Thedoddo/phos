# Window Manager and Graphics

phOS features a fully functional desktop environment driven by a custom window manager (WM) and a VESA/GOP framebuffer driver.

## Graphics Output

The `fb/` subsystem handles direct pixel output to the screen.
- At boot, phOS queries the hardware for a VESA/GOP framebuffer (preferring 1920x1080 resolution, or the best available).
- The framebuffer memory is allocated and managed by the Physical Memory Manager (PMM).

## Compositor and Window Management

The window manager (`kernel/wm/`) handles desktop composition and input routing.

### Window Buffers
Each GUI window allocates its own off-screen pixel buffer from the PMM.
- Using the `SYS_WM_GET_BUF` syscall, these pixel buffers are mapped into the user space PML4, allowing ring-3 applications to draw directly into their window's memory area with zero-copy overhead.

### Desktop Features
The compositor supports a standard overlapping window model:
- **Decorations**: Title bars, close buttons, and drag-to-move functionality.
- **Z-Order**: Layering windows on top of one another and handling focus changes.
- **Input Routing**: Keyboard events (from the PS/2 driver) are routed directly into the focused window's task stdin ring buffer.

### Built-in Desktop Applications
The OS ships with a set of built-in GUI apps demonstrating the WM capabilities:
- Terminal
- Clock
- File Manager
- Task Manager
