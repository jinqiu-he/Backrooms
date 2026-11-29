@echo off
chcp 65001 >nul
cd /d "%~dp0"
title Backrooms Launcher

if not exist "Backrooms.exe" (
    echo [!] Backrooms.exe not found. Building now...
    python build.py
    if errorlevel 1 (
        echo.
        echo [ERROR] Build failed. See messages above.
        pause
        exit /b 1
    )
)

echo Starting Backrooms...
echo.
echo   WASD ......... walk
echo   Shift ........ hold to run
echo   Space ........ jump
echo   Mouse ........ look around (captured on start)
echo   Arrows ....... look around (backup)
echo   F11 .......... toggle fullscreen
echo   M ............ toggle minimap
echo   ESC .......... release mouse, press again to exit
echo   Click window .. capture mouse again
echo   New random maze every run; spawn is always the center.
echo.
start "" "Backrooms.exe"
