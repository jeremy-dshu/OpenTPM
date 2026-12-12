; New-layout RC1 removal wizard. Legacy StoreTest tooling is unchanged.
#define OPENTPM_INNO_VERSION
#include "..\..\Loaders\Windows-TSF\KeyKeyTSF\OpenTPMVersion.h"
#ifndef UninstallOutput
  #define UninstallOutput "build"
#endif
#ifndef PackageRoot
  #error Supply PackageRoot.
#endif
#ifndef HelperSHA256
  #error Supply HelperSHA256.
#endif
#define PreviewBackground "$F0F0F0"

[Setup]
AppId={{4DA40F26-FA7B-4284-B882-58957FC8D6B5}
AppName=Open Typing Machine
AppVersion={#OPENTPM_VERSION_TEXT}
VersionInfoVersion={#OPENTPM_VERSION_TEXT}
AppVerName=Open Typing Machine 解除安裝程序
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
WizardBackColor={#PreviewBackground}
SetupIconFile=Assets\OpenTPM-Uninstall.ico
WizardSmallImageFile=Assets\OpenTPM-logo.png
OutputDir={#UninstallOutput}
#ifdef UiPreview
OutputBaseFilename=OpenTPM-Uninstall-RC1-UI-Preview
#else
OutputBaseFilename=OpenTPM-Uninstall
#endif
Compression=lzma2
SolidCompression=yes
UsePreviousAppDir=no
UsePreviousGroup=no
UsePreviousSetupType=no
SetupLogging=yes
SetupMutex=OpenTPM-RC1-Remove-Wizard
CloseApplications=no
RestartApplications=no
RestartIfNeededByRun=no

[Languages]
Name: "zhTW"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"

[Messages]
SetupWindowTitle=Open Typing Machine 解除安裝程序
WelcomeLabel1=遺憾讓您選擇使用 Open Typing Machine 解除安裝程序
WelcomeLabel2=確定要移除本程式及輸入詞庫，請按「下一步」繼續，或按「取消」終止移除程式。
ClickNext=請按「下一步」繼續，或按「取消」終止移除程式。
ClickFinish=感謝您的使用，請按「關閉」結束程式。
ReadyLabel1=確認解除安裝選擇
ReadyLabel2a=請確認要移除的項目。
ButtonInstall=解除安裝 (&I)
ButtonFinish=關閉 (&F)
WizardPreparing=準備移除程式
PreparingDesc=移除程式準備將 Open TyPing Machine 從你的電腦移除。
InstallingLabel=正在完成解除安裝。
FinishedHeadingLabel=解除安裝已完成
FinishedLabelNoIcons=OpenTPM 已依您的需求移除。
ExitSetupTitle=結束解除安裝
ExitSetupMessage=要結束解除安裝程序嗎？

[Files]
Source: "{#PackageRoot}\OpenTPMUserSetup.exe"; DestName: "OpenTPM-User-Removal.exe"; Flags: dontcopy
Source: "{#PackageRoot}\removal-files.txt"; Flags: dontcopy

[Code]
const
  UninstallAccent = clBlack;
  SurfaceBackground = {#PreviewBackground};
  SidebarBackground = $005B4FC9; { #C94F5B, red-box hue lightened for black text. }
  StripBackground = SidebarBackground;
  LogoOpacity = 38;
  LogoSizeDip = 168;
  LogoMarginDip = 24;
  ContentRightMarginDip = 28;

var
  ScopePage: TWizardPage;
  ScopeText, ReadySummary: TNewStaticText;
  RemoveData: TNewCheckBox;
  Sidebar, AccentStrip: TPanel;
  Steps: array[0..4] of TNewStaticText;
  PersonalCleanupPending, UserInputCleanupPending, PersonalCleanupPrepared: Boolean;
  PersonalCleanupStaged: Boolean;
  PersonalCleanupCode: Integer;
  RemovalBusy: Boolean;
#ifndef UiPreview
  RemovalFinished: Boolean;
#endif
  RemovalExitCode: Integer;
  RemovalItem: String;

#include "OpenTPM-Wizard-Logo.iss"

function InstallRoot: String;
begin
#ifdef UiPreview
  Result := ExpandConstant('{commonpf64}\o_tpm');
#else
  Result := ExtractFileDir(ExpandConstant('{srcexe}'));
#endif
end;

function UserRemovalHelper: String;
begin
  Result := ExpandConstant('{tmp}\OpenTPM-User-Removal.exe');
end;

function CompletionText(Code: Integer): String;
begin
  if Code = 0 then Result := 'OpenTPM 已依您的需求移除。'
  else if Code = 3010 then
    Result := '輸入法註冊已移除；部分程式仍由其他應用程式使用，已安排於重新啟動後清理。' +
      '' + #13#10#13#10 + '請儲存工作後自行重新啟動 Windows，以完成解除安裝。'
  else if Code = 145 then Result := 'OpenTPM 的註冊與已安裝的程式檔已移除。'
  else Result := '解除安裝尚未完成。請保留解除安裝紀錄，並回報下方錯誤代碼。';
  if RemovalItem <> '' then
    Result := Result + #13#10#13#10 + '程式目錄仍留有下列項目，請確認內容。' + #13#10 +
      AddBackslash(InstallRoot) + RemovalItem;
end;

function CancelPersonalPreparation: Boolean;
#ifndef UiPreview
var
  Code: Integer;
#endif
begin
  Result := True;
#ifndef UiPreview
  if not PersonalCleanupStaged then Exit;
  Code := -1;
  Result := ExecAsOriginalUser(UserRemovalHelper, '/cancel-personal',
    ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
  if Result then begin
    PersonalCleanupStaged := False;
    PersonalCleanupPrepared := False;
  end;
#endif
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
#ifndef UiPreview
var
  Code: Integer;
  Output: TExecOutput;
  NativeRestart: Boolean;
  I: Integer;
#endif
begin
  Result := '';
  NeedsRestart := False;
#ifdef UiPreview
  Result := '介面預覽不執行解除安裝。';
  Exit;
#else
  if RemovalFinished and not UserInputCleanupPending and not PersonalCleanupPending then Exit;
  RemovalBusy := True;
  try
    if not RemovalFinished and PersonalCleanupStaged and not RemoveData.Checked then begin
      if not CancelPersonalPreparation then begin
        Result := '無法取消先前準備的個資清理工作，尚未開始移除程式。請保留紀錄並重試。';
        Exit;
      end;
    end;
    if not RemovalFinished then begin
      if not FileExists(InstallRoot + '\unins000.exe') then begin
        Result := '找不到此版本的解除安裝紀錄，尚未移除任何檔案。';
        Exit;
      end;
      Code := -1;
      if not Exec(UserRemovalHelper, '/validate-removal "' + InstallRoot + '"',
        ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then begin
        Result := '解除安裝目錄或註冊不符，尚未提升權限或移除檔案。請從原安裝目錄啟動此工具。';
        Exit;
      end;
      if RemoveData.Checked and not PersonalCleanupPrepared then begin
        Code := -1;
        if not ExecAsOriginalUser(UserRemovalHelper, '/prepare-personal',
          ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then begin
          PersonalCleanupStaged := Code = 4102;
          Result := '無法建立並驗證本帳號的個資清理重試工作，尚未開始移除程式。請保留紀錄並重試。';
          Exit;
        end;
        PersonalCleanupPrepared := True;
        PersonalCleanupStaged := True;
        RemoveData.Enabled := False;
      end;
      if not ShellExec('runas', InstallRoot + '\unins000.exe',
        '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG /OpenTPMWrapper=1', InstallRoot,
        SW_HIDE, ewWaitUntilTerminated, Code) then begin
        Result := '未取得解除安裝權限。程式與個人資料保留。';
        Exit;
      end;
      if (Code = 0) or (Code = 3010) then begin
        NativeRestart := Code = 3010;
        RemovalItem := '';
        if not ExecAndCaptureOutput(UserRemovalHelper, '/removal-status "' + InstallRoot + '" "' + ExpandConstant('{tmp}\removal-files.txt') + '"',
          ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, Code, Output) then Code := -1;
        if GetArrayLength(Output.StdOut) > 0 then begin
          RemovalItem := Output.StdOut[0];
          Log('REMOVAL_STATUS item=' + RemovalItem);
        end;
        for I := 0 to GetArrayLength(Output.StdErr) - 1 do Log(Output.StdErr[I]);
        if NativeRestart and ((Code = 0) or (Code = 145)) then Code := 3010;
        Log('REMOVAL_STATUS exit=' + IntToStr(Code));
      end;
      RemovalExitCode := Code;
      RemovalFinished := (Code = 0) or (Code = 3010) or (Code = 145);
      if not RemovalFinished then begin
        Result := CompletionText(Code) + #13#10 + '錯誤代碼：' + IntToStr(Code);
        Exit;
      end;
    end;
    UserInputCleanupPending := True;
    Code := -1;
    try
      UserInputCleanupPending := not ExecAsOriginalUser(UserRemovalHelper, '/remove-user-input',
        ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0);
    except
      UserInputCleanupPending := True;
    end;
    Log('USER_INPUT_REMOVAL exit=' + IntToStr(Code));
    if UserInputCleanupPending then begin
      Result := 'OpenTPM 程式移除已完成，但本帳號的輸入法清單尚未清理完成。請按「解除安裝」重試；若仍失敗，請保留解除安裝紀錄並回報。';
      Exit;
    end;
    if RemoveData.Checked or PersonalCleanupPrepared then begin
      Code := -1;
      try
        if not ExecAsOriginalUser(UserRemovalHelper, '/remove-personal',
          ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, Code) then Code := 1603;
      except
        Code := 1603;
      end;
      PersonalCleanupCode := Code;
      PersonalCleanupPending := Code <> 0;
      Log('PERSONAL_CLEANUP exit=' + IntToStr(Code));
      if PersonalCleanupPending and (Code <> 3010) and (Code <> 4101) then begin
        if Code = 4103 then
          Result := '解除安裝未完成。請在原帳號的 %LOCALAPPDATA% 確認名稱為 .o_tpm-migration- 加上 32 個十六進位字元的資料夾。舊版可能在其中留下詞庫與金鑰。請只刪除已確認的舊版副本；若是自己的資料夾，可重新命名。確認後請按「解除安裝」重試。'
        else Result := '程式已移除，但本帳號的個人資料尚未清除完成。請按「解除安裝」重試；不能視為安全清理已完成。';
        Exit;
      end;
      if not PersonalCleanupPending then begin
        PersonalCleanupPrepared := False;
        PersonalCleanupStaged := False;
      end;
    end;
  finally
    RemovalBusy := False;
  end;
#endif
end;

function GetCustomSetupExitCode: Integer;
begin
  if UserInputCleanupPending then Result := 1603
  else if PersonalCleanupPending then begin
    if (PersonalCleanupCode = 3010) or (PersonalCleanupCode = 4101) then Result := PersonalCleanupCode
    else Result := 1603;
  end
  else Result := RemovalExitCode;
end;

function PersonalCleanupText: String;
begin
  if PersonalCleanupCode = 4101 then
    Result := '個人資料清理未完成：仍有金鑰檔尚未移除，不能視為殘留資料已無法解密。'
  else if PersonalCleanupCode = 3010 then
    Result := '個人資料清理未完成：目前管理目錄內的金鑰檔已移除，但仍有資料或目錄未能刪除。'
  else Result := '個人資料清理未完成，請保留解除安裝紀錄並重試。';
  if (PersonalCleanupCode = 3010) or (PersonalCleanupCode = 4101) then
    Result := Result + #13#10#13#10 + '已驗證本帳號的清理重試工作。請儲存工作並重新啟動 Windows，再以原帳號登入以繼續清理。清理通過檢查前，必要工具與重試工作會保留。';
end;

function FinishedRemovalText: String;
begin
  if not PersonalCleanupPending then begin
    Result := CompletionText(RemovalExitCode);
    Exit;
  end;
  Result := PersonalCleanupText + #13#10#13#10;
  if (RemovalExitCode = 0) and (RemovalItem = '') then
    Result := Result + '輸入法註冊與主程式移除步驟已完成，個人資料仍待清理。'
  else Result := Result + CompletionText(RemovalExitCode);
end;

function DataChoice: String;
begin
  if RemoveData.Checked then
    Result := '刪除 OpenTPM 管理的個人詞庫與個人設定'
  else
    Result := '保留 OpenTPM 管理的個人詞庫與個人設定';
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := 'OpenTPM 輸入法註冊、程式及開始功能表捷徑' +
    NewLine + NewLine + DataChoice;
end;

procedure UpdateReadyDisplay;
begin
  ReadySummary.SetBounds(WizardForm.ReadyMemo.Left, WizardForm.ReadyMemo.Top,
    WizardForm.ReadyMemo.Width, WizardForm.ReadyMemo.Height);
  ReadySummary.Caption := WizardForm.ReadyMemo.Text;
  WizardForm.AdjustLabelHeight(ReadySummary);
  ReadySummary.Visible := ReadySummary.Height <= WizardForm.ReadyMemo.Height;
  WizardForm.ReadyMemo.Visible := not ReadySummary.Visible;
end;

function StepIndex(PageID: Integer): Integer;
begin
  Result := -1;
  if PageID = wpWelcome then Result := 0
  else if PageID = ScopePage.ID then Result := 1
  else if PageID = wpReady then Result := 2
  else if (PageID = wpPreparing) or (PageID = wpInstalling) then Result := 3
  else if PageID = wpFinished then Result := 4;
end;

procedure CancelButtonClick(CurPageID: Integer; var Cancel, Confirm: Boolean);
begin
  Cancel := not RemovalBusy;
  Confirm := False;
#ifndef UiPreview
  if Cancel and PersonalCleanupStaged and not RemovalFinished then begin
    if not CancelPersonalPreparation then begin
      Cancel := False;
      SuppressibleMsgBox('無法取消個資清理重試工作。請保留紀錄並重試，尚未宣告解除安裝完成。', mbError, MB_OK, IDOK);
    end;
  end;
#endif
end;

procedure CurPageChanged(CurPageID: Integer);
var
  I, HeightChange: Integer;
begin
  for I := 0 to 4 do begin
    Steps[I].Font.Color := clBlack;
    Steps[I].Font.Style := [];
    if I = StepIndex(CurPageID) then begin
      Steps[I].Font.Color := clBlack;
      Steps[I].Font.Style := [fsBold];
    end;
  end;
  Sidebar.BringToFront;
  if CurPageID = wpReady then begin
    WizardForm.PageNameLabel.Caption := '確認解除安裝';
    WizardForm.PageDescriptionLabel.Caption := '';
    UpdateReadyDisplay;
    WizardForm.NextButton.Caption := SetupMessage(msgButtonInstall);
  end
  else if CurPageID = wpFinished then begin
    WizardForm.NextButton.Caption := SetupMessage(msgButtonFinish);
    WizardForm.FinishedLabel.Caption := FinishedRemovalText;
    if PersonalCleanupPending then begin
      WizardForm.FinishedHeadingLabel.Caption := '解除安裝未完成：個人資料待清理';
    end
    else if RemovalExitCode = 3010 then
      WizardForm.FinishedHeadingLabel.Caption := '需要重新啟動以完成解除安裝'
    else if RemovalItem <> '' then WizardForm.FinishedHeadingLabel.Caption := '程式目錄仍有保留項目';
    WizardForm.AdjustLabelHeight(WizardForm.FinishedHeadingLabel);
    WizardForm.FinishedLabel.Top := WizardForm.FinishedHeadingLabel.Top +
      WizardForm.FinishedHeadingLabel.Height + ScaleY(16);
    WizardForm.AdjustLabelHeight(WizardForm.FinishedLabel);
  end
  else
    WizardForm.NextButton.Caption := SetupMessage(msgButtonNext);
  if (CurPageID <> wpWelcome) and (CurPageID <> wpFinished) then begin
    WizardForm.PageNameLabel.Width := WizardForm.MainPanel.ClientWidth -
      WizardForm.PageNameLabel.Left - ScaleX(ContentRightMarginDip);
    WizardForm.AdjustLabelHeight(WizardForm.PageNameLabel);
    WizardForm.PageDescriptionLabel.Left := WizardForm.PageNameLabel.Left;
    WizardForm.PageDescriptionLabel.Width := WizardForm.PageNameLabel.Width;
    WizardForm.PageDescriptionLabel.WordWrap := True;
    WizardForm.PageDescriptionLabel.Top := WizardForm.PageNameLabel.Top +
      WizardForm.PageNameLabel.Height + ScaleY(16);
    WizardForm.AdjustLabelHeight(WizardForm.PageDescriptionLabel);
    HeightChange := WizardForm.PageDescriptionLabel.Top +
      WizardForm.PageDescriptionLabel.Height + ScaleY(12) - WizardForm.MainPanel.Height;
    if HeightChange > 0 then begin
      WizardForm.MainPanel.Height := WizardForm.MainPanel.Height + HeightChange;
      WizardForm.Bevel1.Top := WizardForm.MainPanel.Top + WizardForm.MainPanel.Height;
      WizardForm.InnerNotebook.Top := WizardForm.InnerNotebook.Top + HeightChange;
      WizardForm.InnerNotebook.Height := WizardForm.InnerNotebook.Height - HeightChange;
    end;
  end;
#ifdef UiPreview
  if CurPageID = wpPreparing then begin
    if WizardForm.PageNameLabel.Caption <> '準備移除程式' then
      RaiseException('Removal preparation heading regression.');
    if WizardForm.PageDescriptionLabel.Caption <>
      '移除程式準備將 Open TyPing Machine 從你的電腦移除。' then
      RaiseException('Removal preparation description regression.');
    if WizardForm.PageDescriptionLabel.Top - WizardForm.PageNameLabel.Top -
      WizardForm.PageNameLabel.Height < ScaleY(16) then
      RaiseException('Removal heading and description overlap.');
    if WizardForm.PageDescriptionLabel.Top + WizardForm.PageDescriptionLabel.Height >
      WizardForm.MainPanel.ClientHeight then
      RaiseException('Removal description is clipped by the header panel.');
    Log('REMOVAL_HEADER_LAYOUT_PASS gap=' +
      IntToStr(WizardForm.PageDescriptionLabel.Top - WizardForm.PageNameLabel.Top -
        WizardForm.PageNameLabel.Height) + ' description_height=' +
      IntToStr(WizardForm.PageDescriptionLabel.Height) + ' header_height=' +
      IntToStr(WizardForm.MainPanel.Height));
  end;
#endif
end;

procedure InitializeWizard;
var
  I, HeightChange: Integer;
#ifndef UiPreview
  Code: Integer;
#endif
  Captions: array[0..4] of String;
begin
  WizardForm.InnerNotebook.Left := ScaleX(168);
  WizardForm.InnerNotebook.Width := WizardForm.ClientWidth -
    WizardForm.InnerNotebook.Left - ScaleX(ContentRightMarginDip);
  WizardForm.MainPanel.Left := ScaleX(160);
  WizardForm.MainPanel.Width := WizardForm.ClientWidth - ScaleX(160);
  WizardForm.ReadyLabel.Visible := False;
  HeightChange := WizardForm.ReadyMemo.Top - WizardForm.ReadyLabel.Top;
  WizardForm.ReadyMemo.Top := WizardForm.ReadyLabel.Top;
  WizardForm.ReadyMemo.Height := WizardForm.ReadyMemo.Height + HeightChange;
  WizardForm.ReadyMemo.WordWrap := True;
  WizardForm.ReadyMemo.ScrollBars := ssVertical;
  WizardForm.ReadyMemo.BorderStyle := bsNone;
  ReadySummary := TNewStaticText.Create(WizardForm);
  ReadySummary.Parent := WizardForm.ReadyMemo.Parent;
  ReadySummary.AutoSize := False;
  ReadySummary.WordWrap := True;
  ReadySummary.ShowAccelChar := False;
  ReadySummary.Font.Assign(WizardForm.ReadyMemo.Font);
  ReadySummary.Visible := False;
  ScopePage := CreateCustomPage(wpWelcome, '請確認要移除的項目', '');
  ScopeText := TNewStaticText.Create(WizardForm);
  ScopeText.Parent := ScopePage.Surface;
  ScopeText.AutoSize := False;
  ScopeText.WordWrap := True;
  ScopeText.ShowAccelChar := False;
  ScopeText.SetBounds(0, 0, ScopePage.SurfaceWidth, ScaleY(100));
  ScopeText.Caption := 'Open Typing Machine 所在位置：' + #13#10 +
    InstallRoot + #13#10#13#10 +
    '本程式將移除輸入法的註冊、本帳號的輸入法清單項目、程式檔案及開始功能表捷徑。' + #13#10#13#10 +
    '個人詞庫、音效及設定預設保留。若勾選下方選項，只刪除本帳號由 OpenTPM 管理的個人資料；其他帳號與外部原始 .cin 保留。';
  WizardForm.AdjustLabelHeight(ScopeText);
  RemoveData := TNewCheckBox.Create(WizardForm);
  RemoveData.Parent := ScopePage.Surface;
  RemoveData.SetBounds(0, ScopeText.Top + ScopeText.Height + ScaleY(20),
    ScopePage.SurfaceWidth, ScaleY(24));
  RemoveData.Caption := '同時移除本帳號的詞庫、音效與個人設定 (&D)';
  RemoveData.Checked := False;
  RemoveData.AllowGrayed := False;
  RemoveData.TabStop := True;
  WizardForm.WizardBitmapImage.Visible := False;
  WizardForm.WizardBitmapImage2.Visible := False;
  WizardForm.WizardSmallBitmapImage.Visible := False;
  WizardForm.WelcomeLabel1.Left := ScaleX(180);
  WizardForm.WelcomeLabel1.Width := WizardForm.ClientWidth - ScaleX(208);
  WizardForm.WelcomeLabel2.Left := ScaleX(180);
  WizardForm.WelcomeLabel2.Width := WizardForm.WelcomeLabel1.Width;
  WizardForm.WelcomeLabel1.Caption := SetupMessage(msgWelcomeLabel1);
  WizardForm.AdjustLabelHeight(WizardForm.WelcomeLabel1);
  if WizardForm.WelcomeLabel2.Top < WizardForm.WelcomeLabel1.Top +
    WizardForm.WelcomeLabel1.Height + ScaleY(16) then
    WizardForm.WelcomeLabel2.Top := WizardForm.WelcomeLabel1.Top +
      WizardForm.WelcomeLabel1.Height + ScaleY(16);
  WizardForm.WelcomeLabel2.Caption := SetupMessage(msgWelcomeLabel2);
  WizardForm.AdjustLabelHeight(WizardForm.WelcomeLabel2);
  WizardForm.FinishedHeadingLabel.Left := ScaleX(180);
  WizardForm.FinishedHeadingLabel.Width := WizardForm.WelcomeLabel1.Width;
  WizardForm.FinishedLabel.Left := ScaleX(180);
  WizardForm.FinishedLabel.Width := WizardForm.InnerNotebook.Width - ScaleX(12);
  WizardForm.WelcomeLabel1.StyleElements := [seClient, seBorder];
  WizardForm.WelcomeLabel1.Font.Color := UninstallAccent;
  WizardForm.PageNameLabel.StyleElements := [seClient, seBorder];
  WizardForm.PageNameLabel.Font.Assign(WizardForm.WelcomeLabel1.Font);
  WizardForm.PageNameLabel.Font.Color := UninstallAccent;
  WizardForm.AdjustLabelHeight(WizardForm.PageNameLabel);
  WizardForm.FinishedHeadingLabel.StyleElements := [seClient, seBorder];
  WizardForm.FinishedHeadingLabel.Font.Assign(WizardForm.WelcomeLabel1.Font);
  WizardForm.FinishedHeadingLabel.Font.Color := UninstallAccent;
  PaintWizardLogo(SurfaceBackground, LogoOpacity,
    WizardForm.OuterNotebook.ClientWidth - ScaleX(LogoMarginDip) - ScaleX(LogoSizeDip),
    WizardForm.OuterNotebook.ClientHeight - ScaleY(LogoMarginDip) - ScaleX(LogoSizeDip),
    ScaleX(LogoSizeDip));
  Sidebar := TPanel.Create(WizardForm);
  Sidebar.Parent := WizardForm;
  Sidebar.SetBounds(0, 0, ScaleX(156), WizardForm.CancelButton.Top - ScaleY(12));
  Sidebar.BevelOuter := bvNone;
  Sidebar.StyleElements := [];
  Sidebar.ParentBackground := False;
  Sidebar.Color := SidebarBackground;
  AccentStrip := TPanel.Create(WizardForm);
  AccentStrip.Parent := Sidebar;
  AccentStrip.SetBounds(0, 0, ScaleX(4), Sidebar.Height);
  AccentStrip.BevelOuter := bvNone;
  AccentStrip.StyleElements := [];
  AccentStrip.ParentBackground := False;
  AccentStrip.Color := StripBackground;
  Captions[0] := '歡迎';
  Captions[1] := '移除範圍';
  Captions[2] := '確認解除安裝';
  Captions[3] := '解除安裝';
  Captions[4] := '完成';
  for I := 0 to 4 do begin
    Steps[I] := TNewStaticText.Create(WizardForm);
    Steps[I].Parent := Sidebar;
    Steps[I].StyleElements := [seClient, seBorder];
    Steps[I].SetBounds(ScaleX(12), ScaleY(25 + I * 34), ScaleX(138), ScaleY(30));
    Steps[I].AutoSize := False;
    Steps[I].WordWrap := True;
    Steps[I].Caption := Captions[I];
  end;
#ifdef UiPreview
  if WizardSilent then Abort;
#endif
#ifndef UiPreview
  ExtractTemporaryFile('OpenTPM-User-Removal.exe');
  ExtractTemporaryFile('removal-files.txt');
  if CompareText(GetSHA256OfFile(UserRemovalHelper), '{#HelperSHA256}') <> 0 then Abort;
  Code := -1;
  if not ExecAsOriginalUser(UserRemovalHelper, '/preflight-user-removal', ExpandConstant('{tmp}'),
    SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then begin
    SuppressibleMsgBox('請從原登入帳號的一般桌面啟動解除安裝程式，以便清理正確帳號的輸入法清單。', mbError, MB_OK, IDOK);
    Abort;
  end;
#endif
end;
