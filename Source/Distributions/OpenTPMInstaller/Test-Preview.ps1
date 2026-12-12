param(
    [Parameter(Mandatory=$true)][string]$Preview,
    [Parameter(Mandatory=$true)][string]$EvidenceDirectory
)
$ErrorActionPreference='Stop'
$previewPath=(Resolve-Path -LiteralPath $Preview).ProviderPath
$evidence=[IO.Path]::GetFullPath($EvidenceDirectory)
if(Test-Path -LiteralPath $evidence) {throw 'Use a fresh test evidence directory'}
$outputPath=Split-Path -Parent $previewPath
$sourceRoot=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).ProviderPath
$notice=Join-Path $outputPath 'NOTICE.txt'
$installNotice=Join-Path $outputPath 'INSTALL-NOTICE.txt'
$sourceInstallNotice=Join-Path $PSScriptRoot 'ReleaseNotices\INSTALL-NOTICE.txt'
$distributedLicense=Join-Path $outputPath 'LICENSES\YahooKeyKey-BSD-3-Clause.txt'
$distributedCopying=Join-Path $outputPath 'LICENSES\YahooKeyKey-COPYING.txt'
$sourceLicense=Join-Path $sourceRoot 'LICENSES\YahooKeyKey-BSD-3-Clause.txt'
foreach($required in @($notice,$installNotice,$sourceInstallNotice,$distributedLicense,$distributedCopying,$sourceLicense)) {
    if(-not (Test-Path -LiteralPath $required)) {throw "Missing distribution notice: $required"}
}
if((Get-FileHash -LiteralPath $installNotice -Algorithm SHA256).Hash -ne
   (Get-FileHash -LiteralPath $sourceInstallNotice -Algorithm SHA256).Hash) {
    throw 'Distributed installation summary does not match the embedded source text'
}
if((Get-FileHash -LiteralPath $distributedLicense -Algorithm SHA256).Hash -ne
   (Get-FileHash -LiteralPath $sourceLicense -Algorithm SHA256).Hash) {
    throw 'Distributed YahooKeyKey BSD-3-Clause text does not match the verified source copy'
}
$noticeContent=Get-Content -LiteralPath $notice -Raw -Encoding UTF8
$sourceLicenseContent=Get-Content -LiteralPath $sourceLicense -Raw -Encoding UTF8
if(-not $noticeContent.Contains('YahooKeyKey-BSD-3-Clause.txt')) {
    throw 'NOTICE does not point users to the complete YahooKeyKey BSD-3-Clause text'
}
$noticeLicenseText=[regex]::Replace($noticeContent.Trim(), '\s+', ' ')
$sourceLicenseText=[regex]::Replace($sourceLicenseContent.Trim(), '\s+', ' ')
if(-not $noticeLicenseText.Contains($sourceLicenseText)) {
    throw 'NOTICE does not reproduce the complete YahooKeyKey BSD-3-Clause text'
}
New-Item -ItemType Directory -Path $evidence | Out-Null
$fixture=Join-Path $evidence 'installer-test.cin'
@('%ename installer-test','%cname 安裝測試','%selkey 1234567890','%keyname begin','a Ａ','%keyname end','%chardef begin','a 測','%chardef end') |
    Set-Content -LiteralPath $fixture -Encoding UTF8
$before=(Get-FileHash -LiteralPath $fixture -Algorithm SHA256).Hash
$report=Join-Path $evidence 'selftest.json'
$log=Join-Path $evidence 'selftest.log'
$arguments=@('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/SelfTestOutput="'+$report+'"'),('/TestCin="'+$fixture+'"'),('/LOG="'+$log+'"'))
$process=Start-Process -FilePath $previewPath -ArgumentList $arguments -WindowStyle Hidden -PassThru
if(-not $process.WaitForExit(30000)) {throw 'Preview self-test did not exit within 30 seconds; inspect the process before retrying'}
# The preview intentionally calls Abort before Inno Setup enters installation.
if($process.ExitCode -ne 1) {throw "Expected pre-install abort (1), received $($process.ExitCode)"}
if(-not (Test-Path -LiteralPath $report)) {throw 'Self-test report was not created'}
$result=Get-Content -LiteralPath $report -Raw -Encoding UTF8 | ConvertFrom-Json
if($result.cases -ne 90 -or $result.failures -ne 0 -or $result.mode -ne 'preview-no-install') {
    throw ('Preview self-test failed: '+($result | ConvertTo-Json -Compress))
}
if((Get-FileHash -LiteralPath $fixture -Algorithm SHA256).Hash -ne $before) {throw 'Selected source CIN was modified'}
$script=Get-Content -LiteralPath (Join-Path $PSScriptRoot 'OpenTPM-Preview.iss') -Raw -Encoding UTF8
if($script -match '(?im)^\[(Files|Run|UninstallRun|Registry|Icons|InstallDelete|UninstallDelete)\]') {
    throw 'Preview must not contain installation actions'
}
if($script -notmatch '(?m)^InfoBeforeFile=ReleaseNotices\\INSTALL-NOTICE\.txt$') {
    throw 'Preview must embed the open-source notice page'
}
if($script -match 'AgreementDraftText|AgreementPage|AgreementText') {
    throw 'Preview must not present an incomplete custom license agreement'
}
if($script -match 'PreviewNotice') {
    throw 'Removed preview footer control must not be recreated'
}
foreach($directive in @('CreateAppDir=no','Uninstallable=no','CreateUninstallRegKey=no','PrivilegesRequired=lowest')) {
    if(-not $script.Contains($directive)) {throw "Missing non-install guard: $directive"}
}
if($script -match '(?i)BrandPanel|BrandImage' -or $script -notmatch 'WizardSetBackImage\(') {
    throw 'Logo must be native background painting, not a foreground overlay'
}
if($script -notmatch '(?m)^Name: "core";[^\r\n]*Flags: fixed' -or
   $script -match '(?m)^Name: "easy";[^\r\n]*Flags: fixed') {throw 'Required/optional component flags changed'}
[pscustomobject]@{Status='PASSED';Cases=$result.cases;Failures=0;OriginalCinUnchanged=$true;InstallActionsAbsent=$true;ExitBeforeInstallation=$true;NoticesPresent=$true;InstallNoticeSHA256=(Get-FileHash -LiteralPath $installNotice -Algorithm SHA256).Hash;YahooLicenseSHA256=(Get-FileHash -LiteralPath $distributedLicense -Algorithm SHA256).Hash;SourceHash=(Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'OpenTPM-Preview.iss') -Algorithm SHA256).Hash;ExeHash=(Get-FileHash -LiteralPath $previewPath -Algorithm SHA256).Hash} |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $evidence 'verification.json') -Encoding UTF8
Get-Content -LiteralPath (Join-Path $evidence 'verification.json') -Raw -Encoding UTF8
