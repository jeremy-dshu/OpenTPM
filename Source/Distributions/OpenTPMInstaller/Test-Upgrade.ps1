[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$PackageRoot,
    [Parameter(Mandatory=$true)][string]$FixtureRoot,
    [Parameter(Mandatory=$true)][string]$InnoCompiler,
    [Parameter(Mandatory=$true)][string]$UpgradeFixtureHelper,
    [string[]]$FailureStages = @('upgrade-after-files','upgrade-before-commit','upgrade-after-registry')
)
$ErrorActionPreference = 'Stop'
$sourceRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$versionMatch = Select-String -LiteralPath (Join-Path $sourceRoot 'Loaders\Windows-TSF\KeyKeyTSF\OpenTPMVersion.h') -Pattern '^#define OPENTPM_VERSION_TEXT "(\d+\.\d+\.\d+\.\d+)"$'
if (@($versionMatch).Count -ne 1) { throw 'Invalid canonical release version.' }
$releaseVersion = $versionMatch.Matches[0].Groups[1].Value
$release = Split-Path -Parent $sourceRoot
$fixture = [IO.Path]::GetFullPath($FixtureRoot)
$allowed = Join-Path $sourceRoot 'artifacts\OpenTPM\'
if (-not $fixture.StartsWith($allowed,[StringComparison]::OrdinalIgnoreCase) -or
    $fixture.IndexOf('\Fixtures\',[StringComparison]::OrdinalIgnoreCase) -lt 0 -or
    $fixture -match '["{}\r\n]' -or (Test-Path -LiteralPath $fixture)) {
    throw 'Supply a fresh upgrade fixture below Source/artifacts/OpenTPM/.../Fixtures/.'
}
$package = [IO.Path]::GetFullPath($PackageRoot)
$baseline = Join-Path (Split-Path -Parent $release) 'release-1.2.26.1-20261212'
$plan = Join-Path $package 'upgrade-files.txt'
foreach ($file in @($plan,$InnoCompiler,$UpgradeFixtureHelper,(Join-Path $baseline 'Setup\manifest.json'))) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw ('Missing test input: ' + $file) }
}
$nonce = [guid]::NewGuid().ToString('N')
$appId = 'OpenTPM-Upgrade-Fixture-' + $nonce
$arpPath = 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\' + $appId + '_is1'
$machinePath = 'SOFTWARE\OpenTPM\UpgradeFixture\' + $nonce
$app = Join-Path $fixture 'app'
$menu = Join-Path $fixture 'menu\CustomGroup'
$personal = Join-Path $fixture 'personal'
$oldPayload = Join-Path $fixture 'old-payload'
$script:checks = 0
$scenarios = @()
function Check([bool]$Condition,[string]$Name) {
    $script:checks++
    if (-not $Condition) { throw ('Upgrade fixture failed: ' + $Name) }
}
function Read-Registry([string]$Path) {
    $hive = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]::Registry64)
    $key = $hive.OpenSubKey($Path)
    try {
        if (-not $key) { return @() }
        return @(foreach ($name in @($key.GetValueNames() | Sort-Object)) {
            [ordered]@{Name=$name;Kind=[string]$key.GetValueKind($name);Value=$key.GetValue($name,$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)}
        })
    } finally { if ($key) {$key.Close()}; $hive.Close() }
}
function Read-Files([string]$Root) {
    if (-not (Test-Path -LiteralPath $Root)) { return @() }
    return @(Get-ChildItem -LiteralPath $Root -Recurse -Force -File | Sort-Object FullName | ForEach-Object {
        [ordered]@{Path=$_.FullName.Substring($Root.Length+1);Bytes=$_.Length;SHA256=(Get-FileHash -LiteralPath $_.FullName).Hash}
    })
}
function Snapshot {
    [ordered]@{Files=@(Read-Files $app);Arp=@(Read-Registry $arpPath);Registration=@(Read-Registry $machinePath);
        Menu=@(Read-Files $menu);Personal=@(Read-Files $personal)} | ConvertTo-Json -Depth 10 -Compress
}
function No-UpgradeBackup {
    @(Get-ChildItem -LiteralPath $fixture -Directory -Force | Where-Object {$_.Name.StartsWith('app.upgrade-',[StringComparison]::OrdinalIgnoreCase)}).Count -eq 0
}
function Read-LiveState {
    $tips = @(foreach ($language in Get-WinUserLanguageList) {
        [ordered]@{Tag=$language.LanguageTag;Tips=@($language.InputMethodTips)}
    })
    $session = Get-Item -LiteralPath 'Registry::HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Session Manager'
    [ordered]@{Languages=$tips;Pending=$session.GetValue('PendingFileRenameOperations');Pending2=$session.GetValue('PendingFileRenameOperations2')} |
        ConvertTo-Json -Depth 8 -Compress
}
function Run-Installer([string]$File,[string]$Name,[string[]]$Extra=@()) {
    $arguments = @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/DIR="'+$app+'"'),('/LOG="'+(Join-Path $fixture ($Name+'.log'))+'"')) + $Extra
    $process = Start-Process -FilePath $File -ArgumentList $arguments -WindowStyle Hidden -PassThru
    if (-not $process.WaitForExit(90000)) { throw ('Fixture did not exit; inspect it before retrying: ' + $Name) }
    return $process.ExitCode
}
function Run-Check([string]$Version,[string]$Root=$app) {
    $log = Join-Path $fixture ('preflight-'+[guid]::NewGuid().ToString('N'))
    $arguments = @('--upgrade-fixture',('"'+$fixture+'"'),$nonce,'/upgrade-check',('"'+$Root+'"'),$Version,('"'+$plan+'"'))
    $process = Start-Process -FilePath $UpgradeFixtureHelper -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput ($log+'.out') -RedirectStandardError ($log+'.err')
    if (-not $process.WaitForExit(60000)) { throw 'Upgrade preflight did not exit; inspect its process before retrying.' }
    return $process.ExitCode
}
$liveBefore = Read-LiveState
if (@(Read-Registry $arpPath).Count -or @(Read-Registry $machinePath).Count) { throw 'Unexpected fixture registration already exists.' }
New-Item -ItemType Directory -Path $oldPayload,$personal -Force | Out-Null
$baselineManifest = Get-Content -LiteralPath (Join-Path $baseline 'Setup\manifest.json') -Raw | ConvertFrom-Json
foreach ($line in Get-Content -LiteralPath $plan -Encoding UTF8) {
    if (-not $line.Trim()) { continue }
    $parts = $line -split "`t",2
    if ($parts.Count -ne 2 -or $parts[0] -notmatch '^[0-9A-Fa-f]{64}$') { throw 'Invalid upgrade plan test input.' }
    $relative = $parts[1]
    $source = Join-Path $baseline ('Package\'+$relative)
    $manifestPath = $relative
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
        $source = Join-Path $baseline ('Package\runtime\'+$relative)
        $manifestPath = 'runtime\'+$relative
    }
    if ($relative -ceq 'OpenTPM.ico') {
        $source = Join-Path $baseline 'Source\Distributions\OpenTPMInstaller\Assets\OpenTPM.ico'
    } else {
        $pin = @($baselineManifest.Files | Where-Object Path -CEQ $manifestPath)
        if ($pin.Count -eq 0) { continue } # This destination is introduced by the new package.
        if ($pin.Count -ne 1 -or (Get-FileHash -LiteralPath $source).Hash -cne $pin[0].SHA256) { throw ('Baseline payload changed: '+$relative) }
    }
    $destination = Join-Path $oldPayload $relative
    New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
    Copy-Item -LiteralPath $source -Destination $destination
}
'[OpenTPM]','Version=1.2.26.1','Layout=1','Methods=3','AvailableMethods=7','MethodManager=1' |
    Set-Content -LiteralPath (Join-Path $oldPayload 'installation.ini') -Encoding ASCII
foreach ($name in @('user\settings.dat','user\profile.dat','effect\custom.wav','generic\active.cin.enc','generic\active.key.dpapi','external-source.cin')) {
    $path = Join-Path $personal $name
    New-Item -ItemType Directory -Path (Split-Path -Parent $path) -Force | Out-Null
    [IO.File]::WriteAllText($path,('preserve original '+$name),[Text.UTF8Encoding]::new($false))
}
# These are the existing fake-user adapter's paths. A fresh-install branch would change them.
Copy-Item -LiteralPath (Join-Path $personal 'user\settings.dat') -Destination (Join-Path $personal 'settings.dat')
[IO.File]::WriteAllText((Join-Path $personal 'profile.dat'),'enabled-mask=4; selected=generic',[Text.UTF8Encoding]::new($false))
$personalBefore = @(Read-Files $personal) | ConvertTo-Json -Depth 5 -Compress
$oldSource = Join-Path $fixture 'Old-Upgrade-Fixture.iss'
@'
[Setup]
AppId={#FixtureAppId}
AppName=OpenTPM isolated upgrade fixture
AppVersion=1.2.26.1
DefaultDirName={#FixtureRoot}\app
DefaultGroupName=CustomGroup
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableWelcomePage=yes
DisableReadyPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
CloseApplications=no
RestartApplications=no
UninstallLogMode=append
OutputDir={#FixtureRoot}
OutputBaseFilename=Old-Upgrade-Fixture
[Files]
Source: "{#OldPayload}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
[Icons]
Name: "{#FixtureRoot}\menu\CustomGroup\由檔案更新.cin"; Filename: "{app}\Cininput.exe"; Parameters: "/update"
Name: "{#FixtureRoot}\menu\CustomGroup\新增／移除輸入法"; Filename: "{app}\OpenTPM-InputMethods.exe"
[Registry]
Root: HKCU; Subkey: "Software\OpenTPM\UpgradeFixture\{#FixtureNonce}"; ValueType: string; ValueName: "Machine32"; ValueData: "{app}\x86\KeyKeyTSF.dll"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\OpenTPM\UpgradeFixture\{#FixtureNonce}"; ValueType: string; ValueName: "Machine64"; ValueData: "{app}\x64\KeyKeyTSF.dll"; Flags: uninsdeletekey
'@ | Set-Content -LiteralPath $oldSource -Encoding UTF8
& $InnoCompiler '/Qp' "/DFixtureRoot=$fixture" "/DFixtureAppId=$appId" "/DFixtureNonce=$nonce" "/DOldPayload=$oldPayload" $oldSource *> (Join-Path $fixture 'old-compile.log')
if ($LASTEXITCODE -ne 0) { throw 'Old upgrade fixture compilation failed.' }
Check ((Run-Installer (Join-Path $fixture 'Old-Upgrade-Fixture.exe') 'old-install') -eq 0) 'old 1.2.26.1 native installation succeeds'
$foreign = Join-Path $app '保留.cin'
[IO.File]::WriteAllText($foreign,'unowned program-directory file',[Text.UTF8Encoding]::new($false))
$foreignHash = (Get-FileHash -LiteralPath $foreign).Hash
$oldState = Snapshot
Check (@(Read-Files $menu).Count -eq 2) 'old custom Start group contains both shortcuts'
Check ((Run-Check '1.2.26.1') -eq 1638) 'same version is refused numerically'
Check ((Run-Check '1.1.14.1') -eq 1638) 'older target is refused numerically'
Check ((Run-Check $releaseVersion) -eq 50) 'previous release requires changed-engine handling despite increasing version'
Check ((Run-Check $releaseVersion (Join-Path $fixture 'other')) -ne 0) 'test adapter rejects another installation root'
Check ((Snapshot) -ceq $oldState) 'read-only preflight and refusals preserve old state'
$helperHash = (Get-FileHash -LiteralPath (Join-Path $package 'OpenTPMUserSetup.exe')).Hash
$planHash = (Get-FileHash -LiteralPath $plan).Hash
& $InnoCompiler '/Qp' '/DRollbackFixture' "/DFixtureRoot=$fixture" "/DUpgradeFixtureNonce=$nonce" "/DUpgradeFixtureHelper=$UpgradeFixtureHelper" "/DPackageRoot=$package" "/DHelperSHA256=$helperHash" "/DUpgradePlanSHA256=$planHash" "/DSetupOutput=$fixture" (Join-Path $PSScriptRoot 'OpenTPM-Setup.iss') *> (Join-Path $fixture 'new-compile.log')
if ($LASTEXITCODE -ne 0) { throw 'New upgrade fixture compilation failed.' }
$setup = Join-Path $fixture 'OpenTPM-Setup-Rollback-Fixture.exe'
foreach ($name in @('x86\KeyKeyTSF.dll','x64\KeyKeyTSF.dll')) {
    Check ((Get-FileHash -LiteralPath (Join-Path $app $name)).Hash -cne (Get-FileHash -LiteralPath (Join-Path $package $name)).Hash) "$name genuinely differs from previous release"
}
$refused = Run-Installer $setup 'actual-previous-engine-refusal'
Check ($refused -ne 0) 'installer refuses replacing the previous release engines'
Check ((Get-Content -LiteralPath (Join-Path $fixture 'actual-previous-engine-refusal.log') -Raw).Contains('UPGRADE_COMMAND exit=50')) 'installer reaches the changed-engine safety guard'
Check ((Snapshot) -ceq $oldState) 'actual previous release refusal leaves all old state unchanged'
Check (No-UpgradeBackup) 'refusal occurs before creating an upgrade backup'
Check ((Read-LiveState) -ceq $liveBefore) 'actual refusal leaves real input methods and reboot queue unchanged'
$scenarios += [ordered]@{Name='actual-previous-engine-refusal';ExitCode=$refused;OldSnapshotRestored=$true}

# The following checks use the same isolated app with a synthetic prior
# four-part version. This tests a normal lower-to-higher version transition.
$syntheticVersion='1.1.16.0'
'[OpenTPM]',("Version=$syntheticVersion"),'Layout=1','Methods=3','AvailableMethods=7','MethodManager=1' |
    Set-Content -LiteralPath (Join-Path $app 'installation.ini') -Encoding ASCII
Set-ItemProperty -LiteralPath ('Registry::HKEY_CURRENT_USER\'+$arpPath) -Name DisplayVersion -Value $syntheticVersion
$oldState = Snapshot
Check ((Run-Check $releaseVersion) -eq 50) 'lower synthetic version passes numeric ordering but changed engines remain refused'
$refused = Run-Installer $setup 'synthetic-changing-engines'
Check ($refused -ne 0) 'installer refuses changed engines despite a valid increasing version'
Check ((Get-Content -LiteralPath (Join-Path $fixture 'synthetic-changing-engines.log') -Raw).Contains('UPGRADE_COMMAND exit=50')) 'installer reaches changed-engine safety guard'
Check ((Snapshot) -ceq $oldState) 'changed-engine refusal leaves every byte and registry value unchanged'
Check (No-UpgradeBackup) 'changed-engine refusal occurs before backup'
Check ((Read-LiveState) -ceq $liveBefore) 'changed-engine refusal leaves live state untouched'
$scenarios += [ordered]@{Name='synthetic-changing-engines';ExitCode=$refused;OldSnapshotRestored=$true}

# Keep the established rollback and unchanged-engine transaction coverage by
# making the isolated fixture's core bytes identical to the new package.
foreach ($name in @('x86\KeyKeyTSF.dll','x64\KeyKeyTSF.dll')) {
    Copy-Item -LiteralPath (Join-Path $package $name) -Destination (Join-Path $app $name) -Force
}
$oldState = Snapshot
Check ((Run-Check $releaseVersion) -eq 0) 'increasing version is supported for unchanged-engine fixture'
$core = Join-Path $app 'x64\KeyKeyTSF.dll'
$coreBytes = [IO.File]::ReadAllBytes($core)
$differentCore = [byte[]]$coreBytes.Clone()
$differentCore[$differentCore.Length-1] = $differentCore[$differentCore.Length-1] -bxor 1
try {
    [IO.File]::WriteAllBytes($core,$differentCore)
    $changedCoreState = Snapshot
    Check ((Run-Check $releaseVersion) -eq 50) 'changing the TSF core is refused by the supported upgrade policy'
    Check ((Snapshot) -ceq $changedCoreState) 'unsupported core change is refused without further mutation'
} finally { [IO.File]::WriteAllBytes($core,$coreBytes) }
Check ((Snapshot) -ceq $oldState) 'core-policy fixture restores the original old bytes'
$locked = [IO.File]::Open((Join-Path $app 'OpenTPM-InputMethods.exe'),[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
try { Check ((Run-Check $releaseVersion) -eq 32) 'changing locked file is refused before writes' }
finally { $locked.Dispose() }
Check ((Snapshot) -ceq $oldState) 'locked-file refusal preserves programs, journal, entry and data'
foreach ($stage in $FailureStages) {
    $code = Run-Installer $setup $stage @('/Components=core,easy',('/FailAt='+$stage))
    Check ($code -ne 0) ($stage+' reports failure')
    Check ((Get-Content -LiteralPath (Join-Path $fixture ($stage+'.log')) -Raw).Contains('FIXTURE_FAILURE='+$stage)) ($stage+' reaches the requested production injection')
    Check ((Get-Content -LiteralPath (Join-Path $fixture ($stage+'.log')) -Raw) -notmatch 'FIXTURE_USER_COMMAND=/(prepare |activate )|FIXTURE_REGISTRATION ') ($stage+' skips fresh user preparation, activation and DLL registration')
    Check ((Snapshot) -ceq $oldState) ($stage+' restores every old file, uninstall journal, ARP value, custom shortcut and personal byte')
    Check (No-UpgradeBackup) ($stage+' removes its completed rollback backup')
    Check ((Read-LiveState) -ceq $liveBefore) ($stage+' preserves real input methods and pending reboot operations')
    $scenarios += [ordered]@{Name=$stage;ExitCode=$code;OldSnapshotRestored=$true}
}
if (-not ('OpenTPMUpgradeFixtureNative' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class OpenTPMUpgradeFixtureNative {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr LoadLibraryW(string path);
    [DllImport("kernel32.dll", SetLastError=true)] [return: MarshalAs(UnmanagedType.Bool)] public static extern bool FreeLibrary(IntPtr module);
}
'@
}
$loaded = [OpenTPMUpgradeFixtureNative]::LoadLibraryW((Join-Path $app 'x64\KeyKeyTSF.dll'))
Check ($loaded -ne [IntPtr]::Zero) 'old unchanged TSF DLL is actually loaded'
try { Check ((Run-Installer $setup 'upgrade-success' @('/Components=core,easy')) -eq 0) 'upgrade succeeds with the unchanged TSF DLL mapped' }
finally { if ($loaded -ne [IntPtr]::Zero) { Check ([OpenTPMUpgradeFixtureNative]::FreeLibrary($loaded)) 'loaded fixture DLL is released before uninstall' } }
Check ((Get-Content -LiteralPath (Join-Path $fixture 'upgrade-success.log') -Raw) -notmatch 'FIXTURE_USER_COMMAND=/(prepare |activate )|FIXTURE_REGISTRATION ') 'successful upgrade skips fresh user preparation, activation and DLL registration'
$ini = Get-Content -LiteralPath (Join-Path $app 'installation.ini') -Raw
foreach ($name in @('easy\default.cin','easy\change.md')) {
    Check ((Get-FileHash -LiteralPath (Join-Path $app $name)).Hash -ceq (Get-FileHash -LiteralPath (Join-Path $package $name)).Hash) ('installed supplied file matches exactly: '+$name)
}
Check ($ini -match ('(?m)^Version=' + [regex]::Escape($releaseVersion) + '\s*$')) "installed version is $releaseVersion"
Check ($ini -match '(?m)^Methods=3\s*$') 'initial method mask is preserved instead of selected default components'
Check ((@(Read-Files $personal) | ConvertTo-Json -Depth 5 -Compress) -ceq $personalBefore) 'current user mask4, binding, table/key fixtures, sound and settings remain unchanged'
$oldSnapshot = $oldState | ConvertFrom-Json
Check ((@(Read-Files $menu) | ConvertTo-Json -Depth 5 -Compress) -ceq ($oldSnapshot.Menu | ConvertTo-Json -Depth 5 -Compress)) 'custom Start group and shortcut bytes remain unchanged'
Check ((Read-Registry $machinePath | ConvertTo-Json -Depth 5 -Compress) -ceq ($oldSnapshot.Registration | ConvertTo-Json -Depth 5 -Compress)) 'existing isolated registration remains unchanged'
Check ((Get-FileHash -LiteralPath $foreign).Hash -ceq $foreignHash) 'unowned program-directory file remains untouched'
Check (-not (Test-Path -LiteralPath (Join-Path $app 'unins001.exe')) -and -not (Test-Path -LiteralPath (Join-Path $app 'unins001.dat'))) 'upgrade uses one native uninstall journal'
Check (No-UpgradeBackup) 'successful upgrade retires its committed backup'
$arp = Read-Registry $arpPath
Check (@($arp | Where-Object {$_.Name -ceq 'DisplayVersion' -and $_.Value -ceq $releaseVersion}).Count -eq 1) 'Windows entry reports new version'
$committed = Snapshot
Check ((Run-Installer $setup 'same-version') -ne 0) 'repeating the new installer is refused'
Check ((Snapshot) -ceq $committed) 'same-version refusal preserves committed upgrade'
$owned = @($oldSnapshot.Files.Path | Where-Object {$_ -cne '保留.cin'}) + @('easy\change.md')
Check ((Run-Installer (Join-Path $app 'unins000.exe') 'upgraded-uninstall') -eq 0) 'upgraded native journal can uninstall the fixture'
$deadline = [DateTime]::UtcNow.AddSeconds(10)
while ((Test-Path -LiteralPath (Join-Path $app 'unins000.exe')) -and [DateTime]::UtcNow -lt $deadline) {
    Start-Sleep -Milliseconds 100
}
foreach ($name in $owned) { Check (-not (Test-Path -LiteralPath (Join-Path $app $name))) ('uninstall removes old managed file: '+$name) }
Check ((Get-FileHash -LiteralPath $foreign).Hash -ceq $foreignHash) 'uninstall preserves the unowned program-directory file'
Check (@(Read-Registry $arpPath).Count -eq 0 -and @(Read-Registry $machinePath).Count -eq 0) 'fixture uninstall removes only its own registration'
Check ((@(Read-Files $personal) | ConvertTo-Json -Depth 5 -Compress) -ceq $personalBefore) 'fixture uninstall retains all personal and external source bytes'
Check ((Read-LiveState) -ceq $liveBefore) 'complete upgrade test leaves live input methods and reboot queue unchanged'
[ordered]@{Checks=$script:checks;Failures=0;Scenarios=$scenarios;BaselineVersion='1.2.26.1';NewVersion=$releaseVersion;
    ActualPreviousEnginesRejected=$true;SyntheticLowerVersion=$syntheticVersion;SyntheticChangedEnginesRejected=$true;
    FixtureRoot=$fixture;FixtureNonce=$nonce;ProductionSetupSourceSHA256=(Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'OpenTPM-Setup.iss')).Hash;
    UpgradeFixtureHelperSHA256=(Get-FileHash -LiteralPath $UpgradeFixtureHelper).Hash;UpgradePlanSHA256=$planHash;
    LoadedUnchangedDllUpgradeVerified=$true;ChangingLockedFileRejected=$true;PersonalDataUnchanged=$true;CustomStartGroupPreserved=$true;
    OldSnapshotsRestored=$true;RealTsfUnchanged=$true;PendingRebootQueueUnchanged=$true;
    ActualProductionInstallExecuted=$false;ActualProductionUninstallExecuted=$false} |
    ConvertTo-Json -Depth 7 | Set-Content -LiteralPath (Join-Path $fixture 'results.json') -Encoding UTF8
Write-Output "In-place upgrade fixture: checks=$script:checks failures=0"
