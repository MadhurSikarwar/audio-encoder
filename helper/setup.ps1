# Installs what Yosegi uses besides itself. The app runs this when you ask it to; you can also run it by hand.
# Safe to run again: it only adds what is missing. -Plan only says what it would do.
# Usage: powershell -ExecutionPolicy Bypass -File setup.ps1 [-Part all|ffmpeg|separation] [-Cpu] [-Plan] [-Update]
#   -Cpu does without the graphics card, and -Update puts the versions that Yosegi is tested with in the place of older ones that work.
param([ValidateSet('all', 'ffmpeg', 'separation')][string]$Part = 'all', [switch]$Cpu, [switch]$Plan, [switch]$Update)
$ErrorActionPreference = 'Continue'

function Test-Tool($name) { [bool](Get-Command $name -ErrorAction SilentlyContinue) }
function Invoke-Step([string]$what, [string]$exe, [string[]]$with) {
    "$what..."
    if ($Plan) { "  would run: $exe $($with -join ' ')"; return }
    & $exe @with 2>&1 | ForEach-Object { $l = "$_".Trim(); if ($l.Length -gt 3 -and $l -match '[A-Za-z]{3}') { $l } }
    if ($LASTEXITCODE -ne 0) { "Failed: $what"; exit 1 }
}
function Install-Package([string]$what, [string]$id) {
    if (-not (Test-Tool winget)) { if ($Plan) { "$what is missing. winget would install it, but that is missing too."; return }; "$what is missing, and so is winget, which would install it. Update 'App Installer' in the Microsoft Store, then try again."; exit 1 }
    Invoke-Step "Installing $what" 'winget' @('install', '--id', $id, '--exact', '--silent', '--scope', 'user', '--accept-package-agreements', '--accept-source-agreements', '--disable-interactivity')
}

$data = if ($env:YOSEGI_HOME) { $env:YOSEGI_HOME } else { Join-Path $env:USERPROFILE '.yosegi' }

# FFmpeg is taken as it is if there is one that can do all that Yosegi asks of it. Otherwise the version that Yosegi is tested with is downloaded, and used only if it is that file to the last bit.
$version = '9.1'; $sha = 'f9a83be8f97b8989a223a15e4af234accd0842bacf7c126af5a3aae759785e48'
function Test-FFmpeg([string]$exe) { if (-not (Test-Path $exe) -or -not (Test-Path (Join-Path (Split-Path $exe) 'ffprobe.exe'))) { return $false }; $said = (& $exe -hide_banner -version 2>$null) -join ' '; [bool]($LASTEXITCODE -eq 0 -and -not ('soxr', 'mp3lame', 'opus' | Where-Object { $said -notmatch "--enable-lib$_" })) }
function Install-FFmpeg {
    $to = Join-Path $data 'ffmpeg'; $new = "$to.new"; $zip = Join-Path $data "ffmpeg-$version.zip"; $url = "https://github.com/GyanD/codexffmpeg/releases/download/$version/ffmpeg-$version-full_build.zip"
    "Downloading FFmpeg $version, 250 MB..."; if ($Plan) { "  would download: $url"; return }
    $drive = Get-PSDrive -Name (Split-Path $data -Qualifier).TrimEnd(':') -ErrorAction SilentlyContinue; if ($drive -and $drive.Free -lt 1GB) { "There is not enough room on drive $($drive.Name). FFmpeg needs about 1 GB while it is installed."; exit 1 }
    New-Item -ItemType Directory -Force $data | Out-Null; $right = { (Test-Path $zip) -and (Get-FileHash $zip -Algorithm SHA256).Hash -eq $sha }
    if (-not (& $right)) {
        # curl is part of Windows. It goes on where an earlier try was broken off.
        for ($i = 0; $i -lt 2 -and -not (& $right); $i++) { if ($i) { Remove-Item $zip -ErrorAction SilentlyContinue }; & "$env:SystemRoot\System32\curl.exe" -sSfL --proto '=https' --retry 5 --retry-delay 2 -C - -o $zip $url 2>&1 | ForEach-Object { "$_" } }
        if (-not (& $right)) { Remove-Item $zip -ErrorAction SilentlyContinue; 'FFmpeg could not be downloaded, or it was not the file that was expected. Check the connection, then try again.'; exit 1 }
    }
    'Unpacking FFmpeg...'; if (Test-Path $new) { Remove-Item $new -Recurse -Force }; New-Item -ItemType Directory $new | Out-Null; Add-Type -AssemblyName System.IO.Compression.FileSystem; $a = [IO.Compression.ZipFile]::OpenRead($zip)
    try { foreach ($n in 'bin/ffmpeg.exe', 'bin/ffprobe.exe', 'LICENSE') { $e = $a.GetEntry("ffmpeg-$version-full_build/$n"); if ($e) { [IO.Compression.ZipFileExtensions]::ExtractToFile($e, (Join-Path $new (Split-Path $n -Leaf))) } } } finally { $a.Dispose() }
    if (-not (Test-FFmpeg (Join-Path $new 'ffmpeg.exe'))) { 'FFmpeg does not run on this computer'; exit 1 }
    if (Test-Path $to) { Remove-Item $to -Recurse -Force -ErrorAction SilentlyContinue }; try { Rename-Item $new $to -ErrorAction Stop } catch { "FFmpeg could not be put in its place: $($_.Exception.Message)"; exit 1 }; Remove-Item $zip -ErrorAction SilentlyContinue; 'FFmpeg is ready'
}
if ($Part -ne 'separation') {
    $found = @((Join-Path $data 'ffmpeg\ffmpeg.exe')) + @(Get-Command ffmpeg.exe -CommandType Application -All -ErrorAction SilentlyContinue | ForEach-Object Source) + @(Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Links\ffmpeg.exe')
    if (-not $Update -and ($found | Where-Object { Test-FFmpeg $_ } | Select-Object -First 1)) { 'FFmpeg is ready' } else { Install-FFmpeg }
}
if ($Part -eq 'ffmpeg') { exit 0 }

# Separation runs Demucs in a Python environment of its own, so it cannot disturb other programs. The app looks for it in the same order.
$check = 'import torch, soxr, numpy, demucs.htdemucs; print(torch.cuda.is_available())'
function Test-Python([string]$exe) { if (Test-Path $exe) { & $exe -I -c $check 2>$null } }
if ($env:YOSEGI_PYTHON) {
    $gpu = Test-Python $env:YOSEGI_PYTHON
    if ($gpu) { 'Separation is ready, in the Python that YOSEGI_PYTHON names'; exit 0 }
    "YOSEGI_PYTHON names $($env:YOSEGI_PYTHON), which cannot run Demucs. Yosegi does not change a Python of your own. Remove the variable, then try again."; exit 1
}
$folder = Join-Path $data 'python'; $gpu = Test-Python (Join-Path $folder 'Scripts\python.exe')
if ($gpu -and -not $Update) { "Separation is ready, graphics card $(if ("$gpu" -eq 'True') { 'in use' } else { 'not used' })"; exit 0 }

$mutex = New-Object Threading.Mutex($false, 'yosegi-setup'); try { $free = $mutex.WaitOne(0) } catch [Threading.AbandonedMutexException] { $free = $true }
if (-not $free) { 'Separation is already being set up'; exit 1 }

function Find-Python {
    foreach ($v in '3.12', '3.13', '3.11') { if (Test-Tool py) { $p = & py "-$v" -I -c 'import sys; print(sys.executable)' 2>$null; if ($LASTEXITCODE -eq 0 -and $p) { return "$p".Trim() } } }
    $p = Join-Path $env:LOCALAPPDATA 'Programs\Python\Python312\python.exe'; if (Test-Path $p) { return $p }
}
$base = Find-Python
if (-not $base) { Install-Package 'Python 3.12' 'Python.Python.3.12'; $base = Find-Python; if (-not $base) { if ($Plan) { $base = 'python' } else { 'Python was installed but cannot be found yet. Restart Yosegi and try again.'; exit 1 } } }

$nvidia = -not $Cpu -and [bool](Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | Where-Object Name -match 'NVIDIA')
$kind = if ($nvidia) { 'cu126' } else { 'cpu' }; $index = "https://download.pytorch.org/whl/$kind"; $room = if ($nvidia) { 9 } else { 3 }
$drive = Get-PSDrive -Name (Split-Path $data -Qualifier).TrimEnd(':') -ErrorAction SilentlyContinue
if ($drive -and $drive.Free -lt $room * 1GB) { "There is not enough room on drive $($drive.Name). Separation needs about $room GB."; exit 1 }

# Everything is put together beside its place and moved there once it works. An attempt that was interrupted goes on from where it was, and never stands in for one that is ready.
$new = "$folder.new"; $python = Join-Path $new 'Scripts\python.exe'
if (-not $Plan -and (Test-Path $new)) { $ok = $null; if (Test-Path $python) { $ok = & $python -I -c 'import pip; print(1)' 2>$null }; if (-not $ok) { Remove-Item $new -Recurse -Force } }
if (-not (Test-Path $python)) { Invoke-Step 'Preparing Python' $base @('-I', '-m', 'venv', $new) }
"This downloads about $(if ($nvidia) { '3 GB' } else { '400 MB' })."
# The lists name every package with its version and the SHA-256 of its files. pip refuses a file that is any other, looks for nothing that is not in them, and takes only packages that are ready to use, so that none runs a program of its own now.
$pip = '-m', 'pip', 'install', '--disable-pip-version-check', '--progress-bar', 'off', '--no-input', '--require-hashes', '--no-deps', '--only-binary', ':all:'
Invoke-Step 'Downloading PyTorch' $python ($pip + @('--index-url', $index, '-r', (Join-Path $PSScriptRoot "requirements-$kind.txt")))
Invoke-Step 'Downloading Demucs' $python ($pip + @('-r', (Join-Path $PSScriptRoot 'requirements.txt')))
if ($Plan) { exit 0 }
$gpu = Test-Python $python
if (-not $gpu) { 'Separation could not be set up'; exit 1 }
$old = "$folder.old"; if (Test-Path $old) { Remove-Item $old -Recurse -Force -ErrorAction SilentlyContinue }
try { if (Test-Path $folder) { Rename-Item $folder $old -ErrorAction Stop }; Rename-Item $new $folder -ErrorAction Stop }
catch { if (-not (Test-Path $folder) -and (Test-Path $old)) { Rename-Item $old $folder }; "Separation could not be put in its place: $($_.Exception.Message)"; exit 1 }
if (Test-Path $old) { Remove-Item $old -Recurse -Force -ErrorAction SilentlyContinue }
'Separation is ready. The first run downloads the model.'
