[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$InnoCompiler,
    [switch]$PrepareOnly
)
$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path -Parent $PSScriptRoot
$sourceRoot = Join-Path $repositoryRoot 'Source'
$versionHeader = Join-Path $sourceRoot 'Loaders\Windows-TSF\KeyKeyTSF\OpenTPMVersion.h'
$versionMatch = Select-String -LiteralPath $versionHeader -Pattern '^#define OPENTPM_VERSION_TEXT "(\d+\.\d+\.\d+\.\d+)"$'
if (@($versionMatch).Count -ne 1) { throw 'Expected one four-part release version.' }
$releaseVersion = $versionMatch.Matches[0].Groups[1].Value
if (-not (Test-Path -LiteralPath $InnoCompiler -PathType Leaf)) { throw 'Specify an existing Inno Setup compiler with -InnoCompiler.' }
$compilerPath = (Resolve-Path -LiteralPath $InnoCompiler).Path
$artifactRoot = Join-Path $sourceRoot ('artifacts\OpenTPM\Release-' + $releaseVersion)
$buildInputs = Join-Path $artifactRoot 'BuildInputs'
$developmentRoot = Join-Path $buildInputs 'Development'
$licenseRoot = Join-Path $developmentRoot 'LICENSE'
$easyRoot = Join-Path $developmentRoot '輕鬆輸入法cin'
$easyLicenseRoot = Join-Path $easyRoot '候選來源\RakuRakuIME-GPLv2-0eeb972'
$governmentLicenseRoot = Join-Path $licenseRoot '第三方聲明草稿-20261018'
New-Item -ItemType Directory -Path $licenseRoot,$easyLicenseRoot,$governmentLicenseRoot -Force | Out-Null

# Preserve the original release build script and stage its expected inputs locally.
foreach ($name in @('OpenTPM_License.txt','OpenTPM_License-中英對照.txt','OpenTPM_cnscj_License-TC&Eng.txt',
    'OpenVanilla-MIT_License_TC&Eng.txt','OpenVanilla-OVKey-MIT_TC&Eng.txt','OpenVanilla-OVUTF8Helper-MIT.txt',
    'OpenVanilla-VXHCTC2SCTable-BSD-3-Clause_TC&Eng.txt','YahooKeyKey_license_TC&Eng.txt')) {
    Copy-Item -LiteralPath (Join-Path $repositoryRoot ('LICENSE\' + $name)) -Destination $licenseRoot
}
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'Inputs\easy\LICENSES\GPL-2.0.txt') -Destination (Join-Path $easyLicenseRoot 'gpl.txt')
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'Inputs\easy\LICENSES\ezphrase.txt') -Destination $easyLicenseRoot
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'Inputs\easy\NOTICE.md') -Destination $easyRoot
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'Inputs\cnscj\LICENSES\OGDL-Taiwan-1.0.txt') -Destination (Join-Path $governmentLicenseRoot 'government-data-license-1.0-zh-en.txt')

$dictionaryInputRoot = Join-Path $repositoryRoot 'Inputs'
$dictionaries = @(Get-Content -LiteralPath (Join-Path $dictionaryInputRoot 'dictionaries.json') -Raw -Encoding UTF8 | ConvertFrom-Json)
if ($dictionaries.Count -ne 2) { throw 'Expected Easy and CNS Cangjie dictionary entries, in that order.' }
$resolvedDictionaries = @($dictionaries | ForEach-Object {
    $dictionaryPath = (Resolve-Path -LiteralPath (Join-Path $dictionaryInputRoot $_.Path)).Path
    if ((Get-FileHash -LiteralPath $dictionaryPath -Algorithm SHA256).Hash -ne $_.SHA256) { throw "Dictionary hash mismatch: $($_.Path)" }
    [ordered]@{Path=$dictionaryPath;SHA256=$_.SHA256}
})
$dictionaryManifest = Join-Path $buildInputs 'dictionaries.json'
$resolvedDictionaries | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath $dictionaryManifest -Encoding UTF8
if ($PrepareOnly) {
    Write-Output 'Build inputs and dictionary hashes verified. Compilation was not started.'
    return
}
& (Join-Path $sourceRoot 'Distributions\OpenTPMInstaller\Build-Setup.ps1') `
    -ArtifactRoot $artifactRoot -DictionaryManifest $dictionaryManifest `
    -DevelopmentDirectory $developmentRoot -InnoCompiler $compilerPath
Write-Output ('Build output directory: ' + $artifactRoot)
