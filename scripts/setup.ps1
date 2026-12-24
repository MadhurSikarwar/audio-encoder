# Prepares this computer for building and running Yosegi. Safe to run again: it only adds what is missing.
# Usage: powershell -ExecutionPolicy Bypass -File scripts\setup.ps1 [-Cpu]
param([switch]$Cpu)
$ErrorActionPreference = 'Stop'

function Test-Tool($name) { [bool](Get-Command $name -ErrorAction SilentlyContinue) }

if (Test-Tool ffmpeg) { 'FFmpeg: found' }
else { Write-Warning 'FFmpeg is missing. Yosegi needs it to read and write audio files. Install it with: winget install Gyan.FFmpeg' }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vc = if (Test-Path $vswhere) { & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath }
if ($vc) { "C++ tools: $vc" }
else { Write-Warning 'The Visual Studio C++ tools are missing. They are only needed to build Yosegi, not to run it.' }

# Vocal, drum and bass separation runs Demucs in its own Python environment.
$folder = Join-Path $env:USERPROFILE '.yosegi\python'
$python = Join-Path $folder 'Scripts\python.exe'
$check = 'import torch, soxr, numpy, demucs.pretrained; print(torch.cuda.is_available())'
$ErrorActionPreference = 'Continue'
if (Test-Path $python) { $gpu = & $python -c $check 2>$null }
if ($gpu) { "Separation: ready, graphics card $(if ($gpu -eq 'True') { 'in use' } else { 'not used' })"; exit 0 }

if (-not (Test-Tool py) -and -not (Test-Tool python)) { Write-Warning 'Python 3.10 to 3.13 is needed for separation. Everything else works without it.'; exit 1 }
if (-not (Test-Path $python)) { if (Test-Tool py) { py -3 -m venv $folder } else { python -m venv $folder } }
'Installing Demucs and PyTorch. This downloads about 3 GB.'
& $python -m pip install --upgrade pip
$index = if ($Cpu) { 'https://download.pytorch.org/whl/cpu' } else { 'https://download.pytorch.org/whl/cu124' }
& $python -m pip install torch==2.6.0 torchaudio==2.6.0 --index-url $index
& $python -m pip install demucs==4.0.1 soxr numpy
$gpu = & $python -c $check
if ($gpu) { 'Separation: ready. The first run downloads the model.' } else { Write-Warning 'Separation could not be set up. The messages above say why.'; exit 1 }
