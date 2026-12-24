# Copies the built app to your user folder and adds shortcuts. Run it yourself, not from inside another app.
# Usage: powershell -ExecutionPolicy Bypass -File scripts\install.ps1 [-Remove] [-To folder] [-NoShortcuts]
param([string]$To = (Join-Path $env:USERPROFILE 'Apps\Yosegi'), [switch]$Remove, [switch]$NoShortcuts)
$ErrorActionPreference = 'Stop'
$links = @((Join-Path ([Environment]::GetFolderPath('Desktop')) 'Yosegi.lnk'), (Join-Path ([Environment]::GetFolderPath('Programs')) 'Yosegi.lnk'))

if ($Remove) {
    foreach ($l in $links) { if (Test-Path $l) { Remove-Item $l } }
    if (Test-Path (Join-Path $To 'Yosegi.exe')) { Remove-Item -Recurse $To }
    'Yosegi was removed. Your projects, and settings in .yosegi, are still there.'; exit 0
}

$built = Join-Path $env:USERPROFILE 'build\yosegi\Yosegi_artefacts\Release'
if (-not (Test-Path (Join-Path $built 'Yosegi.exe'))) { throw 'Build Yosegi first: scripts\build.cmd Yosegi' }
if (Get-Process Yosegi -ErrorAction SilentlyContinue) { throw 'Close Yosegi first.' }
New-Item -ItemType Directory -Force $To | Out-Null
Copy-Item (Join-Path $built 'Yosegi.exe') $To -Force
New-Item -ItemType Directory -Force (Join-Path $To 'helper') | Out-Null
Copy-Item (Join-Path $built 'helper\separate.py'), (Join-Path $built 'helper\setup.ps1') (Join-Path $To 'helper') -Force
if (-not $NoShortcuts) {
    $shell = New-Object -ComObject WScript.Shell
    foreach ($l in $links) { $s = $shell.CreateShortcut($l); $s.TargetPath = Join-Path $To 'Yosegi.exe'; $s.WorkingDirectory = $To; $s.Description = 'Yosegi audio mixer'; $s.Save() }
}
"Yosegi is in $To"
