# run_test.ps1 - start QEMU, send 'exec hello.elf', take screenshot, dump serial log

$serial  = "E:\PROJECTS!\jarvis\serial.log"
$screen  = "E:\PROJECTS!\jarvis\screenshot.ppm"

Remove-Item -ErrorAction SilentlyContinue $serial, $screen

# Start QEMU
$proc = Start-Process -FilePath "qemu-system-x86_64" `
    -ArgumentList @(
        "-drive", "file=build/os.img,format=raw",
        "-m", "128M",
        "-accel", "whpx,kernel-irqchip=off",
        "-cpu", "qemu64",
        "-serial", "file:$serial",
        "-vga", "std",
        "-display", "sdl",
        "-monitor", "tcp:127.0.0.1:55556,server,nowait"
    ) -PassThru
Write-Host "QEMU PID $($proc.Id) started, waiting for boot..."
Start-Sleep -Seconds 6

# Connect to monitor with receive timeout
$client = New-Object System.Net.Sockets.TcpClient
$client.ReceiveTimeout = 2000
$client.Connect("127.0.0.1", 55556)
$stream = $client.GetStream()
$stream.ReadTimeout = 2000

function Send-Monitor($cmd) {
    $bytes = [System.Text.Encoding]::ASCII.GetBytes("$cmd`n")
    $stream.Write($bytes, 0, $bytes.Length)
    Start-Sleep -Milliseconds 200
    $buf = [byte[]]::new(4096)
    try { $n = $stream.Read($buf, 0, $buf.Length) } catch { $n = 0 }
}

# Drain banner
Send-Monitor ""

# Type 'exec hello.elf' then Enter
$keys = @("e","x","e","c","spc","h","e","l","l","o","period","e","l","f","ret")
foreach ($k in $keys) { Send-Monitor "sendkey $k" }
Write-Host "Keys sent, waiting for hello.elf to run..."
Start-Sleep -Seconds 4

# Screenshot
Send-Monitor "screendump $screen"
Write-Host "Screenshot requested"

$client.Close()

# Show serial log
Write-Host ""
Write-Host "=== Serial Log ==="
if (Test-Path $serial) { Get-Content $serial } else { Write-Host "(no serial.log)" }
