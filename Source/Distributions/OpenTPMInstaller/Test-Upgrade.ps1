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
$baseline = Join-Path (Split-Path -Parent $release) 'release-1.5.28.1-20261230'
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
    $runOnce = Get-Item -LiteralPath 'Registry::HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\RunOnce' -ErrorAction SilentlyContinue
    $pendingResume = if ($runOnce) { $runOnce.GetValue('OpenTPMProgramUpgrade') }
    [ordered]@{Languages=$tips;Pending=$session.GetValue('PendingFileRenameOperations');Pending2=$session.GetValue('PendingFileRenameOperations2');Resume=$pendingResume} |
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
'[OpenTPM]','Version=1.5.28.1','Layout=1','Methods=3','AvailableMethods=7','MethodManager=1' |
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
AppVersion=1.5.28.1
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
Check ((Run-Installer (Join-Path $fixture 'Old-Upgrade-Fixture.exe') 'old-install') -eq 0) 'old 1.5.28.1 native installation succeeds'
$foreign = Join-Path $app '保留.cin'
[IO.File]::WriteAllText($foreign,'unowned program-directory file',[Text.UTF8Encoding]::new($false))
$foreignHash = (Get-FileHash -LiteralPath $foreign).Hash
$oldState = Snapshot
Check (@(Read-Files $menu).Count -eq 2) 'old custom Start group contains both shortcuts'
Check ((Run-Check '1.5.28.1') -eq 1638) 'same version is refused numerically'
Check ((Run-Check '1.1.14.1') -eq 1638) 'older target is refused numerically'
Check ((Run-Check $releaseVersion) -eq 0) 'preflight accepts the actual prior engines when available'
Check ((Run-Check $releaseVersion (Join-Path $fixture 'other')) -ne 0) 'test adapter rejects another installation root'
Check ((Snapshot) -ceq $oldState) 'read-only preflight preserves old state'
$helperHash = (Get-FileHash -LiteralPath (Join-Path $package 'OpenTPMUserSetup.exe')).Hash
$planHash = (Get-FileHash -LiteralPath $plan).Hash
$setupSource = Join-Path $PSScriptRoot 'OpenTPM-Setup.iss'
$compile = @('/Qp','/DRollbackFixture',"/DFixtureRoot=$fixture","/DUpgradeFixtureNonce=$nonce",
    "/DUpgradeFixtureHelper=$UpgradeFixtureHelper","/DPackageRoot=$package","/DHelperSHA256=$helperHash",
    "/DUpgradePlanSHA256=$planHash","/DSetupOutput=$fixture")
& $InnoCompiler @compile /DUpgradeResumePackage $setupSource *> (Join-Path $fixture 'resume-compile.log')
if ($LASTEXITCODE -ne 0) { throw 'Upgrade continuation fixture compilation failed.' }
$resumeSource = Join-Path $fixture 'OpenTPM-Upgrade-Resume.exe'
$resumeHash = (Get-FileHash -LiteralPath $resumeSource).Hash
& $InnoCompiler @compile "/DUpgradeResumeSource=$resumeSource" "/DUpgradeResumeSHA256=$resumeHash" $setupSource *> (Join-Path $fixture 'new-compile.log')
if ($LASTEXITCODE -ne 0) { throw 'New upgrade fixture compilation failed.' }
$setup = Join-Path $fixture 'OpenTPM-Setup-Rollback-Fixture.exe'
$engines = @('x86\KeyKeyTSF.dll','x64\KeyKeyTSF.dll')
function Check-UpgradedEnginePair {
    foreach ($name in $engines) {
        Check ((Get-FileHash -LiteralPath (Join-Path $app $name)).Hash -ceq (Get-FileHash -LiteralPath (Join-Path $package $name)).Hash) "installed $name matches the new release"
    }
}
foreach ($name in $engines) {
    Check ((Get-FileHash -LiteralPath (Join-Path $app $name)).Hash -cne (Get-FileHash -LiteralPath (Join-Path $package $name)).Hash) "$name genuinely differs from the prior release"
}
$locked = [IO.File]::Open((Join-Path $app 'OpenTPM-InputMethods.exe'),[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
try { Check ((Run-Check $releaseVersion) -eq 32) 'locked changing file is detected before writes' }
finally { $locked.Dispose() }
Check ((Snapshot) -ceq $oldState) 'locked-file preflight preserves the old program and personal data'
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
Check ((Run-Installer $setup 'upgrade-direct' @('/Components=core,easy')) -eq 0) 'unlocked package replaces both actual previous engines'
Check-UpgradedEnginePair
Check (No-UpgradeBackup) 'direct upgrade retires its successful transaction backup'
Check ((@(Read-Files $personal) | ConvertTo-Json -Depth 5 -Compress) -ceq $personalBefore) 'direct upgrade preserves personal files'
Check ((Get-Content -LiteralPath (Join-Path $fixture 'upgrade-direct.log') -Raw) -notmatch 'FIXTURE_USER_COMMAND=/(prepare |activate )|FIXTURE_REGISTRATION ') 'direct upgrade skips personal preparation and machine registration'
Check ((Run-Installer (Join-Path $app 'unins000.exe') 'direct-uninstall') -eq 0) 'direct upgrade keeps a usable uninstall journal'
$deadline = [DateTime]::UtcNow.AddSeconds(10)
while ((Test-Path -LiteralPath (Join-Path $app 'unins000.exe')) -and [DateTime]::UtcNow -lt $deadline) {
    Start-Sleep -Milliseconds 100
}
Check ((Run-Installer (Join-Path $fixture 'Old-Upgrade-Fixture.exe') 'baseline-for-reboot') -eq 0) 'restore a clean previous release for the deferred case'
$oldState = Snapshot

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
$resumeKey = $machinePath + '\RunOnce'
$staged = Join-Path $fixture ("app.restart-$releaseVersion\OpenTPM-Resume.exe")
$loaded = [OpenTPMUpgradeFixtureNative]::LoadLibraryW((Join-Path $app 'x64\KeyKeyTSF.dll'))
Check ($loaded -ne [IntPtr]::Zero) 'the real previous x64 engine is mapped without registration'
try {
    Check ((Run-Check $releaseVersion) -eq 32) 'preflight reports a loaded changing engine'
    Check ((Run-Installer $setup 'locked-without-defer') -eq 7) 'locked upgrade reports the preparation error without scheduling'
    Check ((Snapshot) -ceq $oldState) 'locked refusal leaves the original program and registration byte-for-byte'
    Check ((Run-Installer $setup 'deferred' @('/DeferUpgrade=1')) -eq 8) 'deferred upgrade requests restart instead of success'
    Check ((Get-Content -LiteralPath (Join-Path $fixture 'deferred.log') -Raw).Contains('UPGRADE_RESTART_SCHEDULED')) 'installer writes the deferred result'
    Check ((Snapshot) -ceq $oldState) 'scheduling keeps both original engines, program files, ARP and personal data'
    Check (No-UpgradeBackup) 'deferred request precedes the program transaction'
    Check ((Get-FileHash -LiteralPath $staged).Hash -ceq $resumeHash) 'the protected staged executable matches the embedded package'
    $entry=@(Read-Registry $resumeKey)
    Check ($entry.Count -eq 1 -and $entry[0].Name -eq 'OpenTPMProgramUpgrade' -and $entry[0].Value -ceq ('"'+$staged+'" /ResumeFrom=1.5.28.1 /NORESTART /LOG')) 'the startup command binds to the protected copy and original version'
    Check ((Run-Installer $setup 'deferred-repeat' @('/DeferUpgrade=1')) -eq 8) 'repeating the deferred request is idempotent'
    Check ((@(Read-Registry $resumeKey).Count -eq 1) -and ((Snapshot) -ceq $oldState)) 'repeat preserves one continuation and old state'
    Check ((Run-Installer $staged 'resume-while-busy' @('/ResumeFrom=1.5.28.1')) -eq 7) 'continuation never overwrites the engine if it is still mapped'
    Check ((Snapshot) -ceq $oldState) 'still-busy continuation leaves installed files unchanged'
} finally {
    if ($loaded -ne [IntPtr]::Zero) { Check ([OpenTPMUpgradeFixtureNative]::FreeLibrary($loaded)) 'isolation releases the mapped old engine' }
}
# Simulate RunOnce consumption and an unlocked post-restart launch inside the fixture.
Remove-ItemProperty -LiteralPath ('Registry::HKEY_CURRENT_USER\'+$resumeKey) -Name OpenTPMProgramUpgrade
Check ((Run-Installer $staged 'resume-wrong-version' @('/ResumeFrom=1.4.26.1')) -eq 7) 'a stale continuation is rejected'
Check ((Snapshot) -ceq $oldState) 'wrong-version continuation leaves installed state unchanged'
Check ((Run-Installer $staged 'upgrade-resumed' @('/ResumeFrom=1.5.28.1','/Components=core,easy')) -eq 0) 'continuation replaces both engines after lock release'
Check-UpgradedEnginePair
Check ((Get-Content -LiteralPath (Join-Path $fixture 'upgrade-resumed.log') -Raw).Contains('UPGRADE_COMMIT_COMPLETE')) 'continuation verifies and commits the installed version'
Check ((Get-Content -LiteralPath (Join-Path $fixture 'upgrade-resumed.log') -Raw) -notmatch 'FIXTURE_USER_COMMAND=/(prepare |activate )|FIXTURE_REGISTRATION ') 'continuation skips personal preparation and machine registration'
$scenarios += [ordered]@{Name='direct-changed-engines';ExitCode=0;NewEngineHashesVerified=$true}
$scenarios += [ordered]@{Name='defer-and-resume';ResumeSimulated=$true;OldSnapshotPreservedUntilResume=$true;NewEngineHashesVerified=$true}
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
[ordered]@{Checks=$script:checks;Failures=0;Scenarios=$scenarios;BaselineVersion='1.5.28.1';NewVersion=$releaseVersion;
    ActualPreviousEnginesUpgraded=$true;LoadedChangingEngineDeferred=$true;DeferredSnapshotUnchanged=$true;ResumeSimulated=$true;BothNewEngineHashesVerified=$true;ContinuationSHA256=$resumeHash;
    FixtureRoot=$fixture;FixtureNonce=$nonce;ProductionSetupSourceSHA256=(Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'OpenTPM-Setup.iss')).Hash;
    UpgradeFixtureHelperSHA256=(Get-FileHash -LiteralPath $UpgradeFixtureHelper).Hash;UpgradePlanSHA256=$planHash;
    ChangingLockedFileRejected=$true;PersonalDataUnchanged=$true;CustomStartGroupPreserved=$true;
    OldSnapshotsRestored=$true;RealTsfUnchanged=$true;PendingRebootQueueUnchanged=$true;
    ActualProductionInstallExecuted=$false;ActualProductionUninstallExecuted=$false} |
    ConvertTo-Json -Depth 7 | Set-Content -LiteralPath (Join-Path $fixture 'results.json') -Encoding UTF8
Write-Output "In-place upgrade fixture: checks=$script:checks failures=0"
