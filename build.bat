@echo off
rem Run from "x64 Native Tools Command Prompt for VS 2022" (or any shell with cmake + MSVC on PATH).
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 || exit /b 1
cmake --build build --config Release || exit /b 1
echo.
echo Output: build\Release\fivem_esp.exe  (offsets.ini is copied next to it)
