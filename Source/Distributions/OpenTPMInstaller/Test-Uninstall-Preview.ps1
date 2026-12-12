param(
    [Parameter(Mandatory=$true)][string]$Preview,
    [Parameter(Mandatory=$true)][string]$EvidenceDirectory
)
$ErrorActionPreference='Stop'
$previewPath=(Resolve-Path -LiteralPath $Preview).ProviderPath
$evidence=[IO.Path]::GetFullPath($EvidenceDirectory)
if(Test-Path -LiteralPath $evidence) {throw 'Use a fresh test evidence directory'}
New-Item -ItemType Directory -Path $evidence | Out-Null
$report=Join-Path $evidence 'selftest.json'
$log=Join-Path $evidence 'selftest.log'
$arguments=@('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/SelfTestOutput="'+$report+'"'),('/LOG="'+$log+'"'))
$process=Start-Process -FilePath $previewPath -ArgumentList $arguments -WindowStyle Hidden -PassThru
if(-not $process.WaitForExit(30000)) {throw 'Preview self-test did not exit within 30 seconds; inspect the process before retrying'}
# Abort is intentional: tests must exit before the no-op setup stage.
if($process.ExitCode -ne 1) {throw "Expected pre-install abort (1), received $($process.ExitCode)"}
if(-not (Test-Path -LiteralPath $report)) {throw 'Self-test report was not created'}
$result=Get-Content -LiteralPath $report -Raw -Encoding UTF8 | ConvertFrom-Json
if($result.cases -ne 62 -or $result.failures -ne 0 -or $result.mode -ne 'preview-no-uninstall') {
    throw ('Uninstall preview self-test failed: '+($result | ConvertTo-Json -Compress))
}
$source=Join-Path $PSScriptRoot 'OpenTPM-Uninstall-Preview.iss'
$script=Get-Content -LiteralPath $source -Raw -Encoding UTF8
if($script -match '(?im)^\[(Files|Run|UninstallRun|Registry|Icons|Dirs|InstallDelete|UninstallDelete)\]' -or
   $script -match '(?i)\b(Exec|ShellExec|DeleteFile|DelTree|RemoveDir|ForceDirectories|RegDeleteKeyIncludingSubkeys|RegWriteStringValue|LoadDLL|FileCopy|ExtractTemporaryFile)\s*\(' -or
   $script -match '(?i)OpenTPMUninstallCoordinator\.exe|regsvr32\.exe|kernel32\.dll|advapi32\.dll') {
    throw 'Preview must not contain installation, removal, or process-launch actions'
}
foreach($directive in @('CreateAppDir=no','Uninstallable=no','CreateUninstallRegKey=no','PrivilegesRequired=lowest')) {
    if(-not $script.Contains($directive)) {throw "Missing non-removal guard: $directive"}
}
if($script.Contains('PreviewNotice') -or $script.Contains('介面預覽，不執行解除安裝')) {
    throw 'The removed footer must not be recreated'
}
if($script -match '(?i)BrandPanel|BrandImage' -or $script -notmatch 'WizardSetBackImage\(') {
    throw 'Logo must be native background painting, not a foreground overlay'
}
[pscustomobject]@{Status='PASSED';Cases=$result.cases;Failures=0;Mode=$result.mode;RemovalActionsAbsent=$true;ExitBeforeInstallation=$true;SourceHash=(Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash;ExeHash=(Get-FileHash -LiteralPath $previewPath -Algorithm SHA256).Hash} |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $evidence 'verification.json') -Encoding UTF8
Get-Content -LiteralPath (Join-Path $evidence 'verification.json') -Raw -Encoding UTF8
