@echo off
chcp 65001 >nul
rem PGP110 一键测试：双击运行，默认纯内存启动（不写盘）。
rem 想刷到 boot 分区：test-boot.bat flash
rem 卡住了想回 Android：test-boot.bat recover
rem 只看设备：test-boot.bat check

setlocal
set MODE=%1
if "%MODE%"=="" set MODE=boot

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test-boot.ps1" -Mode %MODE%
echo.
echo ------------------------------------------------------------
echo 这个窗口可以关掉了。日志在同目录的 test-boot.log。
pause
