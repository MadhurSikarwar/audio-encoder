@echo off
rem Configures and builds Sangam with the Visual Studio C++ tools. Usage: scripts\build.cmd [target]
setlocal
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
if "%VS%"=="" echo Visual Studio C++ tools were not found.& exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
set PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%
cd /d "%~dp0.."
if "%JUCE_DIR%"=="" if exist "%USERPROFILE%\tools\JUCE-9.0.7" set JUCE_DIR=%USERPROFILE%\tools\JUCE-9.0.7
if not exist "%USERPROFILE%\build\sangam\build.ninja" cmake --preset release || exit /b 1
if "%~1"=="" (cmake --build --preset release) else (cmake --build --preset release --target %*)
