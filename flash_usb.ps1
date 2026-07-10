$ErrorActionPreference = "Stop"

$diskNumber = 3
$imagePath = "e:\PROJECTS!\jarvis\build\phos0.2.img"

Write-Host "Flashing OS Image to Disk $diskNumber..." -ForegroundColor Cyan

try {
    $disk = Get-Disk -Number $diskNumber
    if ($disk.BusType -ne 'USB') {
        Write-Host "Disk $diskNumber is not a USB drive! Aborting." -ForegroundColor Red
        Read-Host "Press Enter to exit"
        exit 1
    }

    Write-Host "Found USB drive: $($disk.FriendlyName) ($([math]::Round($disk.Size / 1GB, 2)) GB)" -ForegroundColor Yellow
    Write-Host "Cleaning disk partitions..." -ForegroundColor Cyan

    $diskpartScript = "select disk $diskNumber`nclean`nexit"
    $diskpartScript | diskpart | Out-Null

    Write-Host "Writing OS image to raw disk..." -ForegroundColor Cyan

    $bytes = [System.IO.File]::ReadAllBytes($imagePath)
    $path = "\\.\PhysicalDrive$diskNumber"
    $stream = New-Object System.IO.FileStream($path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite)
    $stream.Write($bytes, 0, $bytes.Length)
    $stream.Close()
    
    Write-Host "Flashing complete! You can now boot your IdeaPad from this USB drive." -ForegroundColor Green
} catch {
    Write-Host "Error flashing: $_" -ForegroundColor Red
}

Read-Host "Press Enter to exit"
