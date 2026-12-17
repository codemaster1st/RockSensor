param()
$ErrorActionPreference='Stop'
$name='RockSensor_V1_V7.65_history.zip'
$dest=Join-Path $PSScriptRoot $name
if(Test-Path -LiteralPath $dest){throw 'Output already exists.'}
$out=[IO.File]::Open($dest,[IO.FileMode]::CreateNew)
try {
  foreach($i in 1..16){
    $part=Join-Path $PSScriptRoot ('{0}.part{1:D2}' -f $name,$i)
    $src=[IO.File]::OpenRead($part)
    try{$src.CopyTo($out)} finally{$src.Dispose()}
  }
} finally {$out.Dispose()}
if((Get-FileHash -LiteralPath $dest).Hash -ne 'EC21B6683B81D05A0D3A078CDB4734F6B216AB6CD64B52B533D6A7A109CB967E'){throw 'ZIP SHA-256 mismatch'}
Write-Output $dest
