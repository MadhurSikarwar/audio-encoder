# Signs programs with the certificate whose thumbprint is in YOSEGI_SIGN_THUMBPRINT. Without one nothing is signed, and that is said.
# Usage: powershell -ExecutionPolicy Bypass -File scripts\sign.ps1 file...
# The certificate has to be in the store of the current user, with its key on a token, in a service or in the store itself. This script never sees a password. docs/RELEASE.md says how to get one.
param([Parameter(Mandatory, Position = 0)][string[]]$File)
$ErrorActionPreference = 'Stop'; $global:LASTEXITCODE = 0
$id = $env:YOSEGI_SIGN_THUMBPRINT; if (-not $id) { Write-Warning "$(($File | Split-Path -Leaf) -join ' and ') not signed: YOSEGI_SIGN_THUMBPRINT is not set"; return }
if ($id -notmatch '^[0-9A-Fa-f]{40}$') { throw 'YOSEGI_SIGN_THUMBPRINT is not a thumbprint' }
$tool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue | Sort-Object { [version]$_.Directory.Parent.Name } | Select-Object -Last 1
if (-not $tool) { throw 'signtool is missing. It comes with the Windows SDK.' }
# The time is signed too, so that the signature stays good after the certificate has ended.
$clock = if ($env:YOSEGI_SIGN_CLOCK) { $env:YOSEGI_SIGN_CLOCK } else { 'http://timestamp.digicert.com' }
& $tool.FullName sign /sha1 $id /fd SHA256 $(if ($clock -ne 'none') { '/tr', $clock, '/td', 'SHA256' }) /d Yosegi $File; if ($LASTEXITCODE) { return }
if ($clock -ne 'none') { & $tool.FullName verify /pa /all $File }
