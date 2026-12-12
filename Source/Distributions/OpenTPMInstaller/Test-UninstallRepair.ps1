[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$PackageRoot,
    [Parameter(Mandatory=$true)][string]$FixtureRoot,
    [Parameter(Mandatory=$true)][string]$InnoCompiler
)
$ErrorActionPreference='Stop'
$sourceRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$package=[IO.Path]::GetFullPath($PackageRoot)
$fixture=[IO.Path]::GetFullPath($FixtureRoot)
$allowed=Join-Path $sourceRoot 'artifacts\OpenTPM\'
if(-not $fixture.StartsWith($allowed,[StringComparison]::OrdinalIgnoreCase) -or
    $fixture.IndexOf('\Fixtures\',[StringComparison]::OrdinalIgnoreCase) -lt 0 -or
    $fixture -match '["{}\r\n]' -or (Test-Path -LiteralPath $fixture)) {
    throw 'Supply a new isolated fixture under artifacts/OpenTPM/.../Fixtures/.'
}
foreach($name in @('x64\KeyKeyTSF.dll','OpenTPMUserSetup.exe','OpenTPM-Uninstall.exe')) {
    if(-not (Test-Path -LiteralPath (Join-Path $package $name) -PathType Leaf)) {throw "Missing package file: $name"}
}
if(-not (Test-Path -LiteralPath $InnoCompiler -PathType Leaf)) {throw 'Inno compiler not found.'}
$machineFixture='Registry::HKEY_CURRENT_USER\Software\OpenTPM\InstallerRollbackFixture111'
$arpFixture='Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenTPM111-Installer-Rollback-Fixture_is1'
if((Test-Path -LiteralPath $machineFixture) -or (Test-Path -LiteralPath $arpFixture)) {throw 'Prior fixture state requires inspection.'}
function Read-LiveState {
    $items=@()
    foreach($path in @(
        'Registry::HKEY_LOCAL_MACHINE\Software\Classes\CLSID\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}',
        'Registry::HKEY_LOCAL_MACHINE\Software\Classes\WOW6432Node\CLSID\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}',
        'Registry::HKEY_LOCAL_MACHINE\Software\Microsoft\CTF\TIP\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}',
        'Registry::HKEY_LOCAL_MACHINE\Software\WOW6432Node\Microsoft\CTF\TIP\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}',
        'Registry::HKEY_CURRENT_USER\Software\Microsoft\CTF\TIP\{6FECF2A5-8D2D-41C1-9AB4-F6A46DEE54D7}'
    )) {
        if(Test-Path -LiteralPath $path) {
            foreach($key in @((Get-Item -LiteralPath $path))+@(Get-ChildItem -LiteralPath $path -Recurse)) {
                foreach($name in @($key.GetValueNames()) | Sort-Object) {
                    $items += [ordered]@{Key=$key.Name;Name=$name;Kind=[string]$key.GetValueKind($name);Value=$key.GetValue($name)}
                }
            }
        }
    }
    $pending=(Get-Item -LiteralPath 'Registry::HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Session Manager').GetValue('PendingFileRenameOperations')
    [ordered]@{Registration=$items;PendingRenames=$pending} | ConvertTo-Json -Depth 8 -Compress
}
function Run-Fixture([string]$File,[string[]]$Arguments) {
    $process=Start-Process -FilePath $File -ArgumentList $Arguments -WindowStyle Hidden -PassThru -Wait
    return $process.ExitCode
}
$script:checks=0
function Check([bool]$Condition,[string]$Name) {
    $script:checks++
    if(-not $Condition) {throw "Fixture failed: $Name"}
}
$liveBefore=Read-LiveState
New-Item -ItemType Directory -Path (Join-Path $fixture 'personal'),(Join-Path $fixture 'repair') | Out-Null
$sentinel=Join-Path $fixture 'personal\settings.dat'
[IO.File]::WriteAllText($sentinel,'Retained personal dictionary and settings',[Text.UTF8Encoding]::new($false))
$sentinelHash=(Get-FileHash -LiteralPath $sentinel -Algorithm SHA256).Hash
$manifest=Join-Path $fixture 'installation.ini'
'[OpenTPM]','Layout=1','Methods=1' | Set-Content -LiteralPath $manifest -Encoding ascii
$baselineSource=Join-Path $fixture 'Legacy-Uninstall-Fixture.iss'
@'
[Setup]
AppId=OpenTPM111-Installer-Rollback-Fixture
AppName=OpenTPM uninstall repair fixture
AppVersion=0.3.1
DefaultDirName={#FixtureRoot}\app
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableWelcomePage=yes
DisableReadyPage=yes
CloseApplications=no
RestartApplications=no
UninstallLogMode=append
OutputDir={#FixtureRoot}
OutputBaseFilename=OpenTPM-Legacy-Uninstall-Fixture
[Files]
Source: "{#PackageRoot}\x64\KeyKeyTSF.dll"; DestDir: "{app}\x64"; Flags: ignoreversion
Source: "{#FixtureRoot}\installation.ini"; DestDir: "{app}"; Flags: ignoreversion
[Code]
procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then begin
    if not RegWriteStringValue(HKCU, 'Software\OpenTPM\InstallerRollbackFixture111\Machine32', 'Path', ExpandConstant('{app}\x86')) or
       not RegWriteStringValue(HKCU, 'Software\OpenTPM\InstallerRollbackFixture111\Machine64', 'Path', ExpandConstant('{app}\x64')) then
      RaiseException('Cannot create isolated fixture registration');
  end;
end;
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  Log('LEGACY_FIXTURE_UNINSTALL_EVENT');
end;
'@ | Set-Content -LiteralPath $baselineSource -Encoding utf8
& $InnoCompiler "/DFixtureRoot=$fixture" "/DPackageRoot=$package" $baselineSource
if($LASTEXITCODE -ne 0) {throw 'Legacy fixture compilation failed.'}
$app=Join-Path $fixture 'app'
$baseline=Join-Path $fixture 'OpenTPM-Legacy-Uninstall-Fixture.exe'
$exit=Run-Fixture $baseline @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/DIR="'+$app+'"'),('/LOG="'+(Join-Path $fixture 'baseline.log')+'"'))
Check ($exit -eq 0) 'baseline install succeeds'
$dll=Join-Path $app 'x64\KeyKeyTSF.dll'
$dllHash=(Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash
$dllTimestamp=(Get-Item -LiteralPath $dll).LastWriteTimeUtc
$journal=Join-Path $app 'unins000.dat'
$journalLength=(Get-Item -LiteralPath $journal).Length
Check (Test-Path -LiteralPath $arpFixture) 'baseline creates isolated native uninstall entry'
$staleQuietCommand='"'+(Join-Path $app 'OpenTPM-Uninstall.exe')+'" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART'
Set-ItemProperty -LiteralPath $arpFixture -Name 'QuietUninstallString' -Value $staleQuietCommand
Check ((Test-Path -LiteralPath ($machineFixture+'\Machine32')) -and (Test-Path -LiteralPath ($machineFixture+'\Machine64'))) 'baseline creates isolated registration'
Check ((Read-LiveState) -ceq $liveBefore) 'baseline leaves real TSF and pending reboot queue untouched'
$entries=Join-Path $fixture 'repair-files.iss'
@'
procedure CheckLegacyFiles;
begin
  Log('FIXTURE_CHECK_LEGACY_FILES');
  CheckLegacyFile('x64\KeyKeyTSF.dll');
  CheckLegacyFile('installation.ini');
end;
procedure QueueLegacyFiles;
begin
  Log('FIXTURE_QUEUE_LEGACY_FILES');
  QueueLegacyFile('x64\KeyKeyTSF.dll');
  QueueLegacyFile('installation.ini');
end;
'@ | Set-Content -LiteralPath $entries -Encoding utf8
$helperHash=(Get-FileHash -LiteralPath (Join-Path $package 'OpenTPMUserSetup.exe') -Algorithm SHA256).Hash
$repairOutput=Join-Path $fixture 'repair'
& $InnoCompiler '/DRollbackFixture' "/DFixtureRoot=$fixture" "/DPackageRoot=$package" "/DHelperSHA256=$helperHash" "/DRepairEntries=$entries" "/DRepairOutput=$repairOutput" (Join-Path $PSScriptRoot 'OpenTPM-Repair-Uninstall.iss')
if($LASTEXITCODE -ne 0) {throw 'Uninstall repair fixture compilation failed.'}
if(-not ('OpenTPMUninstallRepairFixtureNative' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class OpenTPMUninstallRepairFixtureNative {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    public static extern IntPtr LoadLibraryW(string path);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
    public static extern IntPtr GetModuleHandleW(string path);
    [DllImport("kernel32.dll", SetLastError=true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool FreeLibrary(IntPtr module);
}
'@
}
$loaded=[OpenTPMUninstallRepairFixtureNative]::LoadLibraryW($dll)
Check ($loaded -ne [IntPtr]::Zero) 'fixture TSF DLL is loaded without registration'
try {
    $repair=Join-Path $repairOutput 'OpenTPM-Repair-Uninstall.exe'
    $exit=Run-Fixture $repair @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/DIR="'+$app+'"'),('/LOG="'+(Join-Path $fixture 'repair.log')+'"'))
    Check ($exit -eq 0) 'repair succeeds while TSF image remains loaded'
    Check ($null -ne (Get-Process -Id $PID)) 'repair preserves the process holding the loaded image'
    Check ([OpenTPMUninstallRepairFixtureNative]::GetModuleHandleW($dll) -eq $loaded) 'repair leaves the same fixture image loaded'
    Check ((Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash -ceq $dllHash) 'repair preserves loaded DLL bytes'
    Check ((Get-Item -LiteralPath $dll).LastWriteTimeUtc -eq $dllTimestamp) 'repair preserves loaded DLL timestamp'
    Check ((Get-Item -LiteralPath $journal).Length -gt $journalLength) 'repair appends to the existing native uninstall journal'
    Check (-not (Test-Path -LiteralPath (Join-Path $app 'unins001.exe'))) 'repair does not create a second native uninstaller'
    Check (-not (Test-Path -LiteralPath (Join-Path $app 'unins001.dat'))) 'repair does not create a second uninstall journal'
    $arp=Get-ItemProperty -LiteralPath $arpFixture
    $launchCommand='"'+(Join-Path $app 'OpenTPMUserSetup.exe')+'" /launch-user-removal "'+$app+'"'
    Check ($arp.UninstallString -ceq $launchCommand) 'repair updates the Windows uninstall entry to the desktop launch helper'
    Check ($null -eq $arp.QuietUninstallString) 'repair removes the stale quiet uninstall entry'
    Check ((Read-LiveState) -ceq $liveBefore) 'loaded-image repair leaves real TSF and pending reboot queue untouched'
} finally {
    if($loaded -ne [IntPtr]::Zero) {
        $released=[OpenTPMUninstallRepairFixtureNative]::FreeLibrary($loaded)
        $loaded=[IntPtr]::Zero
        if(-not $released) {throw 'Could not release fixture image; do not run fixture uninstall.'}
    }
}
Check ([OpenTPMUninstallRepairFixtureNative]::GetModuleHandleW($dll) -eq [IntPtr]::Zero) 'fixture image is released before native uninstall'
$exit=Run-Fixture (Join-Path $app 'unins000.exe') @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $fixture 'uninstall.log')+'"'))
Check ($exit -eq 0) 'repaired native fixture uninstall succeeds after image release'
Check (-not (Test-Path -LiteralPath $app)) 'repaired native journal removes all fixture program files'
Check (-not (Test-Path -LiteralPath $machineFixture)) 'new uninstall event removes isolated registration'
Check (-not (Test-Path -LiteralPath $arpFixture)) 'native uninstall removes its isolated Add/Remove entry'
$uninstallLog=Get-Content -LiteralPath (Join-Path $fixture 'uninstall.log') -Raw
Check ($uninstallLog.Contains('FIXTURE_CHECK_LEGACY_FILES')) 'new uninstall event validates legacy cleanup paths'
Check ($uninstallLog.Contains('FIXTURE_QUEUE_LEGACY_FILES')) 'new uninstall event runs legacy cleanup after unregistering'
Check ($uninstallLog -notmatch 'LEGACY_REMOVAL_(FILE|DIRECTORY)_QUEUED=') 'unlocked legacy files are removed without reboot scheduling'
Check ((Get-FileHash -LiteralPath $sentinel -Algorithm SHA256).Hash -ceq $sentinelHash) 'personal settings outside the install root are retained'
Check ((Read-LiveState) -ceq $liveBefore) 'fixture uninstall leaves real TSF and pending reboot queue untouched'
[ordered]@{Checks=$script:checks;Failures=0;HeldLoadedImageDuringRepair=$true;NativeUninstallAfterImageRelease=$true;LegacyCleanupRemovedUnlockedFilesWithoutQueue=$true;
    RealTsfUnchanged=$true;PendingRebootQueueUnchanged=$true;ActualProductionInstallExecuted=$false;ActualProductionUninstallExecuted=$false} |
    ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $fixture 'results.json') -Encoding utf8
Write-Output "Uninstall repair fixture: checks=$script:checks failures=0"
