# =============================================================================
# build.ps1 — Windows-native build script for phOS
# Uses: clang (--target=x86_64-elf), ld.lld, llvm-objcopy, nasm, qemu
#
# Usage:
#   .\build.ps1          # build only
#   .\build.ps1 run      # build + launch QEMU
#   .\build.ps1 debug    # build + launch QEMU with GDB stub on :1234
#   .\build.ps1 clean    # delete build/
# =============================================================================

param(
    [string]$Action = "build"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# ── Configuration ─────────────────────────────────────────────────────────────

$CC      = "clang"
$LD      = "ld.lld"
$OBJCOPY = "llvm-objcopy"
$AS      = "nasm"
$QEMU    = "qemu-system-x86_64"

# Clang built-in headers (stdint.h, stdarg.h, etc.) live in the resource dir
$CLANG_RESOURCE_DIR = (& clang --print-resource-dir 2>$null).Trim()
$CLANG_BUILTINS     = Join-Path $CLANG_RESOURCE_DIR "include"

$CC_TARGET = "--target=x86_64-elf"
$CC_FLAGS  = @(
    $CC_TARGET,
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-pic",
    "-mno-red-zone",
    "-mno-mmx",
    "-mno-sse",
    "-mno-sse2",
    "-nostdlib",
    "-mcmodel=kernel",
    "-isystem", $CLANG_BUILTINS,
    "-Wall",
    "-Wextra",
    "-O2",
    "-Ikernel/include",
    "-Ikernel",
    # lodepng: compile only the decoder, no disk I/O, no C++ wrapper,
    # use our own kmalloc/krealloc/kfree instead of stdlib allocators
    "-DLODEPNG_NO_COMPILE_DISK",
    "-DLODEPNG_NO_COMPILE_ENCODER",
    "-DLODEPNG_NO_COMPILE_CPP",
    "-DLODEPNG_NO_COMPILE_ALLOCATORS"
)

# Flags for kernel C++ sources (.cpp)
$CXX_FLAGS = @(
    $CC_TARGET,
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-pic",
    "-mno-red-zone",
    "-mno-mmx",
    "-mno-sse",
    "-mno-sse2",
    "-nostdlib",
    "-mcmodel=kernel",
    "-isystem", $CLANG_BUILTINS,
    "-Wall",
    "-Wextra",
    "-O2",
    "-Ikernel/include",
    "-Ikernel",
    "-std=c++20",
    "-fno-exceptions",
    "-fno-rtti"
)

$KERNEL_LBA     = 17
$KERNEL_SECTORS = 1280         # must match stage2.asm KERNEL_SECTORS
$IMG_SIZE_MB    = 64

$BuildDir = "build"

# ── Helpers ───────────────────────────────────────────────────────────────────

function Info($msg)  { Write-Host "  [>] $msg" -ForegroundColor Cyan }
function Ok($msg)    { Write-Host "  [+] $msg" -ForegroundColor Green }
function Err($msg)   { Write-Host "  [!] $msg" -ForegroundColor Red; exit 1 }

function Run-Cmd {
    param([string]$Exe, [string[]]$Params)
    # Temporarily use Continue so clang/ld stderr warnings don't throw
    # NativeCommandError (which would corrupt $LASTEXITCODE).
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $Exe @Params
    $rc = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($rc -ne 0) {
        Err "Command failed: $Exe $($Params -join ' ')"
    }
}

function Ensure-Dir($path) {
    if (-not (Test-Path $path)) {
        New-Item -ItemType Directory -Path $path -Force | Out-Null
    }
}

# ── Generate initrd ─────────────────────────────────────────────────────────────────────────────

function Generate-Initrd {
    Info "Generating initrd via Python..."
    Run-Cmd "python" @("generate_initrd.py")
    
    Info "Assembling kernel/initrd/initrd_data.asm..."
    Run-Cmd $AS @("-f", "elf64", "kernel/initrd/initrd_data.asm", "-o", "build/kernel/initrd/initrd_data.obj")
}

# ── Build user programs ────────────────────────────────────────────────────────
# Compiles every *.c in user/ as a freestanding ELF64 static executable and
# drops the .elf into initrd/ so Generate-Initrd picks it up automatically.

function Build-UserPrograms {
    if (-not (Test-Path "user")) { return }   # no user/ dir yet — skip
    Ensure-Dir "build\user"
    Ensure-Dir "initrd\bin"

    $user_flags = @(
        "--target=x86_64-elf",
        "-ffreestanding", "-fno-pic", "-fno-stack-protector",
        "-mno-red-zone", "-mno-mmx", "-mno-sse", "-mno-sse2",
        "-nostdlib", "-O2"
    )

    # Always compile crt0.c first — it provides _start, __cxa_atexit, etc.
    $crt0_obj = $null
    if (Test-Path "user\crt0.c") {
        $crt0_obj = "build\user\crt0.obj"
        Info "Compiling user/crt0.c..."
        Run-Cmd $CC ($user_flags + @("-c", "user\crt0.c", "-o", $crt0_obj))
    }

    # Assemble setjmp.asm — provides setjmp / longjmp
    $setjmp_obj = $null
    if (Test-Path "user\setjmp.asm") {
        $setjmp_obj = "build\user\setjmp.obj"
        Info "Assembling user/setjmp.asm..."
        Run-Cmd $AS @("-f", "elf64", "user\setjmp.asm", "-o", $setjmp_obj)
    }

    $files = Get-ChildItem -Path "user" -File -Filter "*.c" -ErrorAction SilentlyContinue |
             Where-Object { $_.Name -ne "crt0.c" }   # crt0 is already compiled above
    foreach ($f in $files) {
        $name = [System.IO.Path]::GetFileNameWithoutExtension($f.Name)
        $obj  = "build\user\$name.obj"
        $elf  = "initrd\bin\$name.elf"

        Info "Compiling user/$($f.Name)..."
        Run-Cmd $CC ($user_flags + @("-c", $f.FullName, "-o", $obj))

        Info "Linking user/$name.elf..."
        $link_args = @("-nostdlib", "-static", "-T", "user/user.ld")
        if ($crt0_obj)   { $link_args += $crt0_obj   }   # crt0 first → _start defined
        if ($setjmp_obj) { $link_args += $setjmp_obj  }   # setjmp / longjmp
        $link_args += @($obj, "-o", $elf)
        Run-Cmd $LD $link_args
    }

    # Compile multi-file apps (directories inside user/)
    $dirs = Get-ChildItem -Path "user" -Directory -ErrorAction SilentlyContinue
    foreach ($d in $dirs) {
        $name = $d.Name
        $elf  = "initrd\bin\$name.elf"
        Ensure-Dir "build\user\$name"

        $app_files = Get-ChildItem -Path $d.FullName -Filter "*.c" -ErrorAction SilentlyContinue
        if ($app_files.Count -eq 0) { continue }

        $app_objs = @()
        foreach ($f in $app_files) {
            $fname = [System.IO.Path]::GetFileNameWithoutExtension($f.Name)
            $obj   = "build\user\$name\$fname.obj"
            Info "Compiling user/$name/$($f.Name)..."
            Run-Cmd $CC ($user_flags + @("-c", $f.FullName, "-o", $obj))
            $app_objs += $obj
        }

        Info "Linking user/$name.elf..."
        $link_args = @("-nostdlib", "-static", "-T", "user/user.ld")
        if ($crt0_obj)   { $link_args += $crt0_obj   }
        if ($setjmp_obj) { $link_args += $setjmp_obj  }
        $link_args += $app_objs
        $link_args += @("-o", $elf)
        Run-Cmd $LD $link_args
    }
}

function Do-Clean {
    if (Test-Path $BuildDir) {
        Remove-Item -Recurse -Force $BuildDir
        Ok "Cleaned $BuildDir/"
    } else {
        Ok "Nothing to clean."
    }
}

# ── Build loadable drivers (.driv) ────────────────────────────────────────────
# Compiles every *.c in drivers/ as a freestanding ELF64 ET_REL object and
# drops the .driv file into initrd/drivers/ for kmod_load() to find at boot.

function Build-Drivers {
    if (-not (Test-Path "drivers")) { return }   # no drivers/ dir yet — skip
    Ensure-Dir "build\drivers"
    Ensure-Dir "initrd\drivers"

    $drv_flags = @(
        "--target=x86_64-elf",
        "-ffreestanding", "-fno-pic", "-fno-stack-protector",
        "-mno-red-zone", "-mno-mmx", "-mno-sse", "-mno-sse2",
        "-nostdlib", "-mcmodel=large", "-O2",
        "-Ikernel/include",
        "-Ikernel",
        "-DLV_CONF_INCLUDE_SIMPLE",
        "-c"   # ET_REL output — no linking
    )

    $files = Get-ChildItem -Path "drivers" -Filter "*.c" -ErrorAction SilentlyContinue
    foreach ($f in $files) {
        $name = [System.IO.Path]::GetFileNameWithoutExtension($f.Name)
        $out  = "initrd\drivers\$name.driv"

        Info "Compiling driver $($f.Name) -> $out ..."
        Run-Cmd $CC ($drv_flags + @($f.FullName, "-o", $out))
    }
}

# ── Build phVM ────────────────────────────────────────────────────────────────
# Builds two phVM targets:
#   phvm\phvm.exe  — Windows host (run .pbc or compile+run .ph)
#   initrd\bin\phvm.elf — phOS user program (run .pbc inside phOS)
# Also builds the standalone compiler:
#   phvm\phc.exe   — Windows host compiler only

function Build-PhVM {
    if (-not (Test-Path "phvm")) { return }
    Ensure-Dir "build\phvm"
    Ensure-Dir "initrd\bin"

    # ── Windows host build (phvm.exe = vm + compiler combined) ───────────────
    Info "Building phvm\phvm.exe (Windows host)..."
    Run-Cmd gcc @(
        "-DPHVM_NO_MAIN",
        "phvm\phvm.c", "phvm\phc.c", "phvm\phvm_host.c",
        "-o", "phvm\phvm.exe",
        "-O2", "-Wno-unused-function"
    )
    Ok "phvm\phvm.exe built"

    # ── phOS user ELF (vm only — no compiler on target) ──────────────────────
    # Uses crt0 so it has a real _start entry point under phOS
    $crt0_obj = if (Test-Path "user\crt0.c") { "build\user\crt0.obj" } else { $null }
    $setjmp_obj = if (Test-Path "build\user\setjmp.obj") { "build\user\setjmp.obj" } else { $null }

    Info "Compiling phvm\phvm.c for phOS..."
    $phos_flags = @(
        "--target=x86_64-elf",
        "-ffreestanding", "-fno-pic", "-fno-stack-protector",
        "-mno-red-zone", "-mno-mmx", "-mno-sse", "-mno-sse2",
        "-nostdlib", "-O2",
        "-DPHOS_TARGET",
        "-Iphvm",
        "-c", "phvm\phvm.c", "-o", "build\phvm\phvm.obj"
    )
    Run-Cmd clang $phos_flags

    Info "Linking initrd\bin\phvm.elf..."
    $link_args = @("-nostdlib", "-static", "-T", "user/user.ld")
    if ($crt0_obj)   { $link_args += $crt0_obj }
    if ($setjmp_obj) { $link_args += $setjmp_obj }
    $link_args += @("build\phvm\phvm.obj", "-o", "initrd\bin\phvm.elf")
    Run-Cmd ld.lld $link_args
    Ok "initrd\bin\phvm.elf built"
}

# ── Build ─────────────────────────────────────────────────────────────────────

function Do-Build {
    Ensure-Dir $BuildDir

    # ── Build user programs (outputs go into initrd/) ────────────────────────
    Build-UserPrograms

    # ── Build phVM (Windows exe + phOS ELF) ──────────────────────────────────
    Build-PhVM

    # ── Build loadable drivers (outputs go into initrd/drivers/) ─────────────
    Build-Drivers

    # ── Generate initrd data (creates kernel\initrd\initrd_data.c) ───────────
    Info "Generating initrd..."
    Generate-Initrd

    # ── Compile kernel C sources ─────────────────────────────────────────────
    $c_files = Get-ChildItem -Path "kernel" -Recurse -Filter "*.c" |
               Select-Object -ExpandProperty FullName

    $obj_files = [System.Collections.Generic.List[string]]::new()

    foreach ($src in $c_files) {
        $rel  = $src.Substring((Get-Location).Path.Length + 1)  # e.g. kernel\main.c
        $obj  = Join-Path $BuildDir ($rel -replace '\.c$', '.obj')
        Ensure-Dir (Split-Path $obj)

        Info "Compiling $rel..."
        Run-Cmd $CC ($CC_FLAGS + @("-c", $src, "-o", $obj))
        $obj_files.Add($obj)
    }

    # ── Compile kernel C++ sources ───────────────────────────────────────────
    $cpp_files = Get-ChildItem -Path "kernel" -Recurse -Filter "*.cpp" |
                 Select-Object -ExpandProperty FullName

    foreach ($src in $cpp_files) {
        $rel  = $src.Substring((Get-Location).Path.Length + 1)
        $obj  = Join-Path $BuildDir ($rel -replace '\.cpp$', '.cpp.obj')
        Ensure-Dir (Split-Path $obj)

        Info "Compiling $rel..."
        Run-Cmd $CC ($CXX_FLAGS + @("-c", $src, "-o", $obj))
        $obj_files.Add($obj)
    }

    # ── Assemble kernel ASM sources ──────────────────────────────────────────
    $asm_files = Get-ChildItem -Path "kernel" -Recurse -Filter "*.asm" |
                 Select-Object -ExpandProperty FullName

    foreach ($src in $asm_files) {
        $rel  = $src.Substring((Get-Location).Path.Length + 1)
        $obj  = Join-Path $BuildDir ($rel -replace '\.asm$', '.asm.obj')
        Ensure-Dir (Split-Path $obj)

        Info "Assembling $rel..."
        Run-Cmd $AS @("-f", "elf64", $src, "-o", $obj)
        $obj_files.Add($obj)
    }

    # ── Link kernel ELF ──────────────────────────────────────────────────────
    Info "Linking kernel.elf..."
    $elf = "$BuildDir/kernel.elf"
    Run-Cmd $LD (@("-T", "link.ld", "-nostdlib") + $obj_files + @("-o", $elf))

    # ── Strip to flat binary ─────────────────────────────────────────────────
    Info "Extracting kernel.bin..."
    $bin = "$BuildDir/kernel.bin"
    Run-Cmd $OBJCOPY @("-O", "binary", $elf, $bin)

    # ── Build disk image ─────────────────────────────────────────────────────
    Info "Building disk image with Limine..."
    $img_path = "$BuildDir/phos0.2.iso"
    
    Run-Cmd python @("make_iso.py")
    
    # ── Create data disk (phFS) if it doesn't exist yet ─────────────────────
    $data_path = "$BuildDir/data.img"
    if (-not (Test-Path $data_path)) {
        Info "Creating blank data disk (8 MB)..."
        $data_img = New-Object byte[] (8 * 1024 * 1024)
        [System.IO.File]::WriteAllBytes((Join-Path (Get-Location) $data_path), $data_img)
        Ok "Created $data_path  (phFS will auto-format on first boot)"
    }

    Ok "Build complete → $img_path"
    Ok "  data  : $data_path"
    Ok ""
    Ok "  Run with:"
    Ok "  qemu-system-x86_64 -cdrom build/phos0.2.iso -drive format=raw,file=build/data.img,if=ide,index=1 -accel whpx,kernel-irqchip=off -cpu qemu64 -vga std -display sdl -serial file:serial.log -m 128M"
}

# ── Run / Debug ───────────────────────────────────────────────────────────────

function Do-Run {
    Do-Build
    Info "Launching QEMU..."
    & $QEMU `
        -cdrom "$BuildDir/phos0.2.iso" `
        -drive "if=ide,index=1,media=disk,format=raw,file=$BuildDir/data.img" `
        -serial stdio `
        -m 256M `
        -no-reboot `
        -no-shutdown `
        -net nic,model=rtl8139 `
        -net user `
        -display sdl
}

function Do-Debug {
    Do-Build
    Info "Launching QEMU with GDB stub on :1234 (paused)..."
    Info "Connect with: gdb $BuildDir/kernel.elf -ex 'target remote :1234'"
    & $QEMU `
        -cdrom "$BuildDir/phos0.2.iso" `
        -drive "if=ide,index=1,media=disk,format=raw,file=$BuildDir/data.img" `
        -serial stdio `
        -m 256M `
        -no-reboot `
        -no-shutdown `
        -s -S
}

# ── Dispatch ──────────────────────────────────────────────────────────────────

switch ($Action.ToLower()) {
    "clean" { Do-Clean }
    "run"   { Do-Run }
    "debug" { Do-Debug }
    "build" { Do-Build }
    default { Err "Unknown action '$Action'. Use: build | run | debug | clean" }
}
