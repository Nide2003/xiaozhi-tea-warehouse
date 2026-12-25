@echo off
chcp 65001 >nul
title 舵机自检 - COM4 串口监视
echo.
echo   舵机自检窗口：正转 -^> 停 -^> 反转 -^> 停，每步 1.5 秒循环
echo   关掉本窗口即停止监视
echo.
"D:\Tools_STM32\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe" "D:\ESP project\xiaozhi-esp32-main\qc_servo\servo_monitor.py" COM4
echo.
echo 监视已结束，按任意键关闭
pause >nul
