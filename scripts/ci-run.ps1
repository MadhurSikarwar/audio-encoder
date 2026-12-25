# Runs a program in CI, keeps all it says in a file, and if it fails repeats the lines that say why as notes on the run, where everybody can read them.
# Usage: ci-run.ps1 -Log name.log program arguments
param([string]$Log)
$rest = @($args | Select-Object -Skip 1); & $args[0] @rest 2>&1 | ForEach-Object { "$_" } | Tee-Object -FilePath $Log | Select-String -Pattern 'FAIL|threw|passed|error|warning|runtime|SUMMARY|blocks,|DONE|minutes|ms of' | Select-Object -First 60 | ForEach-Object { $_.Line }
$code = $LASTEXITCODE; if ($code -eq 0) { exit 0 }
$why = @(Select-String -Path $Log -Pattern 'FAIL|threw|error:|error C|error LNK|runtime error|ERROR: |SUMMARY|undefined symbol|unresolved' | Select-Object -First 9 | ForEach-Object { $_.Line.Trim() }); if (-not $why) { $why = @(Get-Content $Log -Tail 9) }
foreach ($l in $why) { "::error title=$Log::$($l.Substring(0, [Math]::Min(400, $l.Length)) -replace '%', '%25')" }
exit $code
