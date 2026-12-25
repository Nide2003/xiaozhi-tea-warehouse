$ErrorActionPreference = "Continue"
. "D:\Tools_STM32\Espressif\Initialize-Idf.ps1" -IdfId esp-idf-840e576fcffdeeee367c533fdb29e312

Set-Location $PSScriptRoot
idf.py build
$code = $LASTEXITCODE

Write-Host ""
Write-Host "=============== BUILD DONE ==============="
Write-Host ("Exit code: " + $code)
if ($code -eq 0) { Write-Host "OK: bin file is build\sr04_servo_qc.bin" } else { Write-Host "FAILED: check messages above" }
Write-Host "=========================================="
