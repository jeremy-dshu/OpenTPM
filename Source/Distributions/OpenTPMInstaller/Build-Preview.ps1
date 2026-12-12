param(
    [Parameter(Mandatory=$true)][string]$Compiler,
    [string]$OutputDirectory = (Join-Path $PSScriptRoot 'build')
)
$ErrorActionPreference='Stop'
$compilerPath=(Resolve-Path -LiteralPath $Compiler).ProviderPath
if((Get-Item -LiteralPath $compilerPath).Name -ne 'ISCC.exe') {throw 'Expected Inno Setup ISCC.exe'}
$outputPath=[IO.Path]::GetFullPath($OutputDirectory)
$sourceRoot=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).ProviderPath
$noticeSource=Join-Path $PSScriptRoot 'ReleaseNotices\OPEN-SOURCE-NOTICES.txt'
$installNoticeSource=Join-Path $PSScriptRoot 'ReleaseNotices\INSTALL-NOTICE.txt'
$yahooLicenseSource=Join-Path $sourceRoot 'LICENSES\YahooKeyKey-BSD-3-Clause.txt'
$yahooCopyingSource=Join-Path $sourceRoot 'COPYING'
foreach($required in @($noticeSource,$installNoticeSource,$yahooLicenseSource,$yahooCopyingSource)) {
    if(-not (Test-Path -LiteralPath $required)) {throw "Missing distribution notice input: $required"}
}
if(Test-Path -LiteralPath (Join-Path $outputPath 'OpenTPM-Setup-Preview.exe')) {
    throw 'Preview output already exists; use a fresh directory'
}
New-Item -ItemType Directory -Path $outputPath -Force | Out-Null
& $compilerPath '/Qp' ('/DPreviewOutput='+$outputPath) (Join-Path $PSScriptRoot 'OpenTPM-Preview.iss')
if($LASTEXITCODE -ne 0) {throw "Inno Setup compilation failed: $LASTEXITCODE"}
$exe=Join-Path $outputPath 'OpenTPM-Setup-Preview.exe'
if(-not (Test-Path -LiteralPath $exe)) {throw 'Compiler did not produce the preview'}
$licenseOutput=Join-Path $outputPath 'LICENSES'
New-Item -ItemType Directory -Path $licenseOutput -Force | Out-Null
Copy-Item -LiteralPath $noticeSource -Destination (Join-Path $outputPath 'NOTICE.txt') -Force
Copy-Item -LiteralPath $installNoticeSource -Destination (Join-Path $outputPath 'INSTALL-NOTICE.txt') -Force
Copy-Item -LiteralPath $yahooLicenseSource -Destination (Join-Path $licenseOutput 'YahooKeyKey-BSD-3-Clause.txt') -Force
Copy-Item -LiteralPath $yahooCopyingSource -Destination (Join-Path $licenseOutput 'YahooKeyKey-COPYING.txt') -Force
[pscustomobject]@{Mode='preview-no-install';Path=$exe;SHA256=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash;NoticePath=(Join-Path $outputPath 'NOTICE.txt');InstallNoticePath=(Join-Path $outputPath 'INSTALL-NOTICE.txt');YahooLicenseSHA256=(Get-FileHash -LiteralPath (Join-Path $licenseOutput 'YahooKeyKey-BSD-3-Clause.txt') -Algorithm SHA256).Hash} | ConvertTo-Json
