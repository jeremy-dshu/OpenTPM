param(
    [Parameter(Mandatory=$true)][string]$Compiler,
    [Parameter(Mandatory=$true)][string]$OutputDirectory
)
$ErrorActionPreference='Stop'
$compilerPath=(Resolve-Path -LiteralPath $Compiler).ProviderPath
if((Get-Item -LiteralPath $compilerPath).Name -ne 'ISCC.exe') {throw 'Expected Inno Setup ISCC.exe'}
$outputPath=[IO.Path]::GetFullPath($OutputDirectory)
$exe=Join-Path $outputPath 'OpenTPM-InputMethods-Preview.exe'
if(Test-Path -LiteralPath $exe) {throw 'Use a fresh preview output directory'}
$sourceRoot=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).ProviderPath
$copies=@(
    @((Join-Path $PSScriptRoot 'ReleaseNotices\OPEN-SOURCE-NOTICES.txt'),'NOTICE.txt'),
    @((Join-Path $PSScriptRoot 'ReleaseNotices\INSTALL-NOTICE.txt'),'INSTALL-NOTICE.txt'),
    @((Join-Path $sourceRoot 'LICENSES\YahooKeyKey-BSD-3-Clause.txt'),'LICENSES\YahooKeyKey-BSD-3-Clause.txt'),
    @((Join-Path $sourceRoot 'COPYING'),'LICENSES\YahooKeyKey-COPYING.txt')
)
foreach($pair in $copies) {
    if(-not (Test-Path -LiteralPath $pair[0])) {throw ('Missing notice: '+$pair[0])}
}
New-Item -ItemType Directory -Path $outputPath -Force | Out-Null
& $compilerPath '/Qp' ('/DPreviewOutput='+$outputPath) (Join-Path $PSScriptRoot 'OpenTPM-InputMethods-Preview.iss')
if($LASTEXITCODE -ne 0) {throw "Inno Setup compilation failed: $LASTEXITCODE"}
if(-not (Test-Path -LiteralPath $exe)) {throw 'Compiler did not produce the preview'}
foreach($pair in $copies) {
    $target=Join-Path $outputPath $pair[1]
    New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force | Out-Null
    Copy-Item -LiteralPath $pair[0] -Destination $target
}
[pscustomobject]@{Mode='methods-preview-no-changes';Path=$exe;SHA256=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash} | ConvertTo-Json
