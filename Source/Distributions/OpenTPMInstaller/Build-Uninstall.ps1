param(
    [Parameter(Mandatory=$true)][string]$Compiler,
    [Parameter(Mandatory=$true)][string]$Coordinator,
    [Parameter(Mandatory=$true)][string]$OutputDirectory
)
$ErrorActionPreference='Stop'
$compilerPath=(Resolve-Path -LiteralPath $Compiler).ProviderPath
$core=(Resolve-Path -LiteralPath $Coordinator).ProviderPath
if((Get-Item -LiteralPath $compilerPath).Name -ne 'ISCC.exe'){throw 'Expected ISCC.exe'}
if((Get-AuthenticodeSignature -LiteralPath $core).Status -ne 'Valid'){throw 'Coordinator must be signed and verified'}
$output=[IO.Path]::GetFullPath($OutputDirectory)
if(Test-Path -LiteralPath (Join-Path $output 'OpenTPM-Uninstall.exe')){throw 'Use a fresh output directory'}
New-Item -ItemType Directory -Path $output -Force | Out-Null
$hash=(Get-FileHash -LiteralPath $core -Algorithm SHA256).Hash
& $compilerPath /Qp ('/DCoordinatorSHA256='+$hash) ('/DUninstallOutput='+$output) (Join-Path $PSScriptRoot 'OpenTPM-Uninstall.iss')
if($LASTEXITCODE -ne 0){throw "Uninstaller compilation failed: $LASTEXITCODE"}
[pscustomobject]@{Mode='production';Path=(Join-Path $output 'OpenTPM-Uninstall.exe');CoordinatorSHA256=$hash}
