# Builds YosegiSetup.exe, one file that installs Yosegi on any Windows 10 or 11 computer.
# Usage: powershell -ExecutionPolicy Bypass -File scripts\package.ps1
$ErrorActionPreference = 'Stop'
& "$PSScriptRoot\build.cmd" Yosegi YosegiSetup; if ($LASTEXITCODE -ne 0) { throw 'The build failed' }
$out = Join-Path $env:USERPROFILE 'build\yosegi'; $app = Join-Path $out 'Yosegi_artefacts\Release'; $stub = Join-Path $out 'YosegiSetup_artefacts\Release\YosegiSetup.exe'; $target = Join-Path $out 'YosegiSetup.exe'
$stage = Join-Path ([IO.Path]::GetTempPath()) ('yosegi-package-' + [guid]::NewGuid().ToString('N').Substring(0, 8)); $zip = "$stage.zip"
try {
    New-Item -ItemType Directory (Join-Path $stage 'helper') -Force | Out-Null
    Copy-Item (Join-Path $app 'Yosegi.exe') $stage; Copy-Item "$PSScriptRoot\..\helper\separate.py", "$PSScriptRoot\..\helper\setup.ps1", "$PSScriptRoot\..\helper\requirements*.txt" (Join-Path $stage 'helper'); Copy-Item "$PSScriptRoot\..\README.md" (Join-Path $stage 'Read me.md')
    Add-Type -AssemblyName System.IO.Compression.FileSystem; [IO.Compression.ZipFile]::CreateFromDirectory($stage, $zip, 'Optimal', $false)
    # The program finds its files at its own end: the archive, its length, and a mark.
    $data = [IO.File]::ReadAllBytes($zip); $f = [IO.File]::Create($target)
    try { $s = [IO.File]::ReadAllBytes($stub); $f.Write($s, 0, $s.Length); $f.Write($data, 0, $data.Length); $n = [BitConverter]::GetBytes([int64]$data.Length); $f.Write($n, 0, 8); $m = [Text.Encoding]::ASCII.GetBytes('YOSEGI01'); $f.Write($m, 0, 8) } finally { $f.Close() }
}
finally { foreach ($p in $stage, $zip) { if (Test-Path $p) { Remove-Item $p -Recurse -Force } } }
"$((Get-FileHash $target -Algorithm SHA256).Hash.ToLower())  YosegiSetup.exe" | Out-File "$target.sha256" -Encoding ascii # to be published next to the file
"$target, $([math]::Round((Get-Item $target).Length / 1MB, 1)) MB"
