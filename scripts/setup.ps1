# Prepares this computer for building and running Yosegi. Safe to run again: it only adds what is missing.
# Usage: powershell -ExecutionPolicy Bypass -File scripts\setup.ps1 [-Cpu] [-Plan]
param([switch]$Cpu, [switch]$Plan)

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vc = if (Test-Path $vswhere) { & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath }
if ($vc) { "C++ tools: $vc" }
else { Write-Warning 'The Visual Studio C++ tools are missing. They are only needed to build Yosegi, not to run it.' }

& (Join-Path $PSScriptRoot '..\helper\setup.ps1') -Cpu:$Cpu -Plan:$Plan
exit $LASTEXITCODE
