param(
    [string]$CompilerRoot = 'D:/ti/ccs2020/ccs/tools/compiler/ti-cgt-c2000_22.6.2.LTS',
    [string]$DeviceRoot = '',
    [ValidateSet('V2', 'V3')][Parameter(Mandatory)][string]$Board
)

$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Split-Path $PSScriptRoot -Parent))
$localDeviceRoot = Join-Path $projectRoot 'device_support'
if ($DeviceRoot -eq '') { $DeviceRoot = $localDeviceRoot }
$DeviceRoot = [IO.Path]::GetFullPath($DeviceRoot).TrimEnd([char[]]'\/')
$expectedDeviceRoot = [IO.Path]::GetFullPath($localDeviceRoot).TrimEnd([char[]]'\/')
if (![string]::Equals($DeviceRoot, $expectedDeviceRoot, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'This baseline must use its pinned project-local device_support snapshot.'
}
[xml]$projectIdentity = Get-Content -LiteralPath "$projectRoot/.project" -Raw
if ($projectIdentity.projectDescription.name -ne 'RockSensor_Dual_20261214') {
    throw 'Expected the dual-board project.'
}
if (!(Test-Path -LiteralPath "$DeviceRoot/source_manifest_20261023.json")) {
    throw 'Missing dependency snapshot provenance manifest.'
}
[xml]$buildProject = Get-Content -LiteralPath "$projectRoot/.cproject" -Raw
foreach ($macro in $buildProject.SelectNodes('//stringMacro[@name="INSTALLROOT_2833X"]')) {
    if ($macro.GetAttribute('value') -ne '${PROJECT_ROOT}/device_support') {
        throw 'CCS device-support macro must reference the project-local snapshot.'
    }
}
foreach ($configuration in $buildProject.SelectNodes('//configuration[sourceEntries]')) {
    foreach ($sourceEntry in $configuration.SelectNodes('sourceEntries/entry[@kind="sourcePath"]')) {
        $sourceName = $sourceEntry.GetAttribute('name').Replace('\', '/').Trim('/')
        $exclusions = $sourceEntry.GetAttribute('excluding') -split '\|'
        if (($sourceName -eq '' -and $exclusions -notcontains 'build') -or
            $sourceName -eq 'build' -or $sourceName.StartsWith('build/') -or
            ($sourceName -eq '' -and $exclusions -notcontains 'device_support') -or
            $sourceName -eq 'device_support' -or $sourceName.StartsWith('device_support/')) {
            throw "CCS configuration '$($configuration.GetAttribute('name'))' must exclude build and device_support before generating objects."
        }
    }
}
$outputDir = Join-Path $projectRoot "build/$Board"
$compiler = Join-Path $CompilerRoot 'bin/cl2000.exe'
if (!(Test-Path -LiteralPath $compiler)) { throw "Compiler not found: $compiler" }
if (!(Test-Path -LiteralPath "$DeviceRoot/headers/include/nand_hw_if.h")) {
    throw 'DeviceRoot must contain the project-specific NAND headers.'
}
New-Item -ItemType Directory -Force -Path $outputDir | Out-Null

$compileArgs = @('-v28', '-ml', '-mt', '--float_support=fpu32', '-Ooff',
    "--define=ROCK_$Board", '--define=_DEBUG', '--define=LARGE_MODEL', '-g', '--diag_suppress=10063',
    '--diag_warning=225', '--abi=coffabi', '--quiet',
    "--include_path=$CompilerRoot/include", "--include_path=$DeviceRoot/headers/include",
    "--include_path=$DeviceRoot/common/include", "--include_path=$projectRoot",
    "--obj_directory=$outputDir")
$sources = @(Get-ChildItem -LiteralPath $projectRoot -File | Where-Object { $_.Extension -ieq '.c' } | ForEach-Object FullName)
$sources += @(Get-ChildItem -LiteralPath "$projectRoot/src" -Recurse -File -Filter '*.c' | ForEach-Object FullName)
[xml]$project = Get-Content -LiteralPath "$projectRoot/.project" -Raw
foreach ($link in $project.projectDescription.linkedResources.link) {
    $relative = $link.locationURI -replace '^INSTALLROOT_2833X/', ''
    if ($relative -eq $link.locationURI) { throw "Unsupported linked source: $($link.locationURI)" }
    $sources += Join-Path $DeviceRoot $relative
}

$objects = @()
foreach ($source in $sources) {
    Write-Host "Compiling $([IO.Path]::GetFileName($source))"
    $argsForSource = $compileArgs
    if([IO.Path]::GetFileName($source) -in @('ads1278_capture.c','dual_link.c','dual_packet.c','board_time.c','dual_download.c')) {
        $argsForSource = $compileArgs -replace '^-Ooff$', '-O2'
    }
    & $compiler @argsForSource --compile_only $source
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $source" }
    $object = Join-Path $outputDir ([IO.Path]::GetFileNameWithoutExtension($source) + '.obj')
    if ($objects -contains $object) { throw "Duplicate object name: $object" }
    $objects += $object
}

$linkerFile = 'F28335.cmd'
$linkArgs = @('-v28', '-ml', '-mt', '--float_support=fpu32', '--abi=coffabi', '-z',
    '--diag_suppress=10063',
    "--map_file=$outputDir/RockSensor_${Board}_Dual_TickFix_Flash.map", '--heap_size=0x400', '--stack_size=0x400',
    '--warn_sections', "--search_path=$CompilerRoot/lib", "--search_path=$projectRoot", '--priority', '--reread_libs',
    '--entry_point=code_start', '--rom_model', "--output_file=$outputDir/RockSensor_${Board}_Dual_TickFix_Flash.out")
$linkArgs += $objects
$linkArgs += @("$projectRoot/$linkerFile", "$projectRoot/DSP2833x_Headers_nonBIOS.cmd",
    "$projectRoot/IQmath_fpu32.lib", "$projectRoot/rts2800_fpu32_fast_supplement.lib",
    '-lrts2800_fpu32.lib')
& $compiler @linkArgs
if ($LASTEXITCODE -ne 0) { throw "Link failed for $Board" }
Write-Host "Built $outputDir/RockSensor_${Board}_Dual_TickFix_Flash.out"
