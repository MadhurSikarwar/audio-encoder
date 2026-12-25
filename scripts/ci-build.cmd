@echo off
rem Configures and builds in the folder "build", for CI. Options for CMake come in CMAKE_OPTIONS, because a batch file takes an argument apart at each =.
rem Usage: scripts\ci-build.cmd target...
setlocal
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release %CMAKE_OPTIONS% || exit /b 1
cmake --build build --target %* || exit /b 1
