# Installs what Yosegi uses besides itself. The app runs this when you ask it to; you can also run it by hand.
# Safe to run again: it only adds what is missing. -Plan only says what it would do.
# Usage: powershell -ExecutionPolicy Bypass -File setup.ps1 [-Part all|ffmpeg|separation] [-Cpu] [-Plan]
param([ValidateSet('all', 'ffmpeg', 'separation')][string]$Part = 'all', [switch]$Cpu, [switch]$Plan)
$ErrorActionPreference = 'Continue'

function Test-Tool($name) { [bool](Get-Command $name -ErrorAction SilentlyContinue) }
function Invoke-Step([string]$what, [string]$exe, [string[]]$with) {
    "$what..."
    if ($Plan) { "  would run: $exe $($with -join ' ')"; return }
    & $exe @with 2>&1 | ForEach-Object { $l = "$_".Trim(); if ($l.Length -gt 3 -and $l -match '[A-Za-z]{3}') { $l } }
    if ($LASTEXITCODE -ne 0) { "Failed: $what"; exit 1 }
}
function Install-Package([string]$what, [string]$id) {
    if (-not (Test-Tool winget)) { "$what is missing, and so is winget, which would install it. Update 'App Installer' in the Microsoft Store, then try again."; exit 1 }
    Invoke-Step "Installing $what" 'winget' @('install', '--id', $id, '--exact', '--silent', '--scope', 'user', '--accept-package-agreements', '--accept-source-agreements', '--disable-interactivity')
}

if ($Part -ne 'separation') {
    $links = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Links\ffmpeg.exe'
    if ((Test-Tool ffmpeg) -or (Test-Path $links)) { 'FFmpeg is ready' } else { Install-Package 'FFmpeg' 'Gyan.FFmpeg'; 'FFmpeg is ready' }
}
if ($Part -eq 'ffmpeg') { exit 0 }

# Separation runs Demucs in a Python environment of its own, so it cannot disturb other programs.
$data = if ($env:YOSEGI_HOME) { $env:YOSEGI_HOME } else { Join-Path $env:USERPROFILE '.yosegi' }
$folder = Join-Path $data 'python'; $python = Join-Path $folder 'Scripts\python.exe'
$check = 'import torch, soxr, numpy, demucs.pretrained; print(torch.cuda.is_available())'
if (Test-Path $python) { $gpu = & $python -c $check 2>$null }
if ($gpu) { "Separation is ready, graphics card $(if ("$gpu" -eq 'True') { 'in use' } else { 'not used' })"; exit 0 }

function Find-Python {
    foreach ($v in '3.12', '3.11', '3.13', '3.10') { if (Test-Tool py) { $p = & py "-$v" -c 'import sys; print(sys.executable)' 2>$null; if ($LASTEXITCODE -eq 0 -and $p) { return "$p".Trim() } } }
    $p = Join-Path $env:LOCALAPPDATA 'Programs\Python\Python312\python.exe'; if (Test-Path $p) { return $p }
}
$base = Find-Python
if (-not $base) { Install-Package 'Python 3.12' 'Python.Python.3.12'; $base = Find-Python; if (-not $base) { if ($Plan) { $base = 'python' } else { 'Python was installed but cannot be found yet. Restart Yosegi and try again.'; exit 1 } } }
if (-not (Test-Path $python)) { Invoke-Step 'Preparing Python' $base @('-m', 'venv', $folder) }

$nvidia = -not $Cpu -and [bool](Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | Where-Object Name -match 'NVIDIA')
$index = if ($nvidia) { 'https://download.pytorch.org/whl/cu124' } else { 'https://download.pytorch.org/whl/cpu' }
"This downloads about $(if ($nvidia) { '3 GB' } else { '400 MB' })."
Invoke-Step 'Updating the installer' $python @('-m', 'pip', 'install', '--disable-pip-version-check', '--upgrade', 'pip')
Invoke-Step 'Downloading PyTorch' $python @('-m', 'pip', 'install', '--disable-pip-version-check', '--progress-bar', 'off', 'torch==2.6.0', 'torchaudio==2.6.0', '--index-url', $index)
Invoke-Step 'Downloading Demucs' $python @('-m', 'pip', 'install', '--disable-pip-version-check', '--progress-bar', 'off', 'demucs==4.0.1', 'soxr', 'numpy')
if ($Plan) { exit 0 }
$gpu = & $python -c $check 2>$null
if ($gpu) { 'Separation is ready. The first run downloads the model.' } else { 'Separation could not be set up'; exit 1 }
