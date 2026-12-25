$ErrorActionPreference = "Stop"

. "D:\Tools_STM32\Espressif\Initialize-Idf.ps1" -IdfId esp-idf-840e576fcffdeeee367c533fdb29e312

$port = "COM4"
if ($args.Count -ge 1) { $port = $args[0] }

Set-Location $PSScriptRoot

Write-Host ""
Write-Host "============================================================"
Write-Host "  SG90 servo check"
Write-Host "  port: $port"
Write-Host "  after flashing, watch the servo arm sweep 0 -> 180 -> 0"
Write-Host "============================================================"
Write-Host ""

idf.py -p $port build flash
if ($LASTEXITCODE -ne 0) {
    Write-Host "BUILD OR FLASH FAILED"
    exit 1
}

Write-Host ""
Write-Host "=========== serial log (45s) ==========="
$py = "D:\Tools_STM32\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe"
$code = @"
import serial, time
s = serial.Serial("$port", 115200, timeout=0.2)
s.dtr = True
s.rts = False
end = time.time() + 45
while time.time() < end:
    data = s.read(4096)
    if data:
        print(data.decode("utf-8", "ignore"), end="", flush=True)
s.close()
"@
$code | & $py -
Write-Host ""
Write-Host "======================================="
