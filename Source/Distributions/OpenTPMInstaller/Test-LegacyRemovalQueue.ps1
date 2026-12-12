[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$PackageRoot,
    [Parameter(Mandatory=$true)][string]$FixtureRoot,
    [Parameter(Mandatory=$true)][string]$InnoCompiler
)
$ErrorActionPreference='Stop'
$sourceRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$fixture=[IO.Path]::GetFullPath($FixtureRoot)
$package=[IO.Path]::GetFullPath($PackageRoot)
$allowed=Join-Path $sourceRoot 'artifacts\OpenTPM\'
if(-not $fixture.StartsWith($allowed,[StringComparison]::OrdinalIgnoreCase) -or
    $fixture.IndexOf('\Fixtures\',[StringComparison]::OrdinalIgnoreCase) -lt 0 -or
    $fixture -match '["{}\r\n]' -or (Test-Path -LiteralPath $fixture)) {
    throw 'Supply a new isolated fixture under artifacts/OpenTPM/.../Fixtures/.'
}
function Check([bool]$Condition,[string]$Name) {
    $script:checks++
    if(-not $Condition) {throw "Fixture failed: $Name"}
}
function Read-PendingOperations {
    $pending=(Get-Item -LiteralPath 'Registry::HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Session Manager').GetValue('PendingFileRenameOperations')
    ConvertTo-Json -InputObject $pending -Depth 4 -Compress
}
$script:checks=0
$pendingBefore=Read-PendingOperations
$legacySource=Join-Path $PSScriptRoot 'OpenTPM-Legacy-Removal.iss'
$sourceHash=(Get-FileHash -LiteralPath $legacySource -Algorithm SHA256).Hash
$source=[IO.File]::ReadAllText($legacySource)
$needle="RestartReplace(Path, '');"
if([regex]::Matches($source,[regex]::Escape($needle)).Count -ne 2) {throw 'Expected exactly two production scheduling calls.'}
$app=Join-Path $fixture 'app'
New-Item -ItemType Directory -Path (Join-Path $app 'x64'),(Join-Path $fixture 'unrelated') | Out-Null
$dll=Join-Path $app 'x64\KeyKeyTSF.dll'
Copy-Item -LiteralPath (Join-Path $package 'x64\KeyKeyTSF.dll') -Destination $dll
$dllHash=(Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash
$sentinel=Join-Path $fixture 'unrelated\sentinel.dat'
[IO.File]::WriteAllText($sentinel,'Unrelated retained data',[Text.UTF8Encoding]::new($false))
$sentinelHash=(Get-FileHash -LiteralPath $sentinel -Algorithm SHA256).Hash
$junction=Join-Path $app 'junction'
$hasJunction=$false
try {
    New-Item -ItemType Junction -Path $junction -Target (Join-Path $fixture 'unrelated') -ErrorAction Stop | Out-Null
    $hasJunction=$true
} catch {
    Write-Output ('SKIP junction fixture unavailable: '+$_.Exception.Message)
}
$legacyCopy=Join-Path $fixture 'Legacy-Removal-Mock.iss'
[IO.File]::WriteAllText($legacyCopy,$source.Replace($needle,"MockRestartReplace(Path, '');"),[Text.UTF8Encoding]::new($false))
$report=Join-Path $fixture 'mock-queue.txt'
$fixtureSource=Join-Path $fixture 'Legacy-Queue-Fixture.iss'
@'
[Setup]
AppId=OpenTPM-Legacy-Queue-Fixture
AppName=OpenTPM legacy removal queue fixture
AppVersion=1
DefaultDirName={#FixtureRoot}\app
CreateAppDir=yes
Uninstallable=no
CreateUninstallRegKey=no
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
MinVersion=10.0
DisableDirPage=yes
DisableProgramGroupPage=yes
CloseApplications=no
RestartApplications=no
OutputDir={#FixtureRoot}
OutputBaseFilename=OpenTPM-Legacy-Queue-Fixture
[Code]
var
  Queued: TStringList;
procedure MockRestartReplace(const Source, Destination: String);
begin
  if Destination <> '' then RaiseException('Fixture only accepts delete requests');
  Queued.Add(Source);
end;
#include LegacyCopy
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Rejected: Boolean;
  Lines: TArrayOfString;
  I: Integer;
begin
  Result := '';
  NeedsRestart := False;
  Log('LEGACY_QUEUE_FIXTURE_APP=' + ExpandConstant('{app}'));
  if CompareText(ExpandConstant('{app}'), '{#FixtureRoot}\app') <> 0 then
    RaiseException('Fixture application directory does not match the managed test root');
  Queued := TStringList.Create;
  try
    CheckLegacyFile('x64\KeyKeyTSF.dll');
    QueueLegacyFile('x64\KeyKeyTSF.dll');
    QueueLegacyFile('missing.dll');
    QueueLegacyDirectory('x64');
    QueueLegacyDirectory('');
    Rejected := False;
    try CheckLegacyFile('..\outside.dll'); except Rejected := True; end;
    if not Rejected then RaiseException('Traversal path was accepted');
    Rejected := False;
    try CheckLegacyFile('\outside.dll'); except Rejected := True; end;
    if not Rejected then RaiseException('Rooted path was accepted');
#ifdef TestJunction
    Rejected := False;
    try CheckLegacyFile('junction\sentinel.dat'); except Rejected := True; end;
    if not Rejected then RaiseException('Junction ancestor was accepted');
#endif
    SetArrayLength(Lines, Queued.Count + 4);
    Lines[0] := 'COUNT=' + IntToStr(Queued.Count);
    for I := 0 to Queued.Count - 1 do Lines[I + 1] := 'PATH=' + Queued[I];
    Lines[Queued.Count + 1] := 'TRAVERSAL_REJECTED=1';
    Lines[Queued.Count + 2] := 'ROOTED_REJECTED=1';
#ifdef TestJunction
    Lines[Queued.Count + 3] := 'JUNCTION_REJECTED=1';
#else
    Lines[Queued.Count + 3] := 'JUNCTION_REJECTED=SKIP';
#endif
    if not SaveStringsToUTF8File('{#Report}', Lines, False) then RaiseException('Cannot write fixture report');
  finally
    Queued.Free;
  end;
  Result := 'Fixture completed before installation';
end;
'@ | Set-Content -LiteralPath $fixtureSource -Encoding utf8
$compileArguments=@("/DFixtureRoot=$fixture","/DLegacyCopy=$legacyCopy","/DReport=$report")
if($hasJunction) {$compileArguments+='/DTestJunction'}
& $InnoCompiler @compileArguments $fixtureSource
if($LASTEXITCODE -ne 0) {throw 'Legacy queue fixture compilation failed.'}
if(-not ('OpenTPMLegacyQueueFixtureNative' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class OpenTPMLegacyQueueFixtureNative {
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
$loaded=[OpenTPMLegacyQueueFixtureNative]::LoadLibraryW($dll)
Check ($loaded -ne [IntPtr]::Zero) 'fixture TSF image is loaded without registration'
try {
    $arguments=@('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $fixture 'fixture.log')+'"'))
    $process=Start-Process -FilePath (Join-Path $fixture 'OpenTPM-Legacy-Queue-Fixture.exe') -ArgumentList $arguments -WindowStyle Hidden -PassThru -Wait
    Check ($process.ExitCode -eq 7) 'fixture stops in PrepareToInstall before installation without requesting restart'
    Check (Test-Path -LiteralPath $report) 'fixture produces the mock queue report'
    $lines=@(Get-Content -LiteralPath $report -Encoding utf8)
    $paths=@($lines | Where-Object {$_.StartsWith('PATH=')} | ForEach-Object {$_.Substring(5)})
    Check ($lines -contains 'COUNT=3') 'loaded DLL and its two directories produce exactly three scheduling calls'
    $expected=@($dll,(Join-Path $app 'x64'),$app)
    Check ($paths.Count -eq $expected.Count) 'no missing or unrelated path is queued'
    for($index=0;$index -lt $expected.Count;$index++) {
        Check ([string]::Equals($paths[$index],$expected[$index],[StringComparison]::OrdinalIgnoreCase)) ('queued path '+$index+' matches the exact managed target')
    }
    Check ($lines -contains 'TRAVERSAL_REJECTED=1') 'legacy cleanup rejects parent traversal'
    Check ($lines -contains 'ROOTED_REJECTED=1') 'legacy cleanup rejects rooted paths'
    if($hasJunction) {Check ($lines -contains 'JUNCTION_REJECTED=1') 'legacy cleanup rejects a junction ancestor'}
    Check ([OpenTPMLegacyQueueFixtureNative]::GetModuleHandleW($dll) -eq $loaded) 'mock scheduling preserves the loaded image'
    Check ((Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash -ceq $dllHash) 'mock scheduling preserves loaded DLL bytes'
    Check ((Get-FileHash -LiteralPath $sentinel -Algorithm SHA256).Hash -ceq $sentinelHash) 'unrelated sentinel remains intact'
    Check ((Read-PendingOperations) -ceq $pendingBefore) 'production pending reboot operations are unchanged'
    Check ((Get-FileHash -LiteralPath $legacySource -Algorithm SHA256).Hash -ceq $sourceHash) 'production cleanup source is unchanged'
} finally {
    if($loaded -ne [IntPtr]::Zero -and -not [OpenTPMLegacyQueueFixtureNative]::FreeLibrary($loaded)) {throw 'Could not release fixture image.'}
}
[ordered]@{Checks=$script:checks;Failures=0;MockSchedulingCalls=3;LoadedImagePreserved=$true;
    JunctionTested=$hasJunction;PendingRebootQueueUnchanged=$true;ActualWindowsSchedulingExecuted=$false;ActualProductionUninstallExecuted=$false} |
    ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $fixture 'results.json') -Encoding utf8
Write-Output "Legacy removal mock queue: checks=$script:checks failures=0"
