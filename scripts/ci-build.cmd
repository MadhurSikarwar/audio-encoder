@echo off
rem Configures and builds in the folder "build", for CI. Usage: scripts\ci-build.cmd "options for cmake" target...
setlocal enabledelayedexpansion
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set HOW=%~1
set T=
:next
shift
if not "%~1"=="" (set T=!T! %~1& goto next)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release %HOW% || exit /b 1
cmake --build build --target %T% || exit /b 1
