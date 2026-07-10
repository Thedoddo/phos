# WM Drag Responsiveness Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make phOS window dragging and small visual updates feel more responsive by avoiding full-screen flushes when only a small screen region changed.

**Architecture:** Keep the existing full compositor as the correctness fallback. Add a framebuffer rectangle flush API, track dirty rectangles for drag frames, and use partial VRAM copies for drag-only updates while full content/theme/layout changes still repaint and flush the whole screen.

**Tech Stack:** Freestanding C/C++ kernel code, Limine framebuffer, PS/2 mouse, PIT-driven WM task, PowerShell build script.

---

### Task 1: Framebuffer Rect Flush API

**Files:**
- Modify: `kernel/include/fb/fb.h`
- Modify: `kernel/fb/fb.c`
- Create: `tests/fb_dirty_rect_test.c`

- [ ] **Step 1: Write failing host-side test**

Create `tests/fb_dirty_rect_test.c` with a tiny copy routine model that expects a clipped rectangle to copy fewer pixels than a full screen and to leave outside pixels untouched.

- [ ] **Step 2: Run test to verify it fails**

Run: `gcc tests/fb_dirty_rect_test.c -o tests/fb_dirty_rect_test.exe && tests\fb_dirty_rect_test.exe`
Expected: fail before the helper exists.

- [ ] **Step 3: Add API**

Add `void fb_flush_rect(int x, int y, int w, int h);` beside `fb_flush()`.

- [ ] **Step 4: Implement clipped row copy**

In `fb.c`, implement `fb_flush_rect()` by clipping to screen bounds and copying rows from the packed shadow buffer to VRAM using the real framebuffer pitch.

- [ ] **Step 5: Run test and kernel build**

Run: `gcc tests/fb_dirty_rect_test.c -o tests/fb_dirty_rect_test.exe && tests\fb_dirty_rect_test.exe`
Run: `powershell -ExecutionPolicy Bypass -File .\build.ps1`

### Task 2: Dirty Rect Drag Frames

**Files:**
- Modify: `kernel/wm/Desktop.hpp`
- Modify: `kernel/wm/Desktop.cpp`

- [ ] **Step 1: Track previous window bounds**

Add old/new rectangle fields around drag and resize updates.

- [ ] **Step 2: Replace drag throttle**

Remove the every-third-tick drag cap. Drag frames should render at PIT cadence when mouse position changes.

- [ ] **Step 3: Use partial flush for drag-only frames**

After a drag-only composite, flush the union of the old window rect, new window rect, and cursor rect with small padding. Use full `fb_flush()` for content, launcher, taskbar, note, resize, and non-drag changes.

- [ ] **Step 4: Build**

Run: `powershell -ExecutionPolicy Bypass -File .\build.ps1`

### Task 3: Verification

**Files:**
- Inspect: build output
- Inspect: `git diff -- kernel/include/fb/fb.h kernel/fb/fb.c kernel/wm/Desktop.hpp kernel/wm/Desktop.cpp tests/fb_dirty_rect_test.c`

- [ ] **Step 1: Run host test**

Run: `gcc tests/fb_dirty_rect_test.c -o tests/fb_dirty_rect_test.exe && tests\fb_dirty_rect_test.exe`
Expected: pass.

- [ ] **Step 2: Build phOS**

Run: `powershell -ExecutionPolicy Bypass -File .\build.ps1`
Expected: exit code 0.

- [ ] **Step 3: Review diff**

Confirm no unrelated files changed and no full-screen flush behavior was removed for non-drag updates.
