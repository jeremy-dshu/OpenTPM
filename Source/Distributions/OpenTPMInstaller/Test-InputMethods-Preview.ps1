param(
    [Parameter(Mandatory=$true)][string]$Preview,
    [Parameter(Mandatory=$true)][string]$EvidenceDirectory
)
$ErrorActionPreference='Stop'
$previewPath=(Resolve-Path -LiteralPath $Preview).ProviderPath
$evidence=[IO.Path]::GetFullPath($EvidenceDirectory)
New-Item -ItemType Directory -Path $evidence -Force | Out-Null
$fixture=Join-Path $evidence 'preview-test.cin'
@('%ename preview-test','%cname 測試','%chardef begin','a 測','%chardef end') |
    Set-Content -LiteralPath $fixture -Encoding UTF8
$before=(Get-FileHash -LiteralPath $fixture -Algorithm SHA256).Hash
$report=Join-Path $evidence 'selftest.json'
if(Test-Path -LiteralPath $report) {throw 'Use a fresh evidence directory'}
$log=Join-Path $evidence 'selftest.log'
$process=Start-Process -FilePath $previewPath -ArgumentList @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/SelfTestOutput="'+$report+'"'),('/TestCin="'+$fixture+'"'),('/LOG="'+$log+'"')) -WindowStyle Hidden -PassThru
if(-not $process.WaitForExit(30000)) {throw 'Preview self-test timed out; inspect the process before retrying'}
if($process.ExitCode -ne 1) {throw "Expected pre-install abort (1), received $($process.ExitCode)"}
if(-not (Test-Path -LiteralPath $report)) {throw "Preview did not produce its report; inspect $log"}
$result=Get-Content -LiteralPath $report -Raw -Encoding UTF8 | ConvertFrom-Json
if($result.failures -ne 0 -or $result.cases -lt 40 -or $result.mode -ne 'methods-preview-no-changes') {
    throw ('Preview self-test failed: '+($result | ConvertTo-Json -Compress))
}
if((Get-FileHash -LiteralPath $fixture -Algorithm SHA256).Hash -ne $before) {throw 'Selected CIN was modified'}
$source=Join-Path $PSScriptRoot 'OpenTPM-InputMethods-Preview.iss'
$script=Get-Content -LiteralPath $source -Raw -Encoding UTF8
if($script -match '(?im)^\[(Files|Run|UninstallRun|Registry|Icons|InstallDelete|UninstallDelete)\]' -or
   $script -match '(?i)\b(Exec|ShellExec|RegWrite\w*|DeleteFile|DelTree|FileCopy|CreateShellLink)\s*\(') {
    throw 'Preview contains an installation/removal action'
}
foreach($guard in @('CreateAppDir=no','Uninstallable=no','CreateUninstallRegKey=no','PrivilegesRequired=lowest','#ifdef RealInstall','#ifdef RealUninstall')) {
    if(-not $script.Contains($guard)) {throw "Missing preview guard: $guard"}
}
if($script.Contains('PreviewNotice')) {throw 'Removed footer must not return'}
[pscustomobject]@{
    Status='PASSED';Cases=$result.cases;Failures=0;OriginalCinUnchanged=$true
    ActualMethodChanges=$false;InstallActionsAbsent=$true;ExitBeforeInstallation=$true
    SourceSHA256=(Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
    ExeSHA256=(Get-FileHash -LiteralPath $previewPath -Algorithm SHA256).Hash
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $evidence 'verification.json') -Encoding UTF8
Get-Content -LiteralPath (Join-Path $evidence 'verification.json') -Raw -Encoding UTF8
