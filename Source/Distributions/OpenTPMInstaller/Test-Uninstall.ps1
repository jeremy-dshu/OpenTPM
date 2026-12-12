param(
    [Parameter(Mandatory=$true)][string]$Uninstaller,
    [Parameter(Mandatory=$true)][string]$EvidenceDirectory
)
$ErrorActionPreference='Stop'
$exe=(Resolve-Path -LiteralPath $Uninstaller).ProviderPath
$evidence=[IO.Path]::GetFullPath($EvidenceDirectory)
if(Test-Path -LiteralPath $evidence){throw 'Use a fresh evidence directory'}
New-Item -ItemType Directory -Path $evidence | Out-Null
$report=Join-Path $evidence 'selftest.json'
$log=Join-Path $evidence 'selftest.log'
$p=Start-Process -FilePath $exe -ArgumentList @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/SelfTestOutput="'+$report+'"'),('/LOG="'+$log+'"')) -WindowStyle Hidden -Wait -PassThru
if($p.ExitCode -ne 1){throw "Self-test did not abort before setup: $($p.ExitCode)"}
$result=Get-Content -LiteralPath $report -Raw -Encoding UTF8 | ConvertFrom-Json
if($result.cases -ne 72 -or $result.failures -ne 0 -or $result.mode -ne 'production-selftest-no-uninstall'){throw 'Uninstaller self-test failed'}
$silentLog=Join-Path $evidence 'silent.log'
$p=Start-Process -FilePath $exe -ArgumentList @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+$silentLog+'"')) -WindowStyle Hidden -Wait -PassThru
if($p.ExitCode -ne 1){throw 'Ordinary silent mode must not remove anything'}
$result
