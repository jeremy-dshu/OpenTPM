[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$PackageRoot,
    [Parameter(Mandatory=$true)][string]$FixtureRoot,
    [Parameter(Mandatory=$true)][string]$InnoCompiler,
    [string]$ArtifactRoot
)
$ErrorActionPreference='Stop'
$sourceRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$versionMatch=Select-String -LiteralPath (Join-Path $sourceRoot 'Loaders\Windows-TSF\KeyKeyTSF\OpenTPMVersion.h') -Pattern '^#define OPENTPM_VERSION_TEXT "(\d+\.\d+\.\d+\.\d+)"$'
if(@($versionMatch).Count -ne 1) {throw 'Invalid canonical release version.'}
$releaseVersion=$versionMatch.Matches[0].Groups[1].Value
$fixture=[IO.Path]::GetFullPath($FixtureRoot)
if(-not $ArtifactRoot) {$ArtifactRoot=Join-Path $sourceRoot 'artifacts\OpenTPM\Installer-RC1-20261031'}
if(-not ([IO.Path]::GetFullPath($ArtifactRoot)).StartsWith((Join-Path $sourceRoot 'artifacts\OpenTPM\'),[StringComparison]::OrdinalIgnoreCase)) {throw 'Artifact root is outside OpenTPM build outputs.'}
$allowed=Join-Path ([IO.Path]::GetFullPath($ArtifactRoot)) 'Fixtures\'
if(-not $fixture.StartsWith($allowed,[StringComparison]::OrdinalIgnoreCase) -or (Test-Path -LiteralPath $fixture)) {
    throw 'Supply a new isolated fixture under the RC1 artifact Fixtures directory.'
}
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
New-Item -ItemType Directory -Path (Join-Path $fixture 'personal') -Force | Out-Null
$settings=Join-Path $fixture 'personal\settings.dat'
$profile=Join-Path $fixture 'personal\profile.dat'
$sentinel=Join-Path $fixture 'personal\custom-sound.wav'
$original=[Text.Encoding]::UTF8.GetBytes('Original personal settings')
[IO.File]::WriteAllBytes($settings,$original)
[IO.File]::WriteAllBytes($profile,$original)
[IO.File]::WriteAllBytes($sentinel,$original)
$hash=(Get-FileHash -LiteralPath $settings -Algorithm SHA256).Hash
$source=Join-Path $fixture 'external-source.cin'
[IO.File]::WriteAllText($source,"%ename fixture`n%cname fixture`n%selkey 1234567890`n%keyname begin`na A`n%keyname end`n%chardef begin`na A`n%chardef end`n",[Text.UTF8Encoding]::new($false))
$sourceHash=(Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
$helper=(Get-FileHash -LiteralPath (Join-Path $PackageRoot 'OpenTPMUserSetup.exe') -Algorithm SHA256).Hash
$upgradePlan=(Get-FileHash -LiteralPath (Join-Path $PackageRoot 'upgrade-files.txt') -Algorithm SHA256).Hash
& $InnoCompiler '/DRollbackFixture' "/DFixtureRoot=$fixture" "/DPackageRoot=$PackageRoot" "/DHelperSHA256=$helper" "/DUpgradePlanSHA256=$upgradePlan" "/DSetupOutput=$fixture" (Join-Path $PSScriptRoot 'OpenTPM-Setup.iss')
if($LASTEXITCODE -ne 0) {throw 'Isolated installer compilation failed.'}
$setup=Join-Path $fixture 'OpenTPM-Setup-Rollback-Fixture.exe'
$app=Join-Path $fixture 'app'
$results=@()
foreach($stage in @('after-files','after-personal','after-x86','after-x64','after-activation','after-icons','after-registry')) {
    $log=Join-Path $fixture ($stage+'.log')
    $exit=Run-Fixture $setup @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/DIR="'+$app+'"'),('/LOG="'+$log+'"'),('/FailAt='+$stage))
    Check ($exit -ne 0) "$stage reports failure"
    Check ((Get-Content -LiteralPath $log -Raw) -match ('FIXTURE_FAILURE='+[regex]::Escape($stage))) "$stage reached the intended injection point"
    Check (-not (Test-Path -LiteralPath $app)) "$stage rolls back native files and directories"
    foreach($path in @($settings,$profile,$sentinel)) {
        Check ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -eq $hash) "$stage preserves personal bytes"
    }
    Check (-not (Test-Path -LiteralPath (Join-Path $fixture 'menu\OpenTPM'))) "$stage rolls back shortcuts"
    Check (-not (Test-Path -LiteralPath $machineFixture)) "$stage rolls back isolated registration"
    Check (-not (Test-Path -LiteralPath $arpFixture)) "$stage rolls back native Add/Remove entry"
    Check ((Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -eq $sourceHash) "$stage preserves original CIN"
    Check ((Read-LiveState) -ceq $liveBefore) "$stage leaves real TSF and pending reboot operations untouched"
    $results += [ordered]@{Stage=$stage;ExitCode=$exit;Rollback=$true}
}
foreach($mask in @(0,1,2,3,4,7)) {
    if($mask -eq 0) {
        foreach($dir in @('x86','x64','cnscj','effect','licenses','easy','easy\LICENSES','easy\upstream')) {
            [IO.Directory]::CreateDirectory((Join-Path $app $dir)) | Out-Null
        }
        Check (@(Get-ChildItem -LiteralPath $app -Directory).Count -eq 6) 'reinstall begins with all six legacy directories'
    }
    $components='core'
    if($mask -band 1) {$components+=',easy'}
    if($mask -band 2) {$components+=',cangjie'}
    if($mask -band 4) {$components+=',generic'}
    $log=Join-Path $fixture ('success-'+$mask+'.log')
    $arguments=@('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/DIR="'+$app+'"'),('/LOG="'+$log+'"'),('/Components='+$components),('/TestCin="'+$source+'"'))
    if($mask -eq 7) { $arguments += '/LegacyReview=1' }
    $exit=Run-Fixture $setup $arguments
    Check ($exit -eq 0) "mask $mask successful install"
    $warned=(Get-Content -LiteralPath $log -Raw).Contains('Possible legacy migration copy requires manual review.')
    Check ($warned -eq ($mask -eq 7)) "mask $mask warns only for a possible old migration and allows installation"
    if($mask -eq 7) {
        foreach($name in @('x86\KeyKeyTSF.dll','x64\KeyKeyTSF.dll','OpenTPMUserSetup.exe','OpenTPM-Uninstall.exe','OpenTPM-InputMethods.exe')) {
            Check ((Get-FileHash -LiteralPath (Join-Path $app $name)).Hash -eq
                (Get-FileHash -LiteralPath (Join-Path $PackageRoot $name)).Hash) "$name matches release payload"
        }
        $foreign=Join-Path $app 'x64\保留.cin'
        [IO.File]::WriteAllBytes($foreign,$original)
    }
    Check ((Get-Content -LiteralPath (Join-Path $app 'installation.ini') -Raw) -match "(?m)^Methods=$mask\s*$") "mask $mask manifest"
    Check (Test-Path -LiteralPath (Join-Path $fixture 'menu\OpenTPM\由檔案更新.cin.lnk')) "mask $mask updater shortcut"
    Check (-not (Test-Path -LiteralPath (Join-Path $fixture 'menu\OpenTPM\解除安裝 OpenTPM.lnk'))) "mask $mask omits standalone uninstall shortcut"
    Check (Test-Path -LiteralPath (Join-Path $fixture 'menu\OpenTPM\新增／移除輸入法.lnk')) "mask $mask method manager shortcut"
    Check (Test-Path -LiteralPath $arpFixture) "mask $mask native uninstall journal"
    $arp=Get-ItemProperty -LiteralPath $arpFixture
    Check ($arp.DisplayVersion -ceq $releaseVersion) "mask $mask installed version is $releaseVersion"
    Check ((Get-Content -LiteralPath (Join-Path $app 'installation.ini') -Raw) -match ('(?m)^Version='+[regex]::Escape($releaseVersion)+'\s*$')) "mask $mask installed manifest version is $releaseVersion"
    $launchCommand='"'+(Join-Path $app 'OpenTPMUserSetup.exe')+'" /launch-user-removal "'+$app+'"'
    Check ($arp.UninstallString -ceq $launchCommand) "mask $mask Windows uninstall entry uses the desktop launch helper"
    Check ($null -eq $arp.QuietUninstallString) "mask $mask interactive removal has no quiet uninstall entry"
    $exit=Run-Fixture (Join-Path $app 'unins000.exe') @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART')
    Check ($exit -eq 0) "mask $mask successful fixture uninstall"
    if ($mask -eq 7) {
        Check ((Get-FileHash -LiteralPath $foreign).Hash -eq $hash) 'uninstall preserves an unowned file in the install directory'
        $left=@(Get-ChildItem -LiteralPath $app -Recurse -Force)
        Check ($left.Count -eq 2 -and $left.FullName -contains (Join-Path $app 'x64') -and $left.FullName -contains $foreign) 'only unowned file and its parent remain'
    } else {
        Check (-not (Test-Path -LiteralPath $app)) "mask $mask program removed including any adopted empty directories"
    }
    Check ((Get-FileHash -LiteralPath $sentinel -Algorithm SHA256).Hash -eq $hash) "mask $mask user data retained"
    Check (-not (Test-Path -LiteralPath $machineFixture)) "mask $mask isolated registration removed"
    Check (-not (Test-Path -LiteralPath $arpFixture)) "mask $mask Add/Remove entry removed"
    Check ((Read-LiveState) -ceq $liveBefore) "mask $mask real TSF untouched"
    $results += [ordered]@{Mask=$mask;InstallAndRemove=$true}
}
[ordered]@{Checks=$script:checks;Failures=0;Scenarios=$results;RealTsfUnchanged=$true;
    ActualProductionInstallExecuted=$false;ActualProductionUninstallExecuted=$false} |
    ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $fixture 'results.json') -Encoding utf8
Write-Output "Inno installer fixture: checks=$script:checks failures=0"
