; Current-user input-method manager. The approved preview remains unchanged.
#define OPENTPM_INNO_VERSION
#include "..\..\Loaders\Windows-TSF\KeyKeyTSF\OpenTPMVersion.h"
#ifndef PackageRoot
  #error Supply the verified PackageRoot.
#endif
#ifndef HelperSHA256
  #error Supply the verified helper SHA256.
#endif
#ifndef MethodsOutput
  #define MethodsOutput "build"
#endif
#define SurfaceColor "$FAFAFA"

[Setup]
AppId={{7B3DFEB0-CF3C-4797-A536-7472F71D6E81}
AppName=Open Typing Machine
AppVersion={#OPENTPM_VERSION_TEXT}
VersionInfoVersion={#OPENTPM_VERSION_TEXT}
AppVerName=OpenTPM 新增／移除輸入法
InfoBeforeFile=ReleaseNotices\INSTALL-NOTICE.txt
DefaultDirName={commonpf64}\o_tpm
CreateAppDir=no
Uninstallable=no
CreateUninstallRegKey=no
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableWelcomePage=no
DisableReadyPage=no
PrivilegesRequired=lowest
MinVersion=10.0
ArchitecturesAllowed=x64os
WizardStyle=modern
WizardSizePercent=135,110
WizardBackColor={#SurfaceColor}
SetupIconFile=Assets\OpenTPM-InputMethods.ico
WizardSmallImageFile=Assets\OpenTPM-logo.png
OutputDir={#MethodsOutput}
#ifdef MethodFixture
OutputBaseFilename=OpenTPM-InputMethods-Fixture
#else
#ifdef UiPreview
OutputBaseFilename=OpenTPM-InputMethods-UI-Preview
#else
OutputBaseFilename=OpenTPM-InputMethods
#endif
#endif
Compression=lzma2
SolidCompression=yes
UsePreviousAppDir=no
UsePreviousGroup=no
SetupLogging=yes
SetupMutex=OpenTPM-InputMethods-CurrentUser

[Languages]
Name: "zhTW"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"

[Messages]
SetupWindowTitle=Open Typing Machine 新增/移除輸入法程序
WelcomeLabel1=歡迎使用 OpenTPM 新增／移除輸入法程序
WelcomeLabel2=僅變更目前登入 Windows 帳號的輸入方式。
ClickNext=
WizardInfoBefore=開放原始碼與第三方聲明
InfoBeforeLabel=請閱讀以下開放原始碼與第三方聲明摘要。
InfoBeforeClickLabel=請按「下一步」繼續。
WizardReady=準備安裝
ReadyLabel1=請確認本次新增及移除的項目。
ReadyLabel2a=請確認本次新增及移除的項目。
FinishedHeadingLabel=安裝完成
FinishedLabelNoIcons=已更新本帳號的輸入方式；原有詞庫與個人設定已保留。%n%n感謝您使用本程式，如果發現任何錯誤，請不吝來信通知。

[Files]
Source: "{#PackageRoot}\OpenTPMUserSetup.exe"; DestName: "OpenTPM-Methods-Helper.exe"; Flags: dontcopy

[Code]
const
  SurfaceBackground = {#SurfaceColor};
  AccentColor = $00D0D881; { Tiffany green #81D8D0; Windows colors use BGR. }
  PrimaryText = $00171717;
  SecondaryText = $004D4D4D;
  ActiveColor = $00565C14; { Dark teal #145C56. }
  LogoSizeDip = 168;
  LogoMarginDip = 24;
  LogoOpacity = 38;

var
  MethodList: TNewCheckListBox;
  InstalledLabel, SelectionHint, ReadyHeading, ReadyDetails: TNewStaticText;
  GenericCinPage: TInputFileWizardPage;
  Sidebar, ActiveStep: TPanel;
  Steps: array[0..4] of TNewStaticText;
  ReadyContentTop: Integer;
  InstalledMask, PlannedMask, AttemptNumber: Integer;
  InstallationRoot, TransactionId, LastHelperError: String;
  PreparationAttempted, AppliedVerified, OperationSucceeded: Boolean;
  CleanupPending, RecoveryPending, OperationBusy, NoChanges: Boolean;
#ifdef MethodFixture
  FixtureInitialMask, FixtureCurrentMask, FixtureDesiredMask: Integer;
  FixtureStatusCalls, FixturePrepareCalls, FixtureApplyCalls: Integer;
  FixtureRollbackCalls, FixtureCommitCalls: Integer;
  MatrixMode: Boolean;
#endif

#include "OpenTPM-Wizard-Logo.iss"

function DesiredMask: Integer;
var
  I: Integer;
begin
  Result := 0;
  for I := 0 to 2 do
    if MethodList.Checked[I + 1] then Result := Result or (1 shl I);
end;

function AddedMask: Integer;
begin
  Result := DesiredMask and (7 xor InstalledMask);
end;

function RemovedMask: Integer;
begin
  Result := InstalledMask and (7 xor DesiredMask);
end;

function MethodNames(Mask: Integer): String;
begin
  Result := '';
  if (Mask and 1) <> 0 then Result := '輕鬆詞庫';
  if (Mask and 2) <> 0 then begin
    if Result <> '' then Result := Result + '、';
    Result := Result + '全字庫倉頡';
  end;
  if (Mask and 4) <> 0 then begin
    if Result <> '' then Result := Result + '、';
    Result := Result + '通用輸入';
  end;
  if Result = '' then Result := '無';
end;

function ChangeHeading: String;
begin
  if (AddedMask <> 0) and (RemovedMask <> 0) then Result := '準備變更'
  else if AddedMask <> 0 then Result := '準備安裝'
  else if RemovedMask <> 0 then Result := '準備移除'
  else Result := '確認選擇';
end;

function ActionText: String;
begin
  if (AddedMask <> 0) and (RemovedMask <> 0) then
    Result := '將新增及移除下列輸入法'
  else if AddedMask <> 0 then Result := '將安裝' + MethodNames(AddedMask) + '輸入法'
  else if RemovedMask <> 0 then Result := '將移除' + MethodNames(RemovedMask) + '輸入法'
  else Result := '目前沒有待變更的輸入法';
end;

function ValidCinChoice(const FileName: String): Boolean;
begin
  { The helper performs bounded UTF-8, path and CIN-content validation before writing. }
  Result := (CompareText(ExtractFileExt(FileName), '.cin') = 0) and FileExists(FileName);
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := (PageID = GenericCinPage.ID) and ((AddedMask and 4) = 0);
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (CurPageID = GenericCinPage.ID) and not ShouldSkipPage(CurPageID) and
     not ValidCinChoice(GenericCinPage.Values[0]) then begin
    MsgBox('請選擇現有的 UTF-8 .cin 檔案；匯入時會驗證內容並保留原檔。', mbError, MB_OK);
    Result := False;
  end;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := '新增：' + MethodNames(AddedMask) + NewLine +
    '移除：' + MethodNames(RemovedMask) + NewLine +
    '維持：' + MethodNames(DesiredMask and InstalledMask) + NewLine + NewLine +
    '移除時保留詞庫與個人設定，方便日後加回。';
  if (AddedMask and 4) <> 0 then
    Result := Result + NewLine + '通用輸入檔案：' + ExtractFileName(GenericCinPage.Values[0]);
  Result := Result + NewLine + NewLine + '僅變更目前登入 Windows 帳號的輸入方式；其他帳號不受影響。';
end;

procedure UpdateReadyDisplay;
begin
  ReadyHeading.SetBounds(WizardForm.ReadyMemo.Left, ReadyContentTop,
    WizardForm.ReadyMemo.Width, 0);
  ReadyHeading.Caption := ActionText;
  WizardForm.AdjustLabelHeight(ReadyHeading);
  ReadyDetails.SetBounds(ReadyHeading.Left,
    ReadyHeading.Top + ReadyHeading.Height + ScaleY(16), ReadyHeading.Width, 0);
  ReadyDetails.Caption := WizardForm.ReadyMemo.Text;
  WizardForm.AdjustLabelHeight(ReadyDetails);
  ReadyDetails.Visible := ReadyDetails.Top + ReadyDetails.Height <=
    WizardForm.ReadyPage.ClientHeight - ScaleY(8);
  WizardForm.ReadyMemo.Visible := not ReadyDetails.Visible;
  if WizardForm.ReadyMemo.Visible then begin
    WizardForm.ReadyMemo.Top := ReadyDetails.Top;
    WizardForm.ReadyMemo.Height := WizardForm.ReadyPage.ClientHeight -
      WizardForm.ReadyMemo.Top - ScaleY(8);
  end;
end;


function MethodsHelper: String;
begin
  Result := ExpandConstant('{tmp}\OpenTPM-Methods-Helper.exe');
end;

function ReadEnabledMask(var Mask: Integer): Boolean;
#ifndef MethodFixture
#ifndef UiPreview
var
  Code, I: Integer;
  Output: TExecOutput;
  Value: String;
#endif
#endif
begin
  LastHelperError := '';
#ifdef MethodFixture
  FixtureStatusCalls := FixtureStatusCalls + 1;
  Mask := FixtureCurrentMask;
  Result := (ExpandConstant('{param:FailAt|}') <> 'status') and
    not ((ExpandConstant('{param:FailAt|}') = 'verify') and
      (FixtureApplyCalls > 0) and (FixtureRollbackCalls = 0));
#else
#ifdef UiPreview
  Mask := InstalledMask;
  Result := True;
#else
  Code := -1;
  Result := ExecAndCaptureOutput(MethodsHelper, '/methods-status "' + InstallationRoot + '"',
    ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, Code, Output) and
    (Code = 0) and not Output.Error and (GetArrayLength(Output.StdOut) = 1);
  for I := 0 to GetArrayLength(Output.StdErr) - 1 do begin
    Log(Output.StdErr[I]);
    LastHelperError := Output.StdErr[I];
  end;
  if Result then begin
    Value := Trim(Output.StdOut[0]);
    Mask := StrToIntDef(Value, -1);
    Result := (Mask >= 0) and (Mask <= 7) and (Value = IntToStr(Mask));
  end;
  Log('METHOD_STATUS exit=' + IntToStr(Code) + ' valid=' + IntToStr(Ord(Result)));
#endif
#endif
end;

function RunMethodsHelper(const Command: String): Boolean;
#ifndef MethodFixture
#ifndef UiPreview
var
  Code, I: Integer;
  Output: TExecOutput;
#endif
#endif
begin
  LastHelperError := '';
#ifdef MethodFixture
  Result := True;
  if Pos('/methods-prepare ', Command) = 1 then begin
    FixturePrepareCalls := FixturePrepareCalls + 1;
    Result := ExpandConstant('{param:FailAt|}') <> 'prepare';
  end else if Pos('/methods-apply ', Command) = 1 then begin
    FixtureApplyCalls := FixtureApplyCalls + 1;
    FixtureCurrentMask := PlannedMask;
    Result := (ExpandConstant('{param:FailAt|}') <> 'apply') and
      (ExpandConstant('{param:FailAt|}') <> 'rollback');
  end else if Pos('/methods-rollback ', Command) = 1 then begin
    FixtureRollbackCalls := FixtureRollbackCalls + 1;
    Result := ExpandConstant('{param:FailAt|}') <> 'rollback';
    if Result then FixtureCurrentMask := InstalledMask;
  end else if Pos('/methods-commit ', Command) = 1 then begin
    FixtureCommitCalls := FixtureCommitCalls + 1;
    Result := ExpandConstant('{param:FailAt|}') <> 'commit';
  end;
#else
#ifdef UiPreview
  Result := True;
#else
  Code := -1;
  Result := ExecAndCaptureOutput(MethodsHelper, Command, ExpandConstant('{tmp}'),
    SW_HIDE, ewWaitUntilTerminated, Code, Output) and (Code = 0) and not Output.Error;
  for I := 0 to GetArrayLength(Output.StdErr) - 1 do begin
    Log(Output.StdErr[I]);
    LastHelperError := Output.StdErr[I];
  end;
  Log('METHOD_TRANSACTION exit=' + IntToStr(Code));
#endif
#endif
end;

function RollbackMethodChanges: Boolean;
var
  Current: Integer;
begin
  Result := True;
  if not PreparationAttempted then Exit;
  Result := RunMethodsHelper('/methods-rollback ' + TransactionId + ' "' + InstallationRoot + '"');
  if Result then Result := ReadEnabledMask(Current) and (Current = InstalledMask);
  RecoveryPending := not Result;
  if Result then begin
    PreparationAttempted := False;
    Log('METHOD_ROLLBACK_COMPLETE');
  end else Log('METHOD_ROLLBACK_INCOMPLETE');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Current: Integer;
  Source, Failure: String;
  Restored: Boolean;
begin
  Result := '';
  NeedsRestart := False;
  if OperationSucceeded then Exit;
  if OperationBusy or RecoveryPending then begin
    Result := '尚有未完成的變更或復原紀錄。請保留操作紀錄並回報，勿重複套用。';
    Exit;
  end;
  PlannedMask := DesiredMask;
  if not ReadEnabledMask(Current) then begin
    Result := '無法讀取本帳號的輸入方式，尚未變更任何項目。';
    Exit;
  end;
  if Current <> InstalledMask then begin
    Result := '輸入方式已在其他位置變更。請關閉後重新開啟本工具，再確認選擇。';
    Exit;
  end;
  NoChanges := PlannedMask = InstalledMask;
  if NoChanges then begin
    OperationSucceeded := True;
    Exit;
  end;
  Source := '-';
  if (AddedMask and 4) <> 0 then begin
    Source := GenericCinPage.Values[0];
    if not ValidCinChoice(Source) then begin
      Result := '請選擇有效的 UTF-8 .cin 檔案；原始檔案將保留。';
      Exit;
    end;
  end;
#ifdef UiPreview
  OperationSucceeded := True;
  Exit;
#endif
  AttemptNumber := AttemptNumber + 1;
  TransactionId := Uppercase(Copy(GetSHA256OfString(GetDateTimeString('yyyymmddhhnnss', #0, #0) +
    ExpandConstant('{tmp}') + IntToStr(AttemptNumber)), 1, 32));
  OperationBusy := True;
  try
    try
      PreparationAttempted := True;
      if not RunMethodsHelper('/methods-prepare ' + TransactionId + ' "' + InstallationRoot + '" ' +
        IntToStr(InstalledMask) + ' ' + IntToStr(PlannedMask) + ' "' + Source + '"') then
        RaiseException('無法準備輸入方式變更，或 .cin 未通過安全與格式檢查。');
      if not RunMethodsHelper('/methods-apply ' + TransactionId + ' "' + InstallationRoot + '"') then
        RaiseException('套用輸入方式變更失敗。');
      if not ReadEnabledMask(Current) or (Current <> PlannedMask) then
        RaiseException('變更後的啟用狀態核對失敗。');
      AppliedVerified := True;
      CleanupPending := not RunMethodsHelper('/methods-commit ' + TransactionId + ' "' + InstallationRoot + '"');
      OperationSucceeded := True;
      if CleanupPending then Log('METHOD_CHANGES_APPLIED_RECOVERY_CLEANUP_PENDING')
      else begin
        PreparationAttempted := False;
        Log('METHOD_CHANGES_COMMITTED');
      end;
    except
      Failure := GetExceptionMessage;
      if AppliedVerified then begin
        CleanupPending := True;
        OperationSucceeded := True;
        Log('METHOD_CHANGES_APPLIED_RECOVERY_CLEANUP_PENDING: ' + Failure);
      end else begin
        Restored := RollbackMethodChanges;
        if Restored then Result := Failure + #13#10 + '本次變更已回復；詞庫與個人設定仍保留。'
        else Result := Failure + #13#10 + '復原未完成，已保留復原紀錄。請停止重試並回報。';
      end;
    end;
  finally
    OperationBusy := False;
  end;
end;

function GetCustomSetupExitCode: Integer;
begin
  if CleanupPending or RecoveryPending then Result := 1603
  else Result := 0;
end;

#ifdef MethodFixture
function JsonBool(Value: Boolean): String;
begin
  if Value then Result := 'true' else Result := 'false';
end;

procedure WriteFixtureReport;
var
  Report, Name: String;
begin
  Name := ExpandConstant('{param:FixtureReport|}');
  if Name = '' then Exit;
  Report := '{"mode":"methods-fixture-no-live-profiles","installed":' + IntToStr(FixtureInitialMask) +
    ',"desired":' + IntToStr(FixtureDesiredMask) + ',"final":' + IntToStr(FixtureCurrentMask) +
    ',"noChanges":' + JsonBool(NoChanges) + ',"appliedVerified":' + JsonBool(AppliedVerified) +
    ',"cleanupPending":' + JsonBool(CleanupPending) + ',"recoveryPending":' + JsonBool(RecoveryPending) +
    ',"statusCalls":' + IntToStr(FixtureStatusCalls) + ',"prepareCalls":' + IntToStr(FixturePrepareCalls) +
    ',"applyCalls":' + IntToStr(FixtureApplyCalls) + ',"rollbackCalls":' + IntToStr(FixtureRollbackCalls) +
    ',"commitCalls":' + IntToStr(FixtureCommitCalls) + '}';
  if not SaveStringToFile(Name, Report, False) then RaiseException('Cannot write fixture report');
end;

procedure RunFixtureMatrix;
var
  OldMask, NewMask, I, Cases, Failures: Integer;
  NeedsRestart: Boolean;
  MessageText, Report: String;
begin
  MatrixMode := True;
  Cases := 0;
  Failures := 0;
  for OldMask := 0 to 7 do for NewMask := 0 to 7 do begin
    InstalledMask := OldMask;
    FixtureCurrentMask := OldMask;
    PlannedMask := NewMask;
    for I := 0 to 2 do MethodList.Checked[I + 1] := (NewMask and (1 shl I)) <> 0;
    PreparationAttempted := False;
    AppliedVerified := False;
    OperationSucceeded := False;
    CleanupPending := False;
    RecoveryPending := False;
    OperationBusy := False;
    NoChanges := False;
    FixtureStatusCalls := 0;
    FixturePrepareCalls := 0;
    FixtureApplyCalls := 0;
    FixtureRollbackCalls := 0;
    FixtureCommitCalls := 0;
    Cases := Cases + 1;
    if AddedMask <> (NewMask and (7 xor OldMask)) then Failures := Failures + 1;
    Cases := Cases + 1;
    if RemovedMask <> (OldMask and (7 xor NewMask)) then Failures := Failures + 1;
    Cases := Cases + 1;
    if ShouldSkipPage(GenericCinPage.ID) <> (((NewMask and (7 xor OldMask)) and 4) = 0) then
      Failures := Failures + 1;
    MessageText := PrepareToInstall(NeedsRestart);
    Cases := Cases + 1;
    if (MessageText <> '') or (FixtureCurrentMask <> NewMask) or not OperationSucceeded then
      Failures := Failures + 1;
    Cases := Cases + 1;
    if OldMask = NewMask then begin
      if not NoChanges or ((FixturePrepareCalls + FixtureApplyCalls + FixtureRollbackCalls + FixtureCommitCalls) <> 0) then
        Failures := Failures + 1;
    end else if not AppliedVerified or (FixturePrepareCalls <> 1) or (FixtureApplyCalls <> 1) or
      (FixtureRollbackCalls <> 0) or (FixtureCommitCalls <> 1) then Failures := Failures + 1;
  end;
  Report := '{"mode":"methods-fixture-matrix-no-live-profiles","transitions":64,"cases":' +
    IntToStr(Cases) + ',"failures":' + IntToStr(Failures) + '}';
  if not SaveStringToFile(ExpandConstant('{param:FixtureMatrix|}'), Report, False) then
    RaiseException('Cannot write fixture matrix report');
  Abort;
end;
#endif

procedure DeinitializeSetup;
var
  Ignored: Boolean;
begin
  if PreparationAttempted and not AppliedVerified then Ignored := RollbackMethodChanges;
#ifdef MethodFixture
  if not MatrixMode then WriteFixtureReport;
#endif
end;

procedure InitializeManagerState;
begin
  InstallationRoot := ExtractFileDir(ExpandConstant('{srcexe}'));
#ifdef MethodFixture
  FixtureInitialMask := StrToIntDef(ExpandConstant('{param:TestInstalledMask|1}'), -1);
  FixtureDesiredMask := StrToIntDef(ExpandConstant('{param:TestDesiredMask|1}'), -1);
  if (FixtureInitialMask < 0) or (FixtureInitialMask > 7) or
    (FixtureDesiredMask < 0) or (FixtureDesiredMask > 7) then Abort;
  FixtureCurrentMask := FixtureInitialMask;
#else
#ifdef UiPreview
  InstalledMask := 1;
#else
  ExtractTemporaryFile('OpenTPM-Methods-Helper.exe');
  if CompareText(GetSHA256OfFile(MethodsHelper), '{#HelperSHA256}') <> 0 then begin
    MsgBox('輸入方式管理工具驗證失敗，尚未變更任何項目。', mbError, MB_OK);
    Abort;
  end;
#endif
#endif
  if not ReadEnabledMask(InstalledMask) then begin
    SuppressibleMsgBox('無法讀取支援此工具的 OpenTPM 安裝或本帳號啟用狀態。' + #13#10 +
      '請從已安裝新版 OpenTPM 的開始功能表啟動；目前輸入法未變更。', mbError, MB_OK, IDOK);
    Abort;
  end;
end;

procedure CurPageChanged(CurPageID: Integer);
var
  I, Index, Row: Integer;
begin
  Index := 0;
  if CurPageID = wpInfoBefore then Index := 1
  else if CurPageID = GenericCinPage.ID then Index := 2
  else if CurPageID = wpReady then Index := 3
  else if (CurPageID = wpInstalling) or (CurPageID = wpFinished) then Index := 4;
  Row := 0;
  for I := 0 to 4 do begin
    Steps[I].Visible := (I <> 2) or not ShouldSkipPage(GenericCinPage.ID);
    if Steps[I].Visible then begin
      Steps[I].Top := ScaleY(72 + Row * 40);
      Row := Row + 1;
    end;
    Steps[I].Font.Color := SecondaryText;
    Steps[I].Font.Style := [];
    if I = Index then begin
      Steps[I].Font.Color := PrimaryText;
      Steps[I].Font.Style := [fsBold];
      ActiveStep.Top := Steps[I].Top;
    end;
  end;
  Sidebar.BringToFront;
  if CurPageID = wpReady then begin
    WizardForm.PageNameLabel.Caption := ChangeHeading;
    UpdateReadyDisplay;
    if (AddedMask = 0) and (RemovedMask = 0) then WizardForm.NextButton.Caption := '完成'
    else WizardForm.NextButton.Caption := '套用變更';
  end
  else if CurPageID = wpFinished then begin
    if (AddedMask <> 0) and (RemovedMask <> 0) then
      WizardForm.FinishedHeadingLabel.Caption := '變更完成'
    else if AddedMask <> 0 then WizardForm.FinishedHeadingLabel.Caption := '安裝完成'
    else if RemovedMask <> 0 then WizardForm.FinishedHeadingLabel.Caption := '移除完成'
    else WizardForm.FinishedHeadingLabel.Caption := '未變更';
    if NoChanges then WizardForm.FinishedLabel.Caption := '本帳號的輸入方式維持原狀。'
    else if CleanupPending then begin
      WizardForm.FinishedHeadingLabel.Caption := '變更已套用';
      WizardForm.FinishedLabel.Caption := '本帳號的輸入方式已更新，但復原紀錄尚未清理完成。' + #13#10#13#10 +
        '請保留操作紀錄並回報，勿重複套用變更。詞庫與個人設定仍保留。';
    end;
#ifdef UiPreview
    WizardForm.FinishedHeadingLabel.Caption := '介面預覽完成';
    WizardForm.FinishedLabel.Caption := '這是介面驗證版本，實際輸入方式未變更。';
#endif
  end
  else WizardForm.NextButton.Caption := SetupMessage(msgButtonNext);
end;

procedure CancelButtonClick(CurPageID: Integer; var Cancel, Confirm: Boolean);
begin
  Confirm := False;
end;

procedure InitializeWizard;
var
  I, HeightChange: Integer;
  Brand: TNewStaticText;
  Captions: array[0..4] of String;
begin
  InitializeManagerState;
  WizardForm.InnerNotebook.Left := ScaleX(180);
  WizardForm.InnerNotebook.Width := WizardForm.ClientWidth - ScaleX(208);
  WizardForm.MainPanel.Left := ScaleX(160);
  WizardForm.MainPanel.Width := WizardForm.ClientWidth - ScaleX(160);
  WizardForm.WizardBitmapImage.Visible := False;
  WizardForm.WizardBitmapImage2.Visible := False;
  WizardForm.WizardSmallBitmapImage.Visible := False;
  WizardForm.WelcomeLabel1.Left := ScaleX(180);
  WizardForm.WelcomeLabel1.Width := WizardForm.ClientWidth - ScaleX(208);
  WizardForm.WelcomeLabel1.Caption := SetupMessage(msgWelcomeLabel1);
  WizardForm.WelcomeLabel1.Height := 0;
  WizardForm.AdjustLabelHeight(WizardForm.WelcomeLabel1);
  WizardForm.WelcomeLabel2.Left := WizardForm.WelcomeLabel1.Left;
  WizardForm.WelcomeLabel2.Top := WizardForm.WelcomeLabel1.Top +
    WizardForm.WelcomeLabel1.Height + ScaleY(16);
  WizardForm.WelcomeLabel2.Width := WizardForm.WelcomeLabel1.Width;
  WizardForm.WelcomeLabel2.Height := ScaleY(28);
  WizardForm.PageNameLabel.Font.Assign(WizardForm.WelcomeLabel1.Font);
  WizardForm.PageNameLabel.SetBounds(WizardForm.WelcomeLabel1.Left - WizardForm.MainPanel.Left,
    WizardForm.OuterNotebook.Top + WizardForm.WelcomeLabel1.Top - WizardForm.MainPanel.Top,
    WizardForm.WelcomeLabel1.Width, WizardForm.WelcomeLabel1.Height);
  WizardForm.PageDescriptionLabel.Left := WizardForm.PageNameLabel.Left;
  WizardForm.PageDescriptionLabel.Width := WizardForm.PageNameLabel.Width;
  WizardForm.PageDescriptionLabel.Top := WizardForm.PageNameLabel.Top +
    WizardForm.PageNameLabel.Height + ScaleY(8);
  HeightChange := WizardForm.PageDescriptionLabel.Top +
    WizardForm.PageDescriptionLabel.Height + ScaleY(16) - WizardForm.MainPanel.Height;
  if HeightChange > 0 then begin
    WizardForm.MainPanel.Height := WizardForm.MainPanel.Height + HeightChange;
    WizardForm.InnerNotebook.Top := WizardForm.InnerNotebook.Top + HeightChange;
    WizardForm.InnerNotebook.Height := WizardForm.InnerNotebook.Height - HeightChange;
  end;
  InstalledLabel := TNewStaticText.Create(WizardForm);
  InstalledLabel.Parent := WizardForm.WelcomePage;
  InstalledLabel.SetBounds(WizardForm.WelcomeLabel1.Left,
    WizardForm.WelcomeLabel2.Top + WizardForm.WelcomeLabel2.Height + ScaleY(8),
    WizardForm.WelcomeLabel1.Width, ScaleY(24));
#ifdef UiPreview
  InstalledLabel.Caption := '介面預覽示範：' + MethodNames(InstalledMask);
#else
  InstalledLabel.Caption := '本帳號目前已啟用：' + MethodNames(InstalledMask);
#endif
  InstalledLabel.Font.Color := SecondaryText;
  MethodList := TNewCheckListBox.Create(WizardForm);
  MethodList.Parent := WizardForm.WelcomePage;
  MethodList.SetBounds(InstalledLabel.Left, InstalledLabel.Top + InstalledLabel.Height + ScaleY(8),
    WizardForm.ClientWidth - ScaleX(380), ScaleY(128));
  MethodList.Flat := True;
  MethodList.BorderStyle := bsSingle;
  MethodList.MinItemHeight := ScaleY(30);
  MethodList.AddCheckBox('OpenTPM 主程式（必要）', '', 0, True, False, False, True, nil);
  MethodList.AddCheckBox('輕鬆詞庫', '', 0, (InstalledMask and 1) <> 0, True, False, True, nil);
  MethodList.AddCheckBox('全字庫倉頡', '', 0, (InstalledMask and 2) <> 0, True, False, True, nil);
  MethodList.AddCheckBox('通用輸入（自行提供 .cin）', '', 0, (InstalledMask and 4) <> 0, True, False, True, nil);
  SelectionHint := TNewStaticText.Create(WizardForm);
  SelectionHint.Parent := WizardForm.WelcomePage;
  SelectionHint.AutoSize := False;
  SelectionHint.WordWrap := True;
  SelectionHint.SetBounds(MethodList.Left, MethodList.Top + MethodList.Height + ScaleY(16),
    WizardForm.WelcomeLabel1.Width, ScaleY(48));
  SelectionHint.Caption := '勾選以新增或保留；取消勾選以移除。' + #13#10 +
    '移除時保留詞庫與個人設定，方便日後加回。';
  SelectionHint.Font.Color := SecondaryText;
  GenericCinPage := CreateInputFilePage(wpInfoBefore, '通用輸入 .cin',
    '選擇要新增的通用輸入表格', '新增時將匯入本帳號使用；原始 .cin 檔案保持不變。');
  GenericCinPage.Add('.cin 檔案位置：', 'CIN 表格 (*.cin)|*.cin', '.cin');
  WizardForm.ReadyMemo.WordWrap := True;
  WizardForm.ReadyMemo.ScrollBars := ssVertical;
  WizardForm.ReadyMemo.BorderStyle := bsNone;
  WizardForm.ReadyLabel.Visible := False;
  ReadyContentTop := WizardForm.ReadyLabel.Top;
  ReadyHeading := TNewStaticText.Create(WizardForm);
  ReadyHeading.Parent := WizardForm.ReadyPage;
  ReadyHeading.AutoSize := False;
  ReadyHeading.WordWrap := True;
  ReadyHeading.ShowAccelChar := False;
  ReadyHeading.Font.Assign(WizardForm.WelcomeLabel1.Font);
  ReadyDetails := TNewStaticText.Create(WizardForm);
  ReadyDetails.Parent := WizardForm.ReadyPage;
  ReadyDetails.AutoSize := False;
  ReadyDetails.WordWrap := True;
  ReadyDetails.ShowAccelChar := False;
  ReadyDetails.Font.Assign(WizardForm.ReadyMemo.Font);
  WizardForm.FinishedHeadingLabel.Font.Assign(WizardForm.WelcomeLabel1.Font);
  WizardForm.FinishedHeadingLabel.SetBounds(WizardForm.WelcomeLabel1.Left,
    WizardForm.WelcomeLabel1.Top, WizardForm.WelcomeLabel1.Width, WizardForm.WelcomeLabel1.Height);
  WizardForm.FinishedLabel.Left := WizardForm.WelcomeLabel1.Left;
  WizardForm.FinishedLabel.Width := WizardForm.WelcomeLabel1.Width;
  PaintWizardLogo(SurfaceBackground, LogoOpacity,
    WizardForm.OuterNotebook.ClientWidth - ScaleX(LogoMarginDip + LogoSizeDip),
    WizardForm.OuterNotebook.ClientHeight - ScaleY(LogoMarginDip) - ScaleX(LogoSizeDip),
    ScaleX(LogoSizeDip));
  Sidebar := TPanel.Create(WizardForm);
  Sidebar.Parent := WizardForm;
  Sidebar.SetBounds(0, 0, ScaleX(156), WizardForm.CancelButton.Top - ScaleY(12));
  Sidebar.BevelOuter := bvNone;
  Sidebar.StyleElements := [];
  Sidebar.ParentBackground := False;
  Sidebar.Color := AccentColor;
  Brand := TNewStaticText.Create(WizardForm);
  Brand.Parent := Sidebar;
  Brand.StyleElements := [seClient, seBorder];
  Brand.SetBounds(ScaleX(16), ScaleY(24), ScaleX(128), ScaleY(28));
  Brand.Caption := 'OpenTPM';
  Brand.Font.Style := [fsBold];
  Brand.Font.Size := 12;
  Brand.Font.Color := PrimaryText;
  Captions[0] := '選擇輸入法';
  Captions[1] := '開放原始碼與第三方聲明';
  Captions[2] := '通用輸入 .cin';
  Captions[3] := '確認選擇';
  Captions[4] := '完成';
  for I := 0 to 4 do begin
    Steps[I] := TNewStaticText.Create(WizardForm);
    Steps[I].Parent := Sidebar;
    Steps[I].StyleElements := [seClient, seBorder];
    Steps[I].SetBounds(ScaleX(16), ScaleY(72 + I * 40), ScaleX(128), ScaleY(36));
    Steps[I].AutoSize := False;
    Steps[I].WordWrap := True;
    Steps[I].Caption := Captions[I];
  end;
  ActiveStep := TPanel.Create(WizardForm);
  ActiveStep.Parent := Sidebar;
  ActiveStep.SetBounds(0, ScaleY(72), ScaleX(4), ScaleY(24));
  ActiveStep.BevelOuter := bvNone;
  ActiveStep.StyleElements := [];
  ActiveStep.ParentBackground := False;
  ActiveStep.Color := ActiveColor;
#ifdef MethodFixture
  for I := 0 to 2 do MethodList.Checked[I + 1] := (FixtureDesiredMask and (1 shl I)) <> 0;
  GenericCinPage.Values[0] := ExpandConstant('{param:TestCin|}');
  if ExpandConstant('{param:FixtureMatrix|}') <> '' then RunFixtureMatrix;
#else
  if WizardSilent then Abort;
#endif
end;
