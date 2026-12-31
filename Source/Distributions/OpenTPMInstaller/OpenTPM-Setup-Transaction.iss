#ifndef UiPreview
var
  TransactionId: String;
  UserPrepared, AdminPrepared, RegistrationAttempted, InstallCommitted, ParticipantsComplete: Boolean;
  RollbackError: String;
  ForcedInstallCancellation: Boolean;
  LastAdminCode, LastUserCode: Integer;
  LastAdminItem: String;
#ifdef RollbackFixture
  FixtureHadSettings, FixtureHadProfile: Boolean;
  FixtureSettings, FixtureProfile: AnsiString;
#endif
#endif

#ifndef UiPreview
function HelperPath: String; forward;
#endif
#include "OpenTPM-Upgrade.iss"

#ifndef UiPreview
#include "OpenTPM-Uninstall-Route.iss"
#endif

function MenuFolder(Param: String): String;
begin
#ifdef UpgradeFixtureNonce
  Result := '{#FixtureRoot}\menu\' + StartMenuPage.Values[0];
#else
#ifdef RollbackFixture
  Result := '{#FixtureRoot}\menu\OpenTPM';
#else
  Result := ExpandConstant('{commonprograms}\') + StartMenuPage.Values[0];
#endif
#endif
end;

function Methods: Integer;
begin
  Result := 0;
  if WizardIsComponentSelected('easy') then Result := Result or 1;
  if WizardIsComponentSelected('cangjie') then Result := Result or 2;
  if WizardIsComponentSelected('generic') then Result := Result or 4;
end;

#ifndef UiPreview
procedure CancelButtonClick(CurPageID: Integer; var Cancel, Confirm: Boolean);
begin
  if ForcedInstallCancellation then begin
    Cancel := True;
    Confirm := False;
  end;
end;

procedure StopFailedInstallation;
begin
  { Ask the native installation loop to cancel. Script exceptions in entry
    callbacks can be displayed and ignored; native cancellation unwinds its log. }
  ForcedInstallCancellation := True;
  WizardForm.Show;
  WizardForm.Enabled := True;
  WizardForm.CancelButton.Visible := True;
  WizardForm.CancelButton.Enabled := True;
  WizardForm.Close;
  Log('INSTALL_NATIVE_CANCELLATION_REQUESTED');
end;

function InitializeSetup: Boolean;
var
  I: Integer;
begin
  Result := True;
  for I := 1 to ParamCount do
    if (CompareText(ParamStr(I), '/NOCANCEL') = 0) or
       (CompareText(Copy(ParamStr(I), 1, 8), '/LOADINF') = 0) then Result := False;
#ifndef RollbackFixture
  if not IsDotNetInstalled(net48, 0) then begin
    MsgBox('由檔案更新.cin 工具需要 .NET Framework 4.8。請先安裝後再執行。', mbError, MB_OK);
    Result := False;
  end;
#endif
end;

function HelperPath: String;
begin
  Result := ExpandConstant('{tmp}\OpenTPM-User-Transaction.exe');
end;

procedure ExtractTransactionFiles;
begin
  ExtractTemporaryFile('OpenTPM-User-Transaction.exe');
  if CompareText(GetSHA256OfFile(HelperPath), '{#HelperSHA256}') <> 0 then
    RaiseException('安裝工具驗證失敗。');
  ExtractTemporaryFile('OpenTPM-Rollback-x86.dll');
  ExtractTemporaryFile('OpenTPM-Rollback-x64.dll');
end;

#ifdef RollbackFixture
function FixtureUserCommand(const Command: String): Boolean;
var
  Settings, Profile: String;
begin
  Log('FIXTURE_USER_COMMAND=' + Command);
  Settings := '{#FixtureRoot}\personal\settings.dat';
  Profile := '{#FixtureRoot}\personal\profile.dat';
  Result := True;
  if Pos('/prepare ', Command) = 1 then begin
    FixtureHadSettings := FileExists(Settings);
    FixtureHadProfile := FileExists(Profile);
    if FixtureHadSettings then Result := LoadStringFromFile(Settings, FixtureSettings);
    if FixtureHadProfile then Result := Result and LoadStringFromFile(Profile, FixtureProfile);
    Result := Result and ForceDirectories(ExtractFileDir(Settings)) and
      SaveStringToFile(Settings, 'new-selection', False);
  end else if Pos('/activate ', Command) = 1 then
    Result := SaveStringToFile(Profile, 'new-enabled-profiles', False)
  else if Pos('/rollback ', Command) = 1 then begin
    if FixtureHadSettings then Result := SaveStringToFile(Settings, FixtureSettings, False)
    else if FileExists(Settings) then Result := DeleteFile(Settings);
    if FixtureHadProfile then Result := Result and SaveStringToFile(Profile, FixtureProfile, False)
    else if FileExists(Profile) then Result := Result and DeleteFile(Profile);
  end;
end;

procedure InjectFailure(const Stage: String);
begin
  if ExpandConstant('{param:FailAt|}') = Stage then begin
    Log('FIXTURE_FAILURE=' + Stage);
    RaiseException('Isolated test failure at ' + Stage);
  end;
end;
#endif

function UserCommand(const Command: String): Boolean;
#ifndef RollbackFixture
var
  Code: Integer;
#endif
begin
  LastUserCode := -1;
#ifdef RollbackFixture
  if (Command = '/preflight-user') and (ExpandConstant('{param:LegacyReview|0}') = '1') then begin
    LastUserCode := 4103;
    Result := False;
    Exit;
  end;
  Result := FixtureUserCommand(Command);
#else
  Code := -1;
  try
    if ExecAsOriginalUser(HelperPath, Command, ExpandConstant('{tmp}'),
      SW_HIDE, ewWaitUntilTerminated, Code) then LastUserCode := Code;
    Result := LastUserCode = 0;
  except
    Result := False;
  end;
  Log('USER_TRANSACTION exit=' + IntToStr(Code));
#endif
end;

function AdminCommand(const Command: String): Boolean;
#ifndef RollbackFixture
var
  Code, I: Integer;
  Output: TExecOutput;
#endif
begin
  LastAdminCode := 0;
  LastAdminItem := '';
#ifdef RollbackFixture
  Log('FIXTURE_ADMIN_COMMAND=' + Command);
  Result := True;
  if Command = '/verify-absent' then
    Result := not RegKeyExists(HKCU, 'Software\OpenTPM\InstallerRollbackFixture111\Machine32') and
      not RegKeyExists(HKCU, 'Software\OpenTPM\InstallerRollbackFixture111\Machine64');
  if Result then RegDeleteKeyIfEmpty(HKCU, 'Software\OpenTPM\InstallerRollbackFixture111');
#else
  Code := -1;
  Result := ExecAndCaptureOutput(HelperPath, Command, ExpandConstant('{tmp}'),
    SW_HIDE, ewWaitUntilTerminated, Code, Output) and (Code = 0);
  LastAdminCode := Code;
  if GetArrayLength(Output.StdOut) > 0 then begin
    LastAdminItem := Output.StdOut[0];
    Log('MACHINE_TRANSACTION item=' + LastAdminItem);
  end;
  for I := 0 to GetArrayLength(Output.StdErr) - 1 do Log(Output.StdErr[I]);
  Log('MACHINE_TRANSACTION exit=' + IntToStr(Code));
#endif
end;

function RegistrationCommand(Is64, Remove, Temporary: Boolean): Boolean;
var
  Architecture: String;
#ifdef RollbackFixture
  Key: String;
#else
  ProgramName, DllName, Arguments: String;
  Code: Integer;
#endif
begin
  if Is64 then Architecture := 'x64' else Architecture := 'x86';
#ifdef RollbackFixture
  Log('FIXTURE_REGISTRATION arch=' + Architecture + ' remove=' + IntToStr(Ord(Remove)));
  if Is64 then Key := 'Software\OpenTPM\InstallerRollbackFixture111\Machine64'
  else Key := 'Software\OpenTPM\InstallerRollbackFixture111\Machine32';
  if Remove then begin
    Result := not RegKeyExists(HKCU, Key) or RegDeleteKeyIncludingSubkeys(HKCU, Key);
  end else Result := RegWriteStringValue(HKCU, Key, 'Path', ExpandConstant('{app}\') + Architecture);
#else
  if Is64 then ProgramName := ExpandConstant('{sys}\regsvr32.exe')
  else ProgramName := ExpandConstant('{syswow64}\regsvr32.exe');
  if Temporary then DllName := ExpandConstant('{tmp}\OpenTPM-Rollback-') + Architecture + '.dll'
  else DllName := ExpandConstant('{app}\') + Architecture + '\KeyKeyTSF.dll';
  Arguments := '/s ';
  if Remove then Arguments := Arguments + '/u ';
  Arguments := Arguments + '"' + DllName + '"';
  Code := -1;
  Result := Exec(ProgramName, Arguments, ExtractFileDir(DllName), SW_HIDE,
    ewWaitUntilTerminated, Code) and (Code = 0);
  Log('REGISTRATION arch=' + Architecture + ' remove=' + IntToStr(Ord(Remove)) + ' exit=' + IntToStr(Code));
#endif
end;

function RollbackParticipants: Boolean;
var
  Ignored: Boolean;
begin
  RollbackError := '';
  if RegistrationAttempted then begin
    { API failure can leave a partial write: undo both views, then read them back. }
    Ignored := RegistrationCommand(True, True, True);
    Ignored := RegistrationCommand(False, True, True);
    if AdminCommand('/verify-absent') then RegistrationAttempted := False
    else RollbackError := '輸入法註冊的回復未完成。';
  end;
  { Restore personal TSF preferences after machine unregistration, because the
    unregister API can itself edit the elevated account's personal TIP key. }
  if UserPrepared then begin
    if UserCommand('/rollback ' + TransactionId) then UserPrepared := False
    else RollbackError := RollbackError + '個人設定的回復未完成；已保留復原紀錄。';
  end;
  if AdminPrepared then begin
    if AdminCommand('/rollback-admin ' + TransactionId) then AdminPrepared := False
    else RollbackError := RollbackError + '管理員帳號的輸入法偏好回復未完成。';
  end;
  Result := RollbackError = '';
  if Result then Log('INSTALL_ROLLBACK_COMPLETE')
  else Log('INSTALL_ROLLBACK_INCOMPLETE: ' + RollbackError);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  NeedsRestart := False;
  ExtractTransactionFiles;
#ifdef UpgradeResumePackage
  if not UpgradeMode or
     (GetIniString('OpenTPM', 'Version', '', AddBackslash(UpgradeDirectory) + 'installation.ini') <>
      ExpandConstant('{param:ResumeFrom|}')) then begin
    Result := '原本準備更新的 OpenTPM 版本已變更或已移除，本次續辦已停止。';
    Exit;
  end;
#endif
  if UpgradeMode then begin
    Result := PrepareUpgrade(NeedsRestart);
    Exit;
  end;
  if not AdminCommand('/preflight "' + ExpandConstant('{app}') + '"') then begin
    case LastAdminCode of
      1638: Result := 'Windows 仍登錄了 OpenTPM。請先到「設定」的「已安裝的應用程式」解除安裝舊版。';
      3010: Result := 'Windows 已安排在重新啟動時處理此安裝位置。請儲存工作、重新啟動 Windows，再執行安裝。';
      145: Result := '安裝位置仍有下列項目。請確認內容並移至其他位置，再執行安裝。' + #13#10 +
        AddBackslash(ExpandConstant('{app}')) + LastAdminItem;
    else
      Result := '無法確認安裝位置或輸入法登錄狀態。請確認所選位置是 64 位元 Program Files 下受保護的單層資料夾，並查看安裝紀錄。';
    end;
    Exit;
  end;
  if not AdminCommand('/check-menu "' + MenuFolder('') + '"') then begin
    Result := '開始功能表資料夾已有項目，或權限與路徑不符合要求。請選擇尚未使用的單層資料夾名稱。';
    Exit;
  end;
  if not UserCommand('/preflight-user') then begin
    if LastUserCode = 4103 then begin
      SuppressibleMsgBox('在原登入帳號的 %LOCALAPPDATA% 發現名稱符合舊版遷移格式的資料夾（.o_tpm-migration- 加上 32 個十六進位字元）。其中可能有詞庫與金鑰副本。安裝會繼續，請另行確認該資料夾的來源與內容。', mbInformation, MB_OK, IDOK);
      Log('Possible legacy migration copy requires manual review.');
    end else begin
      Result := '無法使用原登入帳戶準備個人資料，或尚有前次安裝復原紀錄。請從一般桌面啟動安裝程式。';
      Exit;
    end;
  end;
  if WizardIsComponentSelected('generic') and
     not UserCommand('/validate-cin "' + GenericCinPage.Values[0] + '"') then begin
    Result := '通用輸入的 .cin 未通過安全與格式檢查。請選擇可讀取的 UTF-8 一般檔案；原檔未修改。';
    Exit;
  end;
  TransactionId := Uppercase(Copy(GetSHA256OfString(GetDateTimeString('yyyymmddhhnnss', #0, #0) +
    ExpandConstant('{tmp}') + ExpandConstant('{srcexe}')), 1, 32));
end;

procedure InstallParticipants;
var
  Source, Failure: String;
  Restored: Boolean;
begin
  if UpgradeMode then begin
    try
      if not SetIniInt('OpenTPM', 'Methods', UpgradeMethods, ExpandConstant('{app}\installation.ini')) then
        RaiseException('無法保留舊版的安裝選項。');
#ifdef RollbackFixture
      InjectFailure('upgrade-after-files');
#endif
      if not AdminCommand('/verify-registration "' + ExpandConstant('{app}') + '" ' + IntToStr(UpgradeMethods)) then
        RaiseException('升級後的既有輸入法註冊核對失敗。');
#ifdef RollbackFixture
      InjectFailure('upgrade-before-commit');
#endif
      ParticipantsComplete := True;
      Log('UPGRADE_PARTICIPANTS_PRECOMMIT_COMPLETE');
    except
      UpgradeExitCode := 1603;
      Log('UPGRADE_PRECOMMIT_FAILED: ' + GetExceptionMessage);
      SuppressibleMsgBox(GetExceptionMessage + #13#10 + '本次升級將撤回並恢復舊版本。', mbError, MB_OK, IDOK);
      StopFailedInstallation;
    end;
    Exit;
  end;
  try
    if not SetIniInt('OpenTPM', 'Methods', Methods, ExpandConstant('{app}\installation.ini')) then
      RaiseException('無法記錄已安裝的輸入方式。');
#ifdef RollbackFixture
    InjectFailure('after-files');
#endif
    Source := '-';
    if WizardIsComponentSelected('generic') then Source := GenericCinPage.Values[0];
    UserPrepared := True;
    if not UserCommand('/prepare ' + TransactionId + ' ' + IntToStr(Methods) + ' "' + Source + '"') then
      RaiseException('無法準備個人設定或匯入通用輸入表格。');
    AdminPrepared := True;
    if not AdminCommand('/prepare-admin ' + TransactionId) then RaiseException('無法保存管理員帳號的輸入法偏好。');
#ifdef RollbackFixture
    InjectFailure('after-personal');
#endif
    RegistrationAttempted := True;
    if not RegistrationCommand(False, False, False) then RaiseException('32 位元輸入法註冊失敗。');
#ifdef RollbackFixture
    InjectFailure('after-x86');
#endif
    if not RegistrationCommand(True, False, False) then RaiseException('64 位元輸入法註冊失敗。');
#ifdef RollbackFixture
    InjectFailure('after-x64');
#endif
    if not UserCommand('/activate ' + TransactionId + ' ' + IntToStr(Methods) + ' "' + ExpandConstant('{app}') + '"') then
      RaiseException('無法啟用所選的 Windows 輸入方式。');
#ifdef RollbackFixture
    InjectFailure('after-activation');
#endif
    if not AdminCommand('/verify-registration "' + ExpandConstant('{app}') + '" ' + IntToStr(Methods)) then
      RaiseException('安裝後的輸入法註冊核對失敗。');
    ParticipantsComplete := True;
    Log('INSTALL_PARTICIPANTS_PRECOMMIT_COMPLETE');
  except
    Failure := GetExceptionMessage;
    Restored := RollbackParticipants;
    if Restored then Failure := Failure + #13#10 + '本次設定與註冊已回復；程式檔案將由安裝程式撤回。'
    else Failure := Failure + #13#10 + RollbackError;
    SuppressibleMsgBox(Failure, mbError, MB_OK, IDOK);
    StopFailedInstallation;
  end;
end;

procedure FinishShortcutStage;
begin
#ifdef RollbackFixture
  try
    InjectFailure('after-icons');
  except
    StopFailedInstallation;
  end;
#endif
end;

#ifdef RollbackFixture
procedure FinishRegistryStage;
begin
  try
    InjectFailure('after-registry');
  except
    StopFailedInstallation;
  end;
end;
#endif

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then begin
    InstallCommitted := True;
    if UpgradeMode then begin
      try
        if not ParticipantsComplete then RaiseException('升級檔案核對尚未完成。');
        ConfigureUninstallEntry;
        if UninstallRoutePending then RaiseException('解除安裝入口設定失敗。');
#ifdef RollbackFixture
        InjectFailure('upgrade-after-registry');
#endif
        if UpgradeCommand('/upgrade-commit "' + UpgradeDirectory + '" ' + TransactionId + ' "' +
          ExpandConstant('{tmp}\OpenTPM-Rollback-x86.dll') + '" "' +
          ExpandConstant('{tmp}\OpenTPM-Rollback-x64.dll') + '"') then begin
          UpgradeCommitted := True;
          Log('UPGRADE_COMMIT_COMPLETE');
        end else if UpgradeCommandCode = 4104 then begin
          UpgradeCommitted := True;
          UpgradeExitCode := 4104;
          Log('UPGRADE_COMMITTED_BACKUP_CLEANUP_PENDING');
          SuppressibleMsgBox('新版已安裝，但升級備份尚未清理完成。請保留紀錄並回報，勿重複安裝。', mbInformation, MB_OK, IDOK);
        end else RaiseException('升級提交核對失敗。');
      except
        UpgradeExitCode := 1603;
        Log('UPGRADE_COMMIT_FAILED: ' + GetExceptionMessage);
        WizardForm.FinishedLabel.Caption := '升級未完成。請關閉此精靈，讓程式恢復舊版本，並保留升級紀錄。';
        SuppressibleMsgBox(GetExceptionMessage + #13#10 + '關閉精靈後將恢復舊版本。', mbError, MB_OK, IDOK);
      end;
      Exit;
    end;
    if not ParticipantsComplete then
      RaiseException('安裝程序未完成，請保留安裝紀錄。');
    ConfigureUninstallEntry;
    Log('INSTALL_NATIVE_COMMIT_COMPLETE');
    if not AdminCommand('/commit-admin ' + TransactionId) or not UserCommand('/commit ' + TransactionId) then begin
      Log('INSTALL_COMMITTED_RECOVERY_CLEANUP_PENDING');
      SuppressibleMsgBox('程式已安裝，但安裝復原紀錄尚未清理。請保留紀錄並回報；勿重複安裝。',
        mbInformation, MB_OK, IDOK);
    end;
  end;
end;

procedure DeinitializeSetup;
begin
  if UpgradeMode then begin
    FinalizeUpgrade;
#ifdef UpgradeResumePackage
    if UpgradeCommitted then
      if not UpgradeCommand('/upgrade-resume-cleanup "' + UpgradeDirectory + '" "' +
        ExpandConstant('{srcexe}') + '"') then Log('UPGRADE_RESUME_CLEANUP_PENDING');
#endif
    Exit;
  end;
  if not InstallCommitted and (UserPrepared or AdminPrepared or RegistrationAttempted) then
    if not RollbackParticipants then
      SuppressibleMsgBox(RollbackError + #13#10 + '請保留安裝紀錄，停止重試並回報。', mbError, MB_OK, IDOK);
end;

#include "OpenTPM-Uninstall-Events.iss"
#endif
