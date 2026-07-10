# run.ps1 — Launch phOS x86-64 in QEMU with SDL window
# From jarvis folder, run: .\run.ps1

Set-Location $PSScriptRoot

if (-not (Test-Path "build\os.img")) {
    Write-Host "Building first..."
    .\build.ps1 build
}

Write-Host "Launching phOS x86-64 in QEMU..."
Write-Host "Serial output → this window.  GUI → SDL window."
Write-Host "Close SDL window to quit.`n"

qemu-system-x86_64 `
    -cdrom "build/phos0.2.iso" `
    -drive "if=ide,index=1,media=disk,format=raw,file=build/data.img" `
    -display sdl `
    -serial stdio `
    -m 256M `
    -no-reboot `
    -no-shutdown `
    -net nic,model=rtl8139 `
    -net user
