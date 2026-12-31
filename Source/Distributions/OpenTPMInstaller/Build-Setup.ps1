[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$ArtifactRoot,
    [Parameter(Mandatory=$true)][string]$DictionaryManifest,
    [Parameter(Mandatory=$true)][string]$DevelopmentDirectory,
    [string]$InnoCompiler
)
$ErrorActionPreference='Stop'
$sourceRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$releaseVersionHeader=Join-Path $sourceRoot 'Loaders\Windows-TSF\KeyKeyTSF\OpenTPMVersion.h'
$releaseVersionMatch=Select-String -LiteralPath $releaseVersionHeader -Pattern '^#define OPENTPM_VERSION_TEXT "(\d+\.\d+\.\d+\.\d+)"$'
if(@($releaseVersionMatch).Count -ne 1) {throw 'The release version header must contain exactly one numeric four-part version.'}
$releaseVersion=$releaseVersionMatch.Matches[0].Groups[1].Value
$artifact=[IO.Path]::GetFullPath($ArtifactRoot)
if(-not $artifact.StartsWith((Join-Path $sourceRoot 'artifacts\OpenTPM\'),[StringComparison]::OrdinalIgnoreCase)) {
    throw 'Use a dedicated artifact directory under source/artifacts/OpenTPM.'
}
if(-not $InnoCompiler) {
    $InnoCompiler=Join-Path (Split-Path -Parent $sourceRoot) 'runtime-installer-ui-20261016\tools\InnoSetup-7.1.0-x64\ISCC.exe'
}
if(-not (Test-Path -LiteralPath $InnoCompiler -PathType Leaf)) {throw 'Inno Setup compiler not found.'}
$sources=@(Get-Content -LiteralPath $DictionaryManifest -Raw | ConvertFrom-Json)
if($sources.Count -ne 2) {throw 'Supply exactly the confirmed Easy Input and Cangjie sources.'}
foreach($entry in $sources) {
    if((Get-FileHash -LiteralPath $entry.Path -Algorithm SHA256).Hash -ne $entry.SHA256) {throw "Dictionary changed: $($entry.Path)"}
}
$payload=Join-Path $artifact 'Payload'
& (Join-Path $PSScriptRoot 'Build-InstallerPayload.cmd') $payload
if($LASTEXITCODE -ne 0) {throw 'Native installer payload build/tests failed.'}
$stamp=Get-Date -Format 'yyyyMMdd-HHmmss'
$package=Join-Path $artifact ('Package-'+$stamp)
$output=Join-Path $artifact ('Setup-'+$stamp)
if((Test-Path -LiteralPath $package) -or (Test-Path -LiteralPath $output)) {throw 'Choose a fresh build timestamp.'}
foreach($name in @('x86','x64','runtime','licenses','easy','cnscj')) {
    New-Item -ItemType Directory -Path (Join-Path $package $name) -Force | Out-Null
}
Copy-Item -LiteralPath (Join-Path $payload 'native\Win32\KeyKeyTSF.dll') -Destination (Join-Path $package 'x86\KeyKeyTSF.dll')
Copy-Item -LiteralPath (Join-Path $payload 'native\x64\KeyKeyTSF.dll') -Destination (Join-Path $package 'x64\KeyKeyTSF.dll')
foreach($name in @('Cininput.exe','OpenTPMUserSetup.exe')) {
    Copy-Item -LiteralPath (Join-Path $payload $name) -Destination $package
}
Copy-Item -LiteralPath (Join-Path (Split-Path -Parent $sources[0].Path) 'change.md') -Destination (Join-Path $package 'easy\change.md')
for($index=0;$index -lt 2;$index++) {
    $method=@('easy','cnscj')[$index]
    $target=Join-Path $package ($method+'\default.cin')
    Copy-Item -LiteralPath $sources[$index].Path -Destination $target
    if((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $sources[$index].SHA256) {throw 'Staged source differs.'}
    & (Join-Path $payload 'OpenTPMUserSetup.exe') /validate-cin $target
    if($LASTEXITCODE -ne 0) {throw "Dictionary validation failed: $method"}
}
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsroot=& $vswhere -latest -products '*' -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$redist=Get-ChildItem -LiteralPath (Join-Path $vsroot 'VC\Redist\MSVC') -Directory |
    Where-Object {$_.Name -match '^\d+\.\d+\.\d+$'} | Sort-Object {[version]$_.Name} -Descending | Select-Object -First 1
if(-not $redist) {throw 'Official Visual C++ app-local runtime not found.'}
$crt=Get-ChildItem -LiteralPath (Join-Path $redist.FullName 'x64') -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
if(-not $crt) {throw 'Official x64 CRT directory not found.'}
Get-ChildItem -LiteralPath $crt.FullName -File -Filter '*.dll' | Copy-Item -Destination (Join-Path $package 'runtime')
$licenseRoot=Join-Path $DevelopmentDirectory 'LICENSE'
foreach($name in @('OpenTPM_License.txt','OpenTPM_License-中英對照.txt','OpenTPM_cnscj_License-TC&Eng.txt',
    'OpenVanilla-MIT_License_TC&Eng.txt','OpenVanilla-OVKey-MIT_TC&Eng.txt','OpenVanilla-OVUTF8Helper-MIT.txt',
    'OpenVanilla-VXHCTC2SCTable-BSD-3-Clause_TC&Eng.txt','YahooKeyKey_license_TC&Eng.txt')) {
    Copy-Item -LiteralPath (Join-Path $licenseRoot $name) -Destination (Join-Path $package 'licenses')
}
Copy-Item -LiteralPath (Join-Path $sourceRoot 'COPYING') -Destination (Join-Path $package 'licenses\YahooKeyKey-COPYING.txt')
Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'ReleaseNotices') -File | Copy-Item -Destination (Join-Path $package 'licenses')
$easySource=Join-Path $DevelopmentDirectory '輕鬆輸入法cin\候選來源\RakuRakuIME-GPLv2-0eeb972'
New-Item -ItemType Directory -Path (Join-Path $package 'easy\LICENSES') | Out-Null
Copy-Item -LiteralPath (Join-Path $easySource 'gpl.txt') -Destination (Join-Path $package 'easy\LICENSES\GPL-2.0.txt')
Copy-Item -LiteralPath (Join-Path $easySource 'ezphrase.txt') -Destination (Join-Path $package 'easy\LICENSES\ezphrase.txt')
Copy-Item -LiteralPath (Join-Path $DevelopmentDirectory '輕鬆輸入法cin\NOTICE.md') -Destination (Join-Path $package 'easy\NOTICE.md')
Copy-Item -LiteralPath (Join-Path $licenseRoot '第三方聲明草稿-20261018\government-data-license-1.0-zh-en.txt') -Destination (Join-Path $package 'cnscj\government-data-license-1.0-zh-en.txt')
@"
OpenTPM RC1 bundled dictionaries
The default.cin files are the editable sources, copied byte-for-byte without normalization.
Easy Input SHA256: $($sources[0].SHA256)
CNS Cangjie SHA256: $($sources[1].SHA256)
Source paths and hashes are recorded in the supplied dictionary manifest.
The Easy dictionary is distributed with its sibling change.md.
Keep each dictionary's original attribution, header, license and source when redistributing.
"@ | Set-Content -LiteralPath (Join-Path $package 'licenses\DICTIONARY-SOURCES.txt') -Encoding utf8
'[OpenTPM]',("Version=$releaseVersion"),'Layout=1','Methods=0','AvailableMethods=7','MethodManager=1' | Set-Content -LiteralPath (Join-Path $package 'installation.ini') -Encoding ascii
& (Join-Path $PSScriptRoot 'Write-RemovalManifest.ps1') -PackageRoot $package
$helperHash=(Get-FileHash -LiteralPath (Join-Path $package 'OpenTPMUserSetup.exe') -Algorithm SHA256).Hash
$common=@("/DPackageRoot=$package","/DHelperSHA256=$helperHash")
New-Item -ItemType Directory -Path $output | Out-Null
& $InnoCompiler @common "/DMethodsOutput=$package" (Join-Path $PSScriptRoot 'OpenTPM-InputMethods.iss')
if($LASTEXITCODE -ne 0) {throw 'Input method manager compilation failed.'}
& $InnoCompiler @common "/DUninstallOutput=$package" (Join-Path $PSScriptRoot 'OpenTPM-Remove.iss')
if($LASTEXITCODE -ne 0) {throw 'Removal wizard compilation failed.'}
& (Join-Path $PSScriptRoot 'Write-UpgradePlan.ps1') -PackageRoot $package
$common += '/DUpgradePlanSHA256=' + (Get-FileHash -LiteralPath (Join-Path $package 'upgrade-files.txt') -Algorithm SHA256).Hash
& $InnoCompiler @common /DUpgradeResumePackage "/DSetupOutput=$output" (Join-Path $PSScriptRoot 'OpenTPM-Setup.iss')
if($LASTEXITCODE -ne 0) {throw 'Reboot continuation installer compilation failed.'}
$resume=Join-Path $output 'OpenTPM-Upgrade-Resume.exe'
$resumeHash=(Get-FileHash -LiteralPath $resume -Algorithm SHA256).Hash
& $InnoCompiler @common "/DUpgradeResumeSource=$resume" "/DUpgradeResumeSHA256=$resumeHash" "/DSetupOutput=$output" (Join-Path $PSScriptRoot 'OpenTPM-Setup.iss')
if($LASTEXITCODE -ne 0) {throw 'Production installer compilation failed.'}
& $InnoCompiler @common /DUiPreview "/DSetupOutput=$output" (Join-Path $PSScriptRoot 'OpenTPM-Setup.iss')
if($LASTEXITCODE -ne 0) {throw 'Non-installing UI verification build failed.'}
& $InnoCompiler @common /DUiPreview "/DUninstallOutput=$output" (Join-Path $PSScriptRoot 'OpenTPM-Remove.iss')
if($LASTEXITCODE -ne 0) {throw 'Non-removing UI verification build failed.'}
& $InnoCompiler @common /DUiPreview "/DMethodsOutput=$output" (Join-Path $PSScriptRoot 'OpenTPM-InputMethods.iss')
if($LASTEXITCODE -ne 0) {throw 'Non-mutating manager UI verification build failed.'}
& (Join-Path $PSScriptRoot 'Build-UninstallRepair.ps1') -PackageRoot $package -OutputDirectory $output -InnoCompiler $InnoCompiler
foreach($entry in $sources) {
    if((Get-FileHash -LiteralPath $entry.Path -Algorithm SHA256).Hash -ne $entry.SHA256) {throw 'Original dictionary changed during build.'}
}
$files=@(Get-ChildItem -LiteralPath $package -Recurse -File | ForEach-Object {
    [ordered]@{Path=$_.FullName.Substring($package.Length+1);Size=$_.Length;SHA256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash}
})
$manifest=[ordered]@{Version=$releaseVersion;FileVersion=$releaseVersion;PackageRoot=$package;OutputDirectory=$output;Compiler=$InnoCompiler;
    DictionarySources=$sources;Files=$files;InstallerSHA256=(Get-FileHash -LiteralPath (Join-Path $output "OpenTPM-Setup-$releaseVersion.exe") -Algorithm SHA256).Hash;
    UpgradeResumeSHA256=$resumeHash;
    ActualInstallExecuted=$false;ActualUninstallExecuted=$false}
$manifest | ConvertTo-Json -Depth 7 | Set-Content -LiteralPath (Join-Path $output 'manifest.json') -Encoding utf8
$manifest | ConvertTo-Json -Depth 2
