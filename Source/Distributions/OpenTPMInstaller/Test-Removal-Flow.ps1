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
$source=Join-Path $PSScriptRoot 'OpenTPM-Remove.iss'
$production=Get-Content -LiteralPath $source -Raw -Encoding utf8
$block=[regex]::Match($production,'(?s)function CompletionText\(.*?(?=function DataChoice:)').Value
if(-not $block -or $block -notmatch '/remove-user-input') {throw 'Removal flow source could not be located.'}
# Keep the production state machine; replace only the external I/O endpoints.
$block=$block -replace '\bPrepareToInstall\(', 'ExercisePrepare('
$block=$block -replace '\bGetCustomSetupExitCode:', 'RemovalFlowExitCode:'
$block=$block -replace '\bExecAsOriginalUser\(', 'MockUserExec('
$block=$block -replace '\bShellExec\(', 'MockShellExec('
$block=$block -replace '\bExec\(', 'MockExec('
$block=$block -replace '\bExecAndCaptureOutput\(', 'MockCapture('
$block=$block -replace '\bFileExists\(', 'MockFileExists('
function Read-LiveState {
    $languages=Get-WinUserLanguageList
    $list=@(foreach($language in $languages) {
        [ordered]@{Tag=$language.LanguageTag;Tips=@($language.InputMethodTips)}
    })
    $pending=(Get-Item -LiteralPath 'Registry::HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Session Manager').GetValue('PendingFileRenameOperations')
    [ordered]@{Languages=$list;Pending=$pending} | ConvertTo-Json -Depth 6 -Compress
}
$before=Read-LiveState
New-Item -ItemType Directory -Path $fixture | Out-Null
$prefix=@'
[Setup]
AppId=OpenTPM-Removal-Flow-Fixture
AppName=OpenTPM removal flow fixture
AppVersion=1
DefaultDirName={#FixtureRoot}\unused
CreateAppDir=no
Uninstallable=no
CreateUninstallRegKey=no
PrivilegesRequired=lowest
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableWelcomePage=yes
DisableReadyPage=yes
CloseApplications=no
RestartApplications=no
RestartIfNeededByRun=no
OutputDir={#FixtureRoot}
OutputBaseFilename=Removal-Flow-Fixture
[Code]
var
  RemoveData: TNewCheckBox;
  PersonalCleanupPending, UserInputCleanupPending, PersonalCleanupPrepared, PersonalCleanupStaged, RemovalBusy, RemovalFinished: Boolean;
  RemovalExitCode, PersonalCleanupCode: Integer;
  RemovalItem, StatusItem: String;
  Calls, Scenario: String;
  NativeAvailable, ValidateLaunch, NativeLaunch, UserLaunch, PersonalLaunch, UserRaises: Boolean;
  ValidateCode, NativeCode, StatusCode, UserCode, PersonalCode, PrepareCode: Integer;
  NativeCalls, UserCalls, PersonalCalls, PrepareCalls, CancelCalls, Checks, Scenarios: Integer;

procedure Check(Condition: Boolean; const Name: String);
begin
  Checks := Checks + 1;
  if not Condition then RaiseException(Scenario + ': ' + Name);
end;

procedure Reset(const Name: String; DeleteData: Boolean);
begin
  Scenario := Name;
  Scenarios := Scenarios + 1;
  Calls := '';
  PersonalCleanupPending := False;
  PersonalCleanupPrepared := False;
  PersonalCleanupStaged := False;
  PersonalCleanupCode := 0;
  UserInputCleanupPending := False;
  RemovalBusy := False;
  RemovalFinished := False;
  RemovalExitCode := 0;
  RemovalItem := '';
  StatusItem := '';
  RemoveData.Checked := DeleteData;
  NativeAvailable := True;
  ValidateLaunch := True;
  NativeLaunch := True;
  UserLaunch := True;
  PersonalLaunch := True;
  UserRaises := False;
  ValidateCode := 0;
  NativeCode := 0;
  StatusCode := 0;
  UserCode := 0;
  PersonalCode := 0;
  PrepareCode := 0;
  NativeCalls := 0;
  UserCalls := 0;
  PersonalCalls := 0;
  PrepareCalls := 0;
  CancelCalls := 0;
end;

function InstallRoot: String;
begin
  Result := '{#FixtureRoot}\mock-app';
end;

function UserRemovalHelper: String;
begin
  Result := '{#FixtureRoot}\mock-helper.exe';
end;

function MockFileExists(const Path: String): Boolean;
begin
  Check(Path = InstallRoot + '\unins000.exe', 'only expected native file is checked');
  Result := NativeAvailable;
end;

function MockExec(const Filename, Params, WorkingDir: String; ShowCmd: Integer;
  Wait: TExecWait; var Code: Integer): Boolean;
begin
  Check(Filename = UserRemovalHelper, 'machine helper remains fixed');
  if Pos('/validate-removal ', Params) = 1 then begin
    Calls := Calls + 'validate;';
    Code := ValidateCode;
    Result := ValidateLaunch;
  end else if Pos('/removal-status ', Params) = 1 then begin
    Calls := Calls + 'status;';
    Code := StatusCode;
    Result := True;
  end else begin
    RaiseException('Unexpected machine command: ' + Params);
    Result := False;
  end;
end;

function MockCapture(const Filename, Params, WorkingDir: String; ShowCmd: Integer;
  Wait: TExecWait; var Code: Integer; var Output: TExecOutput): Boolean;
begin
  Result := MockExec(Filename, Params, WorkingDir, ShowCmd, Wait, Code);
  if StatusItem <> '' then begin
    SetArrayLength(Output.StdOut, 1);
    Output.StdOut[0] := StatusItem;
  end;
end;

function MockShellExec(const Verb, Filename, Params, WorkingDir: String; ShowCmd: Integer;
  Wait: TExecWait; var Code: Integer): Boolean;
begin
  Check((Verb = 'runas') and (Filename = InstallRoot + '\unins000.exe'), 'native uses expected elevation boundary');
  Check(Pos('/OpenTPMWrapper=1', Params) > 0, 'wrapper routing parameter passed');
  NativeCalls := NativeCalls + 1;
  Calls := Calls + 'native;';
  Code := NativeCode;
  Result := NativeLaunch;
end;

function MockUserExec(const Filename, Params, WorkingDir: String; ShowCmd: Integer;
  Wait: TExecWait; var Code: Integer): Boolean;
begin
  Check(Filename = UserRemovalHelper, 'user helper remains fixed');
  if Params = '/cancel-personal' then begin
    Calls := Calls + 'cancel;';
    CancelCalls := CancelCalls + 1;
    Code := 0;
    Result := True;
  end else if Params = '/prepare-personal' then begin
    Calls := Calls + 'prepare;';
    PrepareCalls := PrepareCalls + 1;
    Code := PrepareCode;
    Result := True;
  end else if Params = '/remove-user-input' then begin
    Calls := Calls + 'user;';
    UserCalls := UserCalls + 1;
    if UserRaises then RaiseException('Injected original-user launch exception');
    Code := UserCode;
    Result := UserLaunch;
  end else if Params = '/remove-personal' then begin
    Calls := Calls + 'personal;';
    PersonalCalls := PersonalCalls + 1;
    Code := PersonalCode;
    Result := PersonalLaunch;
  end else begin
    RaiseException('Unexpected user command: ' + Params);
    Result := False;
  end;
end;
'@
$tests=@'
procedure RunAll;
var
  Error: String;
  Restart: Boolean;
begin
  Reset('keep-data', False);
  Restart := True;
  Error := ExercisePrepare(Restart);
  Check(Error = '', 'successful result');
  Check(Calls = 'validate;native;status;user;', 'user cleanup always runs, personal data untouched');
  Check(RemovalFinished and not UserInputCleanupPending, 'both removal stages complete');
  Check((RemovalFlowExitCode = 0) and not Restart and not RemovalBusy, 'success and no forced restart');

  Reset('delete-data', True);
  Error := ExercisePrepare(Restart);
  Check(Error = '', 'successful result');
  Check(Calls = 'validate;prepare;native;status;user;personal;', 'retry is prepared before removal and data cleanup follows input revocation');

  Reset('missing-native', True);
  NativeAvailable := False;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and (Calls = '') and not RemovalFinished, 'no mutation without native journal');
  Check(not RemovalBusy, 'busy state released');

  Reset('failed-validation', True);
  ValidateCode := 1603;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and (Calls = 'validate;'), 'preflight failure has no user cleanup');
  Check((UserCalls = 0) and (PersonalCalls = 0) and not RemovalFinished, 'user data and enabled input preserved');

  Reset('validation-launch-failure', True);
  ValidateLaunch := False;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and (Calls = 'validate;') and not RemovalFinished, 'helper launch failure stops before native');

  Reset('uac-cancel', True);
  NativeLaunch := False;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and (Calls = 'validate;prepare;native;'), 'cancel does not revoke user input');
  Check((UserCalls = 0) and (PersonalCalls = 0) and not RemovalFinished, 'cancel does not remove personal data');

  Reset('native-failure', True);
  NativeCode := 1;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and (Calls = 'validate;prepare;native;'), 'native failure stops before cleanup');
  Check((UserCalls = 0) and (PersonalCalls = 0) and not RemovalFinished, 'native failure preserves account state');

  Reset('status-failure', True);
  StatusCode := 1603;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and (Calls = 'validate;prepare;native;status;'), 'failed readback prevents user cleanup');
  Check((UserCalls = 0) and not RemovalFinished, 'machine status is not falsely completed');

  Reset('user-retry', True);
  UserCode := 1603;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and RemovalFinished and UserInputCleanupPending, 'partial completion retained honestly');
  Check((PersonalCalls = 0) and (RemovalFlowExitCode = 1603), 'partial failure does not delete data or return success');
  Check(Pos(#26412#24115#34399, Error) > 0, 'partial error identifies account stage');
  NativeAvailable := False;
  UserCode := 0;
  Error := ExercisePrepare(Restart);
  Check(Error = '', 'retry succeeds after install root is gone');
  Check((NativeCalls = 1) and (UserCalls = 2) and (PersonalCalls = 1), 'retry does not rerun native');
  Check(Calls = 'validate;prepare;native;status;user;user;personal;', 'retry resumes at failed account stage');
  Error := ExercisePrepare(Restart);
  Check((Error = '') and (UserCalls = 2) and (PersonalCalls = 1), 'completed removal does not repeat mutations');

  Reset('user-launch-failure', False);
  UserLaunch := False;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and UserInputCleanupPending and (RemovalFlowExitCode = 1603), 'user process launch failure is incomplete');

  Reset('user-exception', True);
  UserRaises := True;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and UserInputCleanupPending and not RemovalBusy, 'original-user exception leaves retryable state');
  Check((PersonalCalls = 0) and (RemovalFlowExitCode = 1603), 'exception cannot reach data deletion');

  Reset('queued-restart', False);
  StatusCode := 3010;
  Error := ExercisePrepare(Restart);
  Check((Error = '') and (Calls = 'validate;native;status;user;'), 'pending DLL cleanup still revokes user input');
  Check((RemovalExitCode = 3010) and (RemovalFlowExitCode = 3010) and not Restart, '3010 retained without automatic reboot');
  Check(Pos(#37325#26032#21855#21205, CompletionText(RemovalExitCode)) > 0, 'completion explains pending restart');

  Reset('native-restart-code', False);
  NativeCode := 3010;
  Error := ExercisePrepare(Restart);
  Check((Error = '') and (Calls = 'validate;native;status;user;'), 'native restart verifies remaining entries before user stage');
  Check(RemovalFlowExitCode = 3010, 'native 3010 retained');

  Reset('other-file', True);
  StatusCode := 145;
  StatusItem := 'easy\custom.cin';
  Error := ExercisePrepare(Restart);
  Check((Error = '') and (Calls = 'validate;prepare;native;status;user;personal;'), 'foreign file allows selected account cleanup');
  Check((RemovalFlowExitCode = 145) and (Pos(StatusItem, CompletionText(RemovalExitCode)) > 0), 'foreign file is named');

  Reset('other-file-with-restart', False);
  NativeCode := 3010;
  StatusCode := 145;
  StatusItem := 'x86\custom.dat';
  Error := ExercisePrepare(Restart);
  Check((Error = '') and (RemovalFlowExitCode = 3010) and (RemovalItem = StatusItem), 'restart and remaining item are both reported');

  Reset('personal-failure', True);
  PersonalCode := 1603;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and PersonalCleanupPending and not UserInputCleanupPending, 'personal failure is incomplete and retryable');
  Check(RemovalFlowExitCode = 1603, 'personal failure reports incomplete choice');
  PersonalCode := 0;
  Error := ExercisePrepare(Restart);
  Check((Error = '') and not PersonalCleanupPending and (RemovalFlowExitCode = 0), 'personal failure can actually be retried');
  Check((NativeCalls = 1) and (PrepareCalls = 1) and (PersonalCalls = 2), 'retry does not rerun completed machine removal');

  Reset('personal-key-pending', True);
  PersonalCode := 4101;
  Error := ExercisePrepare(Restart);
  Check((Error = '') and PersonalCleanupPending and (RemovalFlowExitCode = 4101), 'remaining keys retain distinct pending status');
  Check((Length(PersonalCleanupText) > 0) and not Restart, 'key-pending explains original-user continuation without forced restart');
  Check(Pos(CompletionText(0), FinishedRemovalText) = 0, 'pending personal cleanup never includes overall success wording');

  Reset('legacy-migration-review', True);
  PersonalCode := 4103;
  Error := ExercisePrepare(Restart);
  Check((Pos('.o_tpm-migration-', Error) > 0) and (Pos('%LOCALAPPDATA%', Error) > 0), 'manual review explains where to look');
  Check(PersonalCleanupPending and (RemovalFlowExitCode = 1603), 'possible historical copy never reports complete');
  PersonalCode := 0;
  Error := ExercisePrepare(Restart);
  Check((Error = '') and not PersonalCleanupPending and (NativeCalls = 1), 'confirmed personal cleanup can be retried alone');

  Reset('personal-data-pending', True);
  PersonalCode := 3010;
  Error := ExercisePrepare(Restart);
  Check((Error = '') and PersonalCleanupPending and (RemovalFlowExitCode = 3010), 'verified data retry requires logon and is not complete');

  Reset('personal-prepare-failure', True);
  PrepareCode := 1603;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and not RemovalFinished and (NativeCalls = 0), 'no removal before retry tool and task are verified');
  Check((UserCalls = 0) and (PersonalCalls = 0), 'failed preparation cannot reach destructive cleanup');

  Reset('personal-partial-preparation', True);
  PrepareCode := 4102;
  Error := ExercisePrepare(Restart);
  Check((Error <> '') and PersonalCleanupStaged and not PersonalCleanupPrepared, 'incomplete preparation is tracked separately from verified readiness');
  Check(CancelPersonalPreparation and not PersonalCleanupStaged, 'partial preparation can be cancelled without deleting data');
  Check((CancelCalls = 1) and (PersonalCalls = 0) and (NativeCalls = 0), 'cancel only removes preparation');

  Reset('personal-change-choice-after-partial-preparation', True);
  PrepareCode := 4102;
  Error := ExercisePrepare(Restart);
  RemoveData.Checked := False;
  Error := ExercisePrepare(Restart);
  Check((Error = '') and (CancelCalls = 1) and not PersonalCleanupStaged, 'changing choice disarms incomplete preparation before program removal');
  Check((NativeCalls = 1) and (PersonalCalls = 0), 'keep-data choice never reaches personal deletion');

  if not SaveStringToFile('{#FixtureRoot}\results.json', '{"Checks":' + IntToStr(Checks) +
    ',"Scenarios":' + IntToStr(Scenarios) + ',"Failures":0,"ProductionFunctionBodiesUsed":true,' +
    '"ExternalIoMocked":true,"ActualProductionUninstallExecuted":false}', False) then
    RaiseException('Cannot save fixture results');
end;

procedure InitializeWizard;
begin
  RemoveData := TNewCheckBox.Create(WizardForm);
  RunAll;
end;
'@
$fixtureSource=Join-Path $fixture 'Removal-Flow-Fixture.iss'
($prefix + "`r`n" + $block + "`r`n" + $tests) | Set-Content -LiteralPath $fixtureSource -Encoding utf8
& $InnoCompiler "/DFixtureRoot=$fixture" $fixtureSource | Out-File -LiteralPath (Join-Path $fixture 'compile.log') -Encoding utf8
if($LASTEXITCODE -ne 0) {throw 'Removal flow fixture compilation failed.'}
$process=Start-Process -FilePath (Join-Path $fixture 'Removal-Flow-Fixture.exe') -ArgumentList @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $fixture 'run.log')+'"')) -WindowStyle Hidden -Wait -PassThru
if($process.ExitCode -ne 0) {throw "Removal flow fixture exited $($process.ExitCode)."}
$resultPath=Join-Path $fixture 'results.json'
if(-not (Test-Path -LiteralPath $resultPath)) {throw 'Fixture did not reach its final check.'}
if((Read-LiveState) -cne $before) {throw 'Real language list or pending reboot queue changed during fixture.'}
$result=Get-Content -LiteralPath $resultPath -Raw | ConvertFrom-Json
$result | Add-Member NoteProperty SourceSHA256 (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
$result | Add-Member NoteProperty RealInputMethodListUnchanged $true
$result | Add-Member NoteProperty PendingRebootQueueUnchanged $true
$result | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $resultPath -Encoding utf8
$result | ConvertTo-Json -Depth 5
