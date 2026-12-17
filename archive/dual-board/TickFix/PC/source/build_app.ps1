param([string]$Python = (Join-Path $PSScriptRoot 'venv\Scripts\python.exe'))
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
if (-not (Test-Path -LiteralPath $Python)) {
    throw 'Create a local venv and install requirements-build.txt first.'
}
$Python = (Resolve-Path -LiteralPath $Python).Path
$checks = Join-Path (Split-Path $PSScriptRoot -Parent) 'checks'
$release = Join-Path (Split-Path $PSScriptRoot -Parent) 'release'
# PyInstaller re-creates the output directory. Preserve earlier downloads,
# local calibration edits and binaries when re-building an existing release.
if (Test-Path -LiteralPath (Join-Path $release 'RockSensor_Dual')) {
    $release = Join-Path (Split-Path $PSScriptRoot -Parent) ('rebuild_' + (Get-Date -Format 'yyyyMMdd_HHmmss_fff'))
}
$work = Join-Path $checks 'pcbuild'
$env:PYINSTALLER_CONFIG_DIR = Join-Path $checks 'pyinst_cache'
$env:PYTHONIOENCODING = 'utf-8'
$env:QT_QPA_PLATFORM = 'offscreen'
& $Python -B -m unittest discover -s tests -v
if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
& $Python -B -m PyInstaller --noconfirm --workpath $work --distpath $release RockSensor.spec
if ($LASTEXITCODE -ne 0) { throw 'Packaging failed.' }
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'temperature_config.json') -Destination (Join-Path $release 'RockSensor_Dual\temperature_config.json') -Force
Write-Host "Built $release\RockSensor_Dual\RockSensor_Dual.exe"
