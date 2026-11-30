@echo off
rem Always run from the folder this script is in, even when double-clicked.
cd /d "%~dp0"

echo ==================================
echo         MEZZANINE BUILDER
echo ==================================

if not exist build mkdir build

rem Step 1: compile the resources (app icon) into an object file.
windres -I include src/app.rc -O coff -o build/app.res.o
if errorlevel 1 goto failed

rem Step 2: compile the C code and link everything together.
rem -D_WIN32_WINNT=0x0601 unlocks Windows 7+ APIs (layered windows etc.)
rem in older MinGW headers. Harmless on modern MinGW-w64.
gcc -std=c11 -O2 -Wall -Wextra ^
    -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 ^
    -I include ^
    src/main.c ^
    src/window.c ^
    src/desktop.c ^
    src/tray.c ^
    src/config.c ^
    src/glass.c src/appearance.c ^
    src/render.c ^
    src/cpu.c ^
    src/memory.c ^
    src/gpu.c ^
    src/network.c ^
    src/disk.c ^
    build/app.res.o ^
    -o build/mezzanine.exe ^
    -mwindows ^
    -lgdi32 ^
    -luser32 ^
    -lshell32 ^
    -liphlpapi
if errorlevel 1 goto failed

echo.
echo BUILD SUCCESSFUL!
echo Executable: build\mezzanine.exe
echo.
pause
exit /b 0

:failed
echo.
echo BUILD FAILED!
pause
exit /b 1
