param([string]$Python = (Join-Path $PSScriptRoot 'venv\Scripts\python.exe'))
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
if (-not (Test-Path -LiteralPath $Python)) {
    throw 'Create a local venv and install requirements-build.txt first.'
}
$taskTempDir = Join-Path $PSScriptRoot 'build_temperature_20261029\temp'
New-Item -ItemType Directory -Path $taskTempDir -Force | Out-Null
$env:TEMP = $taskTempDir
$env:TMP = $taskTempDir
$env:PYTHONIOENCODING = 'utf-8'
& $Python -m unittest discover -s tests -v
if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
& $Python -m PyInstaller --noconfirm --clean --workpath build_temperature_20261029 --distpath dist_temperature_20261029 RockSensor.spec
if ($LASTEXITCODE -ne 0) { throw 'Packaging failed.' }
# A standalone copy of the EXE also has an editable probe configuration.
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'temperature_config.json') -Destination (Join-Path $PSScriptRoot 'dist_temperature_20261029\RockSensor\temperature_config.json') -Force
