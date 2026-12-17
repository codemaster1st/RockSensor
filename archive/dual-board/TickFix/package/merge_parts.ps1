param()
$ErrorActionPreference='Stop'
$name='RockSensor_Dual_TickFix_complete.zip'
$dest=Join-Path $PSScriptRoot $name
if(Test-Path -LiteralPath $dest){throw 'Output already exists.'}
$out=[IO.File]::Open($dest,[IO.FileMode]::CreateNew)
try {
  foreach($i in 1..9){
    $part=Join-Path $PSScriptRoot ('{0}.part{1:D2}' -f $name,$i)
    $src=[IO.File]::OpenRead($part)
    try{$src.CopyTo($out)} finally{$src.Dispose()}
  }
} finally {$out.Dispose()}
if((Get-FileHash -LiteralPath $dest).Hash -ne '052082A3BDC33CCC2533553A55E360C3E92855E2DBA0AB450380DACCF1763253'){throw 'ZIP SHA-256 mismatch'}
Write-Output $dest
