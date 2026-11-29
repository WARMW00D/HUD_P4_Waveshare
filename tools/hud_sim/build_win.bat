@echo off
setlocal
cd /d "%~dp0"
if "%~1"=="" (
    cmake -S . -B build
) else (
    cmake -S . -B build "-DHUD_DIR=%~f1"
)
if errorlevel 1 exit /b 1
cmake --build build --config Release --parallel
if errorlevel 1 exit /b 1
echo Ready: %~dp0build\bin\hud_sim.exe
