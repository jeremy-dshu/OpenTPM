param(
    [Parameter(Mandatory=$true)][string]$Compiler,
    [string]$OutputDirectory = (Join-Path $PSScriptRoot 'build')
)
$ErrorActionPreference='Stop'
$compilerPath=(Resolve-Path -LiteralPath $Compiler).ProviderPath
if((Get-Item -LiteralPath $compilerPath).Name -ne 'ISCC.exe') {throw 'Expected Inno Setup ISCC.exe'}
$outputPath=[IO.Path]::GetFullPath($OutputDirectory)
if(Test-Path -LiteralPath (Join-Path $outputPath 'OpenTPM-Uninstall-Preview.exe')) {
    throw 'Preview output already exists; use a fresh directory'
}
New-Item -ItemType Directory -Path $outputPath -Force | Out-Null
& $compilerPath '/Qp' ('/DPreviewOutput='+$outputPath) (Join-Path $PSScriptRoot 'OpenTPM-Uninstall-Preview.iss')
if($LASTEXITCODE -ne 0) {throw "Inno Setup compilation failed: $LASTEXITCODE"}
$exe=Join-Path $outputPath 'OpenTPM-Uninstall-Preview.exe'
if(-not (Test-Path -LiteralPath $exe)) {throw 'Compiler did not produce the preview'}
[pscustomobject]@{Mode='preview-no-uninstall';Path=$exe;SHA256=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash} | ConvertTo-Json
