[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$PackageRoot,
    [Parameter(Mandatory=$true)][string]$EvidenceDirectory,
    [Parameter(Mandatory=$true)][string]$InnoCompiler
)
$ErrorActionPreference='Stop'
$evidence=[IO.Path]::GetFullPath($EvidenceDirectory)
if(Test-Path -LiteralPath $evidence) {throw 'Use a fresh manager test directory.'}
New-Item -ItemType Directory -Path $evidence | Out-Null
$cin=Join-Path $evidence 'fixture.cin'
[IO.File]::WriteAllText($cin,"%ename fixture`n%cname fixture`n%selkey 1234567890`n%keyname begin`na A`n%keyname end`n%chardef begin`na A`n%chardef end`n",[Text.UTF8Encoding]::new($false))
$sourceHash=(Get-FileHash -LiteralPath $cin -Algorithm SHA256).Hash
$helperHash=(Get-FileHash -LiteralPath (Join-Path $PackageRoot 'OpenTPMUserSetup.exe') -Algorithm SHA256).Hash
& $InnoCompiler '/DMethodFixture' "/DPackageRoot=$PackageRoot" "/DHelperSHA256=$helperHash" "/DMethodsOutput=$evidence" (Join-Path $PSScriptRoot 'OpenTPM-InputMethods.iss')
if($LASTEXITCODE -ne 0) {throw 'Manager fixture compile failed.'}
$exe=Join-Path $evidence 'OpenTPM-InputMethods-Fixture.exe'
function Run-Fixture([string[]]$Options) {
    $argsList=@('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/TestCin="'+$cin+'"'))+$Options
    $process=Start-Process -FilePath $exe -ArgumentList $argsList -WindowStyle Hidden -PassThru -Wait
    return $process.ExitCode
}
$script:checks=0
function Check([bool]$Condition,[string]$Name) {
    $script:checks++
    if(-not $Condition) {throw "Manager fixture failed: $Name"}
}
$matrix=Join-Path $evidence 'matrix.json'
$null=Run-Fixture @(('/FixtureMatrix="'+$matrix+'"'),('/LOG="'+(Join-Path $evidence 'matrix.log')+'"'))
$matrixResult=Get-Content -LiteralPath $matrix -Raw | ConvertFrom-Json
Check ($matrixResult.transitions -eq 64 -and $matrixResult.failures -eq 0) 'all 64 transitions'
$results=@()
foreach($fault in @('prepare','apply','verify','commit','rollback')) {
    $report=Join-Path $evidence ($fault+'.json')
    $exit=Run-Fixture @('/TestInstalledMask=1','/TestDesiredMask=7',('/FailAt='+$fault),('/FixtureReport="'+$report+'"'),('/LOG="'+(Join-Path $evidence ($fault+'.log'))+'"'))
    $r=Get-Content -LiteralPath $report -Raw | ConvertFrom-Json
    Check ($r.prepareCalls -ge 1) "$fault reached transaction"
    if($fault -eq 'commit') {
        Check ($r.final -eq 7 -and $r.appliedVerified -and $r.cleanupPending) 'commit failure preserves verified change and recovery record'
        Check ($r.rollbackCalls -eq 0) 'no rollback after commit cleanup starts'
        Check ($exit -ne 0) 'commit cleanup failure reported'
    } elseif($fault -eq 'rollback') {
        Check ($r.recoveryPending -and $r.rollbackCalls -ge 1) 'rollback failure retained and reported'
        Check ($exit -ne 0) 'rollback failure exit'
    } else {
        Check ($r.final -eq 1 -and $r.rollbackCalls -ge 1 -and -not $r.recoveryPending) "$fault restores original state"
        Check ($exit -ne 0) "$fault failure exit"
    }
    $results += $r
}
Check ((Get-FileHash -LiteralPath $cin -Algorithm SHA256).Hash -eq $sourceHash) 'external CIN untouched'
[ordered]@{Checks=$script:checks;Matrix=$matrixResult;FailureScenarios=$results;Failures=0;
    NativeProfileCallsExecuted=$false;ProductionInstallationExecuted=$false} |
    ConvertTo-Json -Depth 7 | Set-Content -LiteralPath (Join-Path $evidence 'results.json') -Encoding utf8
Write-Output "Manager UI fixture: checks=$script:checks matrixTransitions=64 failures=0"
