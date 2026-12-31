{ The native helper owns the protected backup and commit marker. No user data is
  prepared or activated by this branch. Rollback runs after Inno has unwound. }
var
  UpgradeMode, UpgradePlanReady, UpgradeBegun, UpgradeCommitted, UpgradeFinalized: Boolean;
  UpgradeDirectory, UpgradeGroup, UpgradeCommandItem: String;
  UpgradeMethods, UpgradeExitCode, UpgradeCommandCode: Integer;
  UpgradeFiles: TArrayOfString;

function FreshInstallation: Boolean;
begin
  Result := not UpgradeMode;
end;

procedure DetectUpgrade;
var
  RootKey: Integer;
  Key: String;
begin
  UpgradeMode := False;
#ifndef UiPreview
#ifdef UpgradeFixtureNonce
  RootKey := HKCU;
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenTPM-Upgrade-Fixture-{#UpgradeFixtureNonce}_is1';
#else
#ifdef RollbackFixture
  Exit;
#else
  RootKey := HKLM64;
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{A6036370-61BE-46CB-ACCA-F69C252AE823}_is1';
#endif
#endif
  UpgradeMode := RegKeyExists(RootKey, Key);
  if UpgradeMode then begin
    UpgradeDirectory := WizardForm.DirEdit.Text;
    UpgradeGroup := WizardForm.GroupEdit.Text;
    UpgradeMethods := StrToIntDef(GetIniString('OpenTPM', 'Methods', '',
      AddBackslash(UpgradeDirectory) + 'installation.ini'), 8);
  end;
#endif
end;

#ifndef UiPreview
function UpgradePlanPath: String;
begin
  Result := ExpandConstant('{tmp}\OpenTPM-Upgrade-Files.txt');
end;

function UpgradeCommand(const Command: String): Boolean;
var
  ProgramName, Arguments: String;
  Output: TExecOutput;
  I: Integer;
begin
#ifdef UpgradeFixtureNonce
  ProgramName := '{#UpgradeFixtureHelper}';
  Arguments := '--upgrade-fixture "{#FixtureRoot}" {#UpgradeFixtureNonce} ' + Command;
#else
  ProgramName := HelperPath;
  Arguments := Command;
#endif
  UpgradeCommandCode := -1;
  UpgradeCommandItem := '';
  Result := ExecAndCaptureOutput(ProgramName, Arguments, ExpandConstant('{tmp}'),
    SW_HIDE, ewWaitUntilTerminated, UpgradeCommandCode, Output) and (UpgradeCommandCode = 0);
  if GetArrayLength(Output.StdOut) > 0 then UpgradeCommandItem := Output.StdOut[0];
  for I := 0 to GetArrayLength(Output.StdErr) - 1 do Log(Output.StdErr[I]);
  Log('UPGRADE_COMMAND exit=' + IntToStr(UpgradeCommandCode));
end;

function UpgradeFailureText: String;
begin
  case UpgradeCommandCode of
    32: Result := '仍有程式正在使用需要更新的 OpenTPM 檔案。請關閉相關程式後重試；舊版本與個人資料保留。';
    1638: Result := '已安裝相同或較新的 OpenTPM，未覆蓋或降版。';
    3010: Result := '此安裝位置尚有等待重新啟動的檔案作業。請儲存工作並重新啟動 Windows 後重試。';
  else
    Result := '無法完成升級安全檢查或備份。舊版本與個人資料保留，請保留紀錄並回報。';
  end;
end;

procedure FinalizeUpgrade;
begin
  if not UpgradeMode or UpgradeFinalized then Exit;
  UpgradeFinalized := True;
  if not UpgradeBegun or UpgradeCommitted then Exit;
  UpgradeExitCode := 1603;
  if UpgradeCommand('/upgrade-rollback "' + UpgradeDirectory + '" ' + TransactionId) then
    Log('UPGRADE_ROLLBACK_COMPLETE')
  else if UpgradeCommandCode = 4104 then begin
    UpgradeCommitted := True;
    UpgradeExitCode := 4104;
    Log('UPGRADE_COMMITTED_BACKUP_CLEANUP_PENDING');
    SuppressibleMsgBox('新版已保留，但升級備份尚未清理完成。請保留紀錄並回報。', mbInformation, MB_OK, IDOK);
  end else begin
    UpgradeExitCode := 1603;
    Log('UPGRADE_ROLLBACK_INCOMPLETE');
    SuppressibleMsgBox('舊版本尚未完整恢復。請保留升級備份與紀錄，停止重試並回報。', mbError, MB_OK, IDOK);
  end;
end;

function PrepareUpgrade(var NeedsRestart: Boolean): String;
var
  ResumeRequested: Boolean;
  ResumeInstaller: String;
begin
  Result := '';
  if UpgradeBegun then begin
    if not UpgradeCommand('/upgrade-rollback "' + UpgradeDirectory + '" ' + TransactionId) then begin
      Result := '前次升級準備尚未回復完成，請保留紀錄並停止重試。';
      Exit;
    end;
    UpgradeBegun := False;
  end;
  if (CompareText(ExpandConstant('{app}'), UpgradeDirectory) <> 0) or
     (UpgradeMethods < 0) or (UpgradeMethods > 7) then begin
    Result := '升級位置或舊版安裝資訊不符，尚未修改任何檔案。';
    Exit;
  end;
  ExtractTemporaryFile('OpenTPM-Upgrade-Files.txt');
  if (CompareText(GetSHA256OfFile(UpgradePlanPath), '{#UpgradePlanSHA256}') <> 0) or
     not LoadStringsFromFile(UpgradePlanPath, UpgradeFiles) then begin
    Result := '升級檔案清單驗證失敗，尚未修改任何檔案。';
    Exit;
  end;
  if not UpgradeCommand('/upgrade-recover "' + UpgradeDirectory + '"') then begin
    Result := '前次升級尚未完成回復。請關閉使用 OpenTPM 的程式後重試，並保留升級備份。';
    Exit;
  end;
  if not UpgradeCommand('/upgrade-check "' + UpgradeDirectory + '" "{#OPENTPM_VERSION_TEXT}" "' + UpgradePlanPath + '"') then begin
    Result := UpgradeFailureText;
#ifdef UpgradeResumeSource
    if UpgradeCommandCode = 32 then begin
      if WizardSilent then
        ResumeRequested := ExpandConstant('{param:DeferUpgrade|0}') = '1'
      else
        ResumeRequested := SuppressibleMsgBox(Result + #13#10 +
          '要保留舊版，並在重新啟動後由管理員登入時開啟這次的更新嗎？',
          mbConfirmation, MB_YESNO, IDNO) = IDYES;
      if ResumeRequested then begin
        ExtractTemporaryFile('OpenTPM-Resume.exe');
        ResumeInstaller := ExpandConstant('{tmp}\OpenTPM-Resume.exe');
        if UpgradeCommand('/upgrade-defer "' + UpgradeDirectory + '" "' + ResumeInstaller + '" "{#UpgradeResumeSHA256}"') then begin
          NeedsRestart := True;
          Result := '新版已暫存。請儲存工作並重新啟動 Windows。管理員登入後會開啟更新精靈，舊版在更新完成前仍可使用。';
          Log('UPGRADE_RESTART_SCHEDULED');
        end else
          Result := '無法安排重新啟動後續辦。舊版與個人資料已保留，請查看安裝紀錄。';
      end;
    end;
#endif
    Exit;
  end;
  UpgradeMethods := StrToIntDef(UpgradeCommandItem, -1);
  if (UpgradeMethods < 0) or (UpgradeMethods > 7) then begin
    Result := '無法讀取已驗證的舊版輸入方式設定，尚未修改任何檔案。';
    Exit;
  end;
  TransactionId := Uppercase(Copy(GetSHA256OfString(GetDateTimeString('yyyymmddhhnnss', #0, #0) +
    ExpandConstant('{tmp}') + ExpandConstant('{srcexe}')), 1, 32));
  UpgradeBegun := True;
  if not UpgradeCommand('/upgrade-begin "' + UpgradeDirectory + '" ' + TransactionId +
    ' "{#OPENTPM_VERSION_TEXT}" "' + UpgradePlanPath + '"') then begin
    Result := UpgradeFailureText;
    Exit;
  end;
  UpgradePlanReady := True;
  Log('UPGRADE_BACKUP_READY');
end;
#endif

function UpgradeNeedsFile: Boolean;
#ifndef UiPreview
var
  FileName, Relative: String;
  I: Integer;
#endif
begin
  Result := True;
#ifndef UiPreview
  { Inno also evaluates Check while sizing, before the verified plan is loaded. }
  if not UpgradeMode or not UpgradePlanReady then Exit;
  FileName := ExpandConstant(CurrentFilename);
  if CompareText(Copy(FileName, 1, Length(AddBackslash(UpgradeDirectory))),
    AddBackslash(UpgradeDirectory)) <> 0 then RaiseException('Upgrade destination is outside the verified directory');
  Relative := Copy(FileName, Length(AddBackslash(UpgradeDirectory)) + 1, MaxInt);
  for I := 0 to GetArrayLength(UpgradeFiles) - 1 do
    if (Length(UpgradeFiles[I]) > 65) and (UpgradeFiles[I][65] = #9) and
       (CompareText(Copy(UpgradeFiles[I], 66, MaxInt), Relative) = 0) then begin
      Result := not FileExists(FileName) or
        (CompareText(GetSHA256OfFile(FileName), Copy(UpgradeFiles[I], 1, 64)) <> 0);
      Exit;
    end;
  RaiseException('Upgrade destination is absent from the verified plan: ' + Relative);
#endif
end;
