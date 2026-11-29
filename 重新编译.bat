@echo off
chcp 65001 >nul
cd /d "%~dp0"
title Backrooms Build

echo Rebuilding Backrooms (clean configure)...
python build.py --reconfigure
if errorlevel 1 (
    echo.
    echo [ERROR] Build failed. See messages above.
) else (
    echo.
    echo [OK] Build finished. Run 运行游戏.bat to play.
)
pause
