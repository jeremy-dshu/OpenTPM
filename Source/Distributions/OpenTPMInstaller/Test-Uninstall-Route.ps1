[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$FixtureRoot,
    [Parameter(Mandatory=$true)][string]$InnoCompiler
)
$ErrorActionPreference='Stop'
$fixture=[IO.Path]::GetFullPath($FixtureRoot)
$sourceRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if(-not $fixture.StartsWith(($sourceRoot.TrimEnd('\')+'\'),[StringComparison]::OrdinalIgnoreCase) -or
    $fixture.IndexOf('\Fixtures\',[StringComparison]::OrdinalIgnoreCase) -lt 0 -or
    $fixture -match '["{}\r\n]' -or (Test-Path -LiteralPath $fixture)) {
    throw 'Supply a new isolated directory under source/.../Fixtures/.'
}
if(-not (Test-Path -LiteralPath $InnoCompiler -PathType Leaf)) {throw 'Inno compiler not found.'}
$route=Join-Path $PSScriptRoot 'OpenTPM-Uninstall-Route.iss'
if(-not (Test-Path -LiteralPath $route -PathType Leaf)) {throw 'Production route module not found.'}
$nonce=[guid]::NewGuid().ToString('N')
$appId='OTPM-Route-'+$nonce
$mutexName='OpenTPM-Uninstall-Route-Fixture-'+$nonce
$arp='Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Uninstall\'+$appId+'_is1'
if(Test-Path -LiteralPath $arp) {throw 'Unexpected existing fixture registration.'}
function Read-LiveState {
    $languages=Get-WinUserLanguageList
    $list=@(foreach($language in $languages) {
        [ordered]@{Tag=$language.LanguageTag;Tips=@($language.InputMethodTips)}
    })
    $pending=(Get-Item -LiteralPath 'Registry::HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Session Manager').GetValue('PendingFileRenameOperations')
    [ordered]@{Languages=$list;Pending=$pending} | ConvertTo-Json -Depth 6 -Compress
}
function Run-Fixture([string]$File,[string[]]$Arguments) {
    $process=Start-Process -FilePath $File -ArgumentList $Arguments -WindowStyle Hidden -Wait -PassThru
    return $process.ExitCode
}
$script:checks=0
function Check([bool]$Condition,[string]$Name) {
    $script:checks++
    if(-not $Condition) {throw "Fixture failed: $Name"}
}
$before=Read-LiveState
New-Item -ItemType Directory -Path $fixture | Out-Null
[ordered]@{AppId=$appId;Mutex=$mutexName;ArpPath=$arp} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $fixture 'identity.json') -Encoding utf8
$sentinelSource=Join-Path $fixture 'sentinel.dat'
'This file belongs only to the native uninstall route fixture.' | Set-Content -LiteralPath $sentinelSource -Encoding ascii
$sentinelHash=(Get-FileHash -LiteralPath $sentinelSource -Algorithm SHA256).Hash
$fixtureSource=Join-Path $fixture 'Uninstall-Route-Fixture.iss'
@'
[Setup]
AppId={#FixtureAppId}
AppName=OpenTPM native uninstall route fixture
AppVersion=1
DefaultDirName={#FixtureRoot}\app
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableWelcomePage=yes
DisableReadyPage=yes
CloseApplications=no
RestartApplications=no
RestartIfNeededByRun=no
OutputDir={#FixtureRoot}
OutputBaseFilename=Uninstall-Route-Fixture
[Files]
Source: "{#FixtureRoot}\sentinel.dat"; DestDir: "{app}"; Flags: ignoreversion
[Code]
#include RouteSource
'@ | Set-Content -LiteralPath $fixtureSource -Encoding utf8
& $InnoCompiler "/DFixtureRoot=$fixture" "/DFixtureAppId=$appId" "/DRemovalWizardMutex=$mutexName" "/DRouteSource=$route" $fixtureSource | Out-File -LiteralPath (Join-Path $fixture 'compile.log') -Encoding utf8
if($LASTEXITCODE -ne 0) {throw 'Native route fixture compilation failed.'}
$setup=Join-Path $fixture 'Uninstall-Route-Fixture.exe'
$exit=Run-Fixture $setup @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $fixture 'install.log')+'"'))
$app=Join-Path $fixture 'app'
$sentinel=Join-Path $app 'sentinel.dat'
Check ($exit -eq 0) 'isolated installation succeeds'
Check (Test-Path -LiteralPath $arp) 'only unique fixture Add/Remove entry exists'
Check ((Get-FileHash -LiteralPath $sentinel -Algorithm SHA256).Hash -ceq $sentinelHash) 'fixture sentinel installed'
$native=Join-Path $app 'unins000.exe'
$outcomes=@()
foreach($scenario in @('direct-native','flag-without-mutex')) {
    $arguments=@('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $fixture ($scenario+'.log'))+'"'))
    if($scenario -eq 'flag-without-mutex') {$arguments+='/OpenTPMWrapper=1'}
    $exit=Run-Fixture $native $arguments
    Check ($exit -ne 0) "$scenario reports refusal"
    Check ((Get-FileHash -LiteralPath $sentinel -Algorithm SHA256).Hash -ceq $sentinelHash) "$scenario preserves files"
    Check (Test-Path -LiteralPath $arp) "$scenario preserves fixture registration"
    Check ((Get-Content -LiteralPath (Join-Path $fixture ($scenario+'.log')) -Raw) -match 'UNINSTALL_REQUIRES_WRAPPER') "$scenario reaches production guard"
    $outcomes += [ordered]@{Scenario=$scenario;ExitCode=$exit;Blocked=$true}
}
$created=$false
$mutex=[Threading.Mutex]::new($true,$mutexName,[ref]$created)
try {
    Check $created 'only this test owns its unique wrapper mutex'
    $exit=Run-Fixture $native @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $fixture 'mutex-without-flag.log')+'"'))
    Check ($exit -ne 0) 'mutex without routing parameter is refused'
    Check ((Get-FileHash -LiteralPath $sentinel -Algorithm SHA256).Hash -ceq $sentinelHash) 'mutex alone does not remove files'
    Check (Test-Path -LiteralPath $arp) 'mutex alone preserves fixture registration'
    Check ((Get-Content -LiteralPath (Join-Path $fixture 'mutex-without-flag.log') -Raw) -match 'UNINSTALL_REQUIRES_WRAPPER') 'mutex alone reaches production guard'
    $outcomes += [ordered]@{Scenario='mutex-without-flag';ExitCode=$exit;Blocked=$true}
    $exit=Run-Fixture $native @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/OpenTPMWrapper=1',('/LOG="'+(Join-Path $fixture 'wrapper-route.log')+'"'))
    Check ($exit -eq 0) 'wrapper parameter and live mutex allow native removal'
    Check (-not (Test-Path -LiteralPath $app)) 'authorized fixture native removal deletes only fixture app'
    Check (-not (Test-Path -LiteralPath $arp)) 'authorized fixture native removal deletes own Add/Remove entry'
    $outcomes += [ordered]@{Scenario='wrapper-route';ExitCode=$exit;Blocked=$false}
} finally {
    if($created) {$mutex.ReleaseMutex()}
    $mutex.Dispose()
}
Check ((Read-LiveState) -ceq $before) 'real input method list and pending reboot operations preserved'
$result=[ordered]@{
    Checks=$script:checks;Failures=0;Scenarios=$outcomes;
    ProductionRouteModuleUsed=$true;SourceSHA256=(Get-FileHash -LiteralPath $route -Algorithm SHA256).Hash;
    FixtureAppId=$appId;FixtureMutex=$mutexName;RealInputMethodListUnchanged=$true;PendingRebootQueueUnchanged=$true;
    ActualProductionInstallExecuted=$false;ActualProductionUninstallExecuted=$false
}
$result | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $fixture 'results.json') -Encoding utf8
$result | ConvertTo-Json -Depth 6
