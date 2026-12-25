$Host.UI.RawUI.WindowTitle = '舵机自检 - COM4 串口监视'
try {
    $Host.UI.RawUI.WindowSize = New-Object System.Management.Automation.Host.Size(100, 32)
    $Host.UI.RawUI.BufferSize = New-Object System.Management.Automation.Host.Size(100, 200)
} catch {}
chcp 65001 > $null
Write-Host ''
Write-Host '  舵机自检窗口：正转 -> 停 -> 反转 -> 停，每步 1.5 秒循环' -ForegroundColor Cyan
Write-Host '  关掉本窗口即停止监视' -ForegroundColor DarkGray
Write-Host ''
& 'D:\Tools_STM32\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe' 'D:\ESP project\xiaozhi-esp32-main\qc_servo\servo_monitor.py' COM4
