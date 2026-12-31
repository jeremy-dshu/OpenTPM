; RC1 production installer. The approved preview remains unchanged.
#define OPENTPM_INNO_VERSION
#include "..\..\Loaders\Windows-TSF\KeyKeyTSF\OpenTPMVersion.h"
#ifndef SetupOutput
  #define SetupOutput "build"
#endif
#ifndef PackageRoot
  #error Supply the verified PackageRoot.
#endif
#ifndef HelperSHA256
  #error Supply the verified helper SHA256.
#endif
#ifndef UpgradePlanSHA256
  #error Supply the verified upgrade plan SHA256.
#endif
#define SetupUpgradeSupport
#ifdef RollbackFixture
  #ifndef FixtureRoot
    #error Supply a unique isolated FixtureRoot.
  #endif
#endif
#define PreviewBackground "$F0F0F0"

[Setup]
#ifdef UpgradeFixtureNonce
AppId=OpenTPM-Upgrade-Fixture-{#UpgradeFixtureNonce}
#else
#ifdef RollbackFixture
AppId=OpenTPM111-Installer-Rollback-Fixture
#else
AppId={{A6036370-61BE-46CB-ACCA-F69C252AE823}
#endif
#endif
AppName=Open Typing Machine
AppVersion={#OPENTPM_VERSION_TEXT}
AppVerName=Open Typing Machine {#OPENTPM_VERSION_TEXT}
VersionInfoVersion={#OPENTPM_VERSION_TEXT}
InfoBeforeFile=ReleaseNotices\INSTALL-NOTICE.txt
DefaultDirName={commonpf64}\o_tpm
#ifdef UiPreview
CreateAppDir=no
Uninstallable=no
CreateUninstallRegKey=no
#else
Uninstallable=yes
UninstallDisplayIcon={app}\OpenTPM.ico
#endif
DisableDirPage=yes
DefaultGroupName=OpenTPM
ArchitecturesInstallIn64BitMode=x64os
CloseApplications=no
AllowCancelDuringInstall=yes
RestartApplications=no
RestartIfNeededByRun=no
SetupMutex=Global\OpenTPM-RC1-Install,OpenTPM-RC1-Install
DisableProgramGroupPage=yes
DisableWelcomePage=no
DisableReadyPage=no
#if defined(UiPreview) || defined(RollbackFixture)
PrivilegesRequired=lowest
#else
PrivilegesRequired=admin
#endif
MinVersion=10.0
ArchitecturesAllowed=x64os
WizardStyle=modern
WizardSizePercent=135,110
WizardBackColor={#PreviewBackground}
SetupIconFile=Assets\OpenTPM.ico
WizardSmallImageFile=Assets\OpenTPM-logo.png
OutputDir={#SetupOutput}
#ifdef UiPreview
OutputBaseFilename=OpenTPM-Setup-RC1-UI-Preview
#else
#ifdef UpgradeResumePackage
OutputBaseFilename=OpenTPM-Upgrade-Resume
#elif defined(RollbackFixture)
OutputBaseFilename=OpenTPM-Setup-Rollback-Fixture
#else
OutputBaseFilename=OpenTPM-Setup-{#OPENTPM_VERSION_TEXT}
#endif
#endif
Compression=lzma2
SolidCompression=yes
UsePreviousAppDir=yes
UsePreviousGroup=yes
UsePreviousSetupType=no
UninstallLogMode=append
SetupLogging=yes

[Languages]
Name: "zhTW"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"

[Messages]
SetupWindowTitle=Open Typing Machine 安裝程序
WelcomeLabel1=歡迎使用 Open Typing Machine 安裝程序
WelcomeLabel2=您可以選擇安裝位置、本帳號要啟用的輸入方式及通用輸入的 .cin 檔案。
ClickNext=請按「下一步」繼續，或按「取消」結束安裝程式。
WizardInfoBefore=開放原始碼與第三方聲明
InfoBeforeLabel=請閱讀以下開放原始碼與第三方聲明摘要。
InfoBeforeClickLabel=請按「下一步」繼續。
ReadyLabel1=已準備好安裝 Open Typing Machine。
ReadyLabel2a=請確認下列選擇：
FinishedHeadingLabel=安裝完成
FinishedLabelNoIcons=感謝您使用本程式，如果發現任何錯誤，請不吝來信通知。

[Types]
Name: "default"; Description: "預設安裝"
Name: "custom"; Description: "自訂選擇"; Flags: iscustom

[Components]
Name: "core"; Description: "OpenTPM 主程式（必要）"; Types: default custom; Flags: fixed
Name: "easy"; Description: "輕鬆詞庫"; Types: default
Name: "cangjie"; Description: "全字庫倉頡"
Name: "generic"; Description: "通用輸入（自行提供 .cin）"

#ifndef UiPreview
[Dirs]
; Adopt empty directories left by older uninstallers. Inno removes them only when empty.
Name: "{app}"; Flags: uninsalwaysuninstall
Name: "{app}\x86"; Flags: uninsalwaysuninstall
Name: "{app}\x64"; Flags: uninsalwaysuninstall
Name: "{app}\cnscj"; Flags: uninsalwaysuninstall
Name: "{app}\effect"; Flags: uninsalwaysuninstall
Name: "{app}\licenses"; Flags: uninsalwaysuninstall
Name: "{app}\easy"; Flags: uninsalwaysuninstall
Name: "{app}\easy\LICENSES"; Flags: uninsalwaysuninstall
Name: "{app}\easy\upstream"; Flags: uninsalwaysuninstall

[Files]
Source: "{#PackageRoot}\x86\KeyKeyTSF.dll"; DestDir: "{app}\x86"; Flags: ignoreversion uninsrestartdelete; Check: FreshInstallation
Source: "{#PackageRoot}\x64\KeyKeyTSF.dll"; DestDir: "{app}\x64"; Flags: ignoreversion uninsrestartdelete; Check: FreshInstallation
Source: "{#PackageRoot}\Cininput.exe"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete; Check: UpgradeNeedsFile
Source: "{#PackageRoot}\OpenTPMUserSetup.exe"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete; Check: UpgradeNeedsFile
Source: "{#PackageRoot}\runtime\*.dll"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete; Check: UpgradeNeedsFile
Source: "{#PackageRoot}\OpenTPM-Uninstall.exe"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete; Check: UpgradeNeedsFile
Source: "{#PackageRoot}\OpenTPM-InputMethods.exe"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete; Check: UpgradeNeedsFile
Source: "Assets\OpenTPM.ico"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete; Check: UpgradeNeedsFile
Source: "{#PackageRoot}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion uninsrestartdelete recursesubdirs createallsubdirs; Check: UpgradeNeedsFile
; Shared built-in assets remain available when this account removes an entry.
Source: "{#PackageRoot}\easy\*"; DestDir: "{app}\easy"; Flags: ignoreversion uninsrestartdelete recursesubdirs createallsubdirs; Check: UpgradeNeedsFile
Source: "{#PackageRoot}\cnscj\*"; DestDir: "{app}\cnscj"; Flags: ignoreversion uninsrestartdelete recursesubdirs createallsubdirs; Check: UpgradeNeedsFile
#ifndef RollbackFixture
Source: "{win}\Media\Windows Critical Stop.wav"; DestDir: "{app}\effect"; Flags: external skipifsourcedoesntexist ignoreversion uninsrestartdelete; Check: FreshInstallation
#endif
; The last file callback runs before Inno's uninstall-log commit boundary.
Source: "{#PackageRoot}\installation.ini"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete; Check: UpgradeNeedsFile; AfterInstall: InstallParticipants
Source: "{#PackageRoot}\upgrade-files.txt"; DestName: "OpenTPM-Upgrade-Files.txt"; Flags: dontcopy
Source: "{#PackageRoot}\OpenTPMUserSetup.exe"; DestName: "OpenTPM-User-Transaction.exe"; Flags: dontcopy
Source: "{#PackageRoot}\x86\KeyKeyTSF.dll"; DestName: "OpenTPM-Rollback-x86.dll"; Flags: dontcopy
Source: "{#PackageRoot}\x64\KeyKeyTSF.dll"; DestName: "OpenTPM-Rollback-x64.dll"; Flags: dontcopy
#if defined(UpgradeResumeSource) && !defined(UiPreview)
Source: "{#UpgradeResumeSource}"; DestName: "OpenTPM-Resume.exe"; Flags: dontcopy
#endif

[Icons]
Name: "{code:MenuFolder}\由檔案更新.cin"; Filename: "{app}\Cininput.exe"; Parameters: "/update"; WorkingDir: "{app}"; IconFilename: "{app}\Cininput.exe"; Check: FreshInstallation
Name: "{code:MenuFolder}\新增／移除輸入法"; Filename: "{app}\OpenTPM-InputMethods.exe"; WorkingDir: "{app}"; IconFilename: "{app}\OpenTPM-InputMethods.exe"; Check: FreshInstallation; AfterInstall: FinishShortcutStage
#ifdef RollbackFixture
[Registry]
Root: HKCU; Subkey: "Software\OpenTPM\InstallerRollbackFixture111\NativeJournal"; ValueType: string; ValueName: "Owned"; ValueData: "fixture"; Flags: uninsdeletekey; Check: FreshInstallation; AfterInstall: FinishRegistryStage
#endif
#endif

[Code]
const
  SurfaceBackground = {#PreviewBackground};
  SidebarBackground = $00E6E6E6;
  CaptionColor = $00D9C9B8; { Silver-blue titanium #B8C9D9; Windows COLORREF is BGR. }
  LogoOpacity = 38; { 15% opacity, approximately 85% transparent. }
  LogoSizeDip = 168;
  LogoMarginDip = 24;
  ContentRightMarginDip = 28;

var
  InstallPathPage: TInputDirWizardPage;
  GenericCinPage: TInputFileWizardPage;
  ReadySummary: TNewStaticText;
  StartMenuPage: TInputQueryWizardPage;
  Sidebar: TPanel;
  Steps: array[0..8] of TNewStaticText;

#include "OpenTPM-Setup-Transaction.iss"

#include "OpenTPM-Wizard-Logo.iss"
function DwmSetWindowAttribute(WindowHandle: HWND; Attribute: Cardinal;
  var Value: Cardinal; ValueSize: Cardinal): Integer;
  external 'DwmSetWindowAttribute@dwmapi.dll stdcall';

procedure ApplyCaptionColor;
var
  Color: Cardinal;
  ResultCode: Integer;
begin
  Color := CaptionColor;
  { DWMWA_CAPTION_COLOR (35), supported by Windows 11; older Windows keeps its default. }
  ResultCode := DwmSetWindowAttribute(WizardForm.Handle, 35, Color, 4);
  Log('PREVIEW_CAPTION_COLOR color=' + IntToStr(Color) + ' result=' + IntToStr(ResultCode));
end;

function ValidCinChoice(const FileName: String): Boolean;
begin
  { Path selection only; real import must still use Cininput validation. }
  Result := (CompareText(ExtractFileExt(FileName), '.cin') = 0) and
    FileExists(FileName);
end;

function ValidGroupName(const Value: String): Boolean;
var
  I: Integer;
begin
  Result := (Trim(Value) <> '') and (Value <> '.') and (Value <> '..');
  for I := 1 to Length(Value) do
    if (Ord(Value[I]) < 32) or (Pos(Value[I], '\/:*?"<>|') > 0) then
      Result := False;
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  if UpgradeMode then begin
    Result := (PageID = InstallPathPage.ID) or (PageID = wpSelectComponents) or
      (PageID = GenericCinPage.ID) or (PageID = StartMenuPage.ID);
    Exit;
  end;
  Result := (PageID = GenericCinPage.ID) and
    not WizardIsComponentSelected('generic');
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := False;
  if (CurPageID = InstallPathPage.ID) and
     (Trim(InstallPathPage.Values[0]) = '') then
    MsgBox('請指定 Program Files 下的安裝位置。', mbError, MB_OK)
  else if (CurPageID = GenericCinPage.ID) and
          WizardIsComponentSelected('generic') and
          not ValidCinChoice(GenericCinPage.Values[0]) then
    MsgBox('請選擇現有的 UTF-8 .cin 檔案，安裝時會驗證內容；原檔會保留。', mbError, MB_OK)
  else if (CurPageID = StartMenuPage.ID) and
          not ValidGroupName(StartMenuPage.Values[0]) then
    MsgBox('請輸入開始功能表資料夾名稱，不可包含路徑分隔符號或無效字元。', mbError, MB_OK)
  else begin
    WizardForm.DirEdit.Text := InstallPathPage.Values[0];
    WizardForm.GroupEdit.Text := StartMenuPage.Values[0];
    Result := True;
  end;
#ifdef UiPreview
  if CurPageID = wpReady then Abort;
#endif
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  if UpgradeMode then begin
    Result := '直接升級 OpenTPM 至 {#OPENTPM_VERSION_TEXT}' + NewLine + NewLine +
      '程式安裝位置：' + NewLine + Space + UpgradeDirectory + NewLine + NewLine +
      '保留目前帳號的輸入方式、個人詞庫、音效與設定。' + NewLine +
      '開始功能表資料夾：' + Space + UpgradeGroup;
    Exit;
  end;
  Result := '程式安裝位置：' + NewLine + Space + InstallPathPage.Values[0] +
    NewLine + NewLine + MemoComponentsInfo + NewLine + NewLine +
    '開始功能表資料夾：' + NewLine + Space + StartMenuPage.Values[0];
  if WizardIsComponentSelected('generic') then
    Result := Result + NewLine + NewLine + '通用輸入 .cin：' + NewLine +
      Space + GenericCinPage.Values[0] + NewLine + Space + '原始檔案保持不變';
end;

procedure UpdateReadyDisplay;
begin
  ReadySummary.SetBounds(WizardForm.ReadyMemo.Left, WizardForm.ReadyMemo.Top,
    WizardForm.ReadyMemo.Width, WizardForm.ReadyMemo.Height);
  ReadySummary.Caption := WizardForm.ReadyMemo.Text;
  WizardForm.AdjustLabelHeight(ReadySummary);
  ReadySummary.Visible := ReadySummary.Height <= WizardForm.ReadyMemo.Height;
  { Only genuinely long summaries need scrolling; keep all their text accessible. }
  WizardForm.ReadyMemo.Visible := not ReadySummary.Visible;
end;

function StepIndex(PageID: Integer): Integer;
begin
  Result := -1;
  if PageID = wpWelcome then Result := 0
  else if PageID = wpInfoBefore then Result := 1
  else if PageID = InstallPathPage.ID then Result := 2
  else if PageID = wpSelectComponents then Result := 3
  else if PageID = GenericCinPage.ID then Result := 4
  else if PageID = StartMenuPage.ID then Result := 5
  else if PageID = wpReady then Result := 6
  else if PageID = wpInstalling then Result := 7
  else if PageID = wpFinished then Result := 8;
end;

procedure CurPageChanged(CurPageID: Integer);
var
  I, Row: Integer;
begin
  ApplyCaptionColor;
  if (CurPageID = wpFinished) and UpgradeMode then begin
    if not UpgradeCommitted or (UpgradeExitCode = 1603) then begin
      WizardForm.FinishedHeadingLabel.Caption := '升級未完成';
      WizardForm.FinishedLabel.Caption := '請關閉此精靈，讓程式恢復舊版本，並保留升級紀錄。';
      Steps[8].Caption := '未完成';
    end else if UpgradeExitCode = 4104 then begin
      WizardForm.FinishedHeadingLabel.Caption := '升級完成，備份清理待處理';
      WizardForm.FinishedLabel.Caption := '新版已保留，但升級備份尚未清理完成。請保留紀錄並回報，勿重複安裝。';
      Steps[8].Caption := '待清理';
    end else begin
      WizardForm.FinishedHeadingLabel.Caption := '升級完成';
      WizardForm.FinishedLabel.Caption := 'OpenTPM 已更新至 {#OPENTPM_VERSION_TEXT}，既有輸入方式、個人詞庫、音效與設定已保留。';
    end;
    WizardForm.AdjustLabelHeight(WizardForm.FinishedHeadingLabel);
    WizardForm.FinishedLabel.Top := WizardForm.FinishedHeadingLabel.Top +
      WizardForm.FinishedHeadingLabel.Height + ScaleY(18);
  end;
  Row := 0;
  for I := 0 to 8 do begin
    Steps[I].Visible := (I <> 4) or WizardIsComponentSelected('generic');
    if UpgradeMode then Steps[I].Visible := (I < 2) or (I > 5);
    if Steps[I].Visible then begin
      Steps[I].Top := ScaleY(25 + Row * 34);
      Row := Row + 1;
    end;
    Steps[I].Font.Color := clGrayText;
    Steps[I].Font.Style := [];
    if I = StepIndex(CurPageID) then begin
      Steps[I].Font.Color := clWindowText;
      Steps[I].Font.Style := [fsBold];
    end;
  end;
  Sidebar.BringToFront;
  if CurPageID = wpReady then begin
    UpdateReadyDisplay;
    WizardForm.NextButton.Caption := SetupMessage(msgButtonInstall);
  end
  else if CurPageID <> wpFinished then
    WizardForm.NextButton.Caption := SetupMessage(msgButtonNext);
end;

procedure InitializeWizard;
var
  I, HeightChange: Integer;
  Captions: array[0..8] of String;
begin
  DetectUpgrade;
  { The logo is background decoration, not a separate layout column. }
  WizardForm.InnerNotebook.Left := ScaleX(168);
  WizardForm.InnerNotebook.Width := WizardForm.ClientWidth -
    WizardForm.InnerNotebook.Left - ScaleX(ContentRightMarginDip);
  { Keep the existing selection box from covering the background artwork. }
  WizardForm.ComponentsList.Width := WizardForm.ClientWidth - ScaleX(380);
  WizardForm.TypesCombo.Width := WizardForm.ComponentsList.Width;
  WizardForm.SelectComponentsLabel.Caption := '請勾選本帳號要顯示的輸入方式；共用內建詞庫會保留，以便日後加回。';
  WizardForm.MainPanel.Left := ScaleX(160);
  WizardForm.MainPanel.Width := WizardForm.ClientWidth - ScaleX(160);
  HeightChange := WizardForm.AdjustLabelHeight(WizardForm.SelectComponentsLabel);
  WizardForm.TypesCombo.Top := WizardForm.TypesCombo.Top + HeightChange;
  WizardForm.IncTopDecHeight(WizardForm.ComponentsList, HeightChange);
  HeightChange := WizardForm.AdjustLabelHeight(WizardForm.ReadyLabel);
  WizardForm.IncTopDecHeight(WizardForm.ReadyMemo, HeightChange);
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
  InstallPathPage := CreateInputDirPage(wpInfoBefore, '安裝位置',
    '選擇程式安裝位置', '', False, '');
  InstallPathPage.Add('安裝資料夾：');
#ifdef RollbackFixture
  InstallPathPage.Values[0] := '{#FixtureRoot}\app';
#else
  InstallPathPage.Values[0] := ExpandConstant('{commonpf64}\o_tpm');
#endif
  if UpgradeMode then InstallPathPage.Values[0] := UpgradeDirectory;
  WizardForm.DirEdit.Text := InstallPathPage.Values[0];
  GenericCinPage := CreateInputFilePage(wpSelectComponents, '通用輸入 .cin',
    '指定通用輸入使用的表格', '');
  GenericCinPage.Add('.cin 檔案位置：', 'CIN 表格 (*.cin)|*.cin', '.cin');
  StartMenuPage := CreateInputQueryPage(GenericCinPage.ID, '開始功能表資料夾名稱',
    '設定捷徑的資料夾名稱', '本 OpenTPM 平台將會在「開始」資料夾建立捷徑。');
  StartMenuPage.Add('資料夾名稱：', False);
  StartMenuPage.Values[0] := 'OpenTPM';
  if UpgradeMode then StartMenuPage.Values[0] := UpgradeGroup;
  WizardSelectComponents('core,easy,!cangjie,!generic');
  WizardForm.WizardBitmapImage.Visible := False;
  WizardForm.WizardBitmapImage2.Visible := False;
  WizardForm.WizardSmallBitmapImage.Visible := False;
  WizardForm.WelcomeLabel1.Left := ScaleX(180);
  WizardForm.WelcomeLabel1.Width := WizardForm.ClientWidth - ScaleX(192);
  WizardForm.WelcomeLabel2.Left := ScaleX(180);
  WizardForm.WelcomeLabel2.Width := WizardForm.WelcomeLabel1.Width;
  WizardForm.WelcomeLabel1.Caption := SetupMessage(msgWelcomeLabel1);
  if UpgradeMode then begin
    WizardForm.WelcomeLabel1.Caption := '歡迎升級 OpenTPM';
    WizardForm.WelcomeLabel2.Caption := '將在原位置更新程式，保留既有輸入方式、個人詞庫、音效與設定。';
    WizardForm.ReadyLabel.Caption := '已準備好升級 OpenTPM。';
  end;
  WizardForm.WelcomeLabel1.Height := 0;
  WizardForm.AdjustLabelHeight(WizardForm.WelcomeLabel1);
  { Use the welcome heading as the font and position reference on every page. }
  WizardForm.PageNameLabel.Font.Assign(WizardForm.WelcomeLabel1.Font);
  WizardForm.PageNameLabel.SetBounds(
    WizardForm.WelcomeLabel1.Left - WizardForm.MainPanel.Left,
    WizardForm.OuterNotebook.Top + WizardForm.WelcomeLabel1.Top - WizardForm.MainPanel.Top,
    WizardForm.WelcomeLabel1.Width, WizardForm.WelcomeLabel1.Height);
  WizardForm.PageDescriptionLabel.Left := WizardForm.PageNameLabel.Left;
  WizardForm.PageDescriptionLabel.Width := WizardForm.PageNameLabel.Width;
  WizardForm.PageDescriptionLabel.Top := WizardForm.PageNameLabel.Top +
    WizardForm.PageNameLabel.Height + ScaleY(8);
  HeightChange := WizardForm.PageDescriptionLabel.Top +
    WizardForm.PageDescriptionLabel.Height + ScaleY(12) - WizardForm.MainPanel.Height;
  if HeightChange > 0 then begin
    WizardForm.MainPanel.Height := WizardForm.MainPanel.Height + HeightChange;
    WizardForm.InnerNotebook.Top := WizardForm.InnerNotebook.Top + HeightChange;
    WizardForm.InnerNotebook.Height := WizardForm.InnerNotebook.Height - HeightChange;
  end;
  WizardForm.FinishedHeadingLabel.Font.Assign(WizardForm.WelcomeLabel1.Font);
  WizardForm.FinishedHeadingLabel.Left := ScaleX(180);
  WizardForm.FinishedHeadingLabel.Top := WizardForm.WelcomeLabel1.Top;
  WizardForm.FinishedHeadingLabel.Width := WizardForm.WelcomeLabel1.Width;
  WizardForm.FinishedLabel.Left := ScaleX(180);
  WizardForm.FinishedLabel.Width := WizardForm.InnerNotebook.Width - ScaleX(12);
  PaintWizardLogo(SurfaceBackground, LogoOpacity,
    WizardForm.OuterNotebook.ClientWidth - ScaleX(LogoMarginDip) - ScaleX(LogoSizeDip),
    WizardForm.OuterNotebook.ClientHeight - ScaleY(LogoMarginDip) - ScaleX(LogoSizeDip),
    ScaleX(LogoSizeDip));
  Sidebar := TPanel.Create(WizardForm);
  Sidebar.Parent := WizardForm;
  Sidebar.Left := 0;
  Sidebar.Top := 0;
  Sidebar.Width := ScaleX(156);
  Sidebar.Height := WizardForm.CancelButton.Top - ScaleY(12);
  Sidebar.BevelOuter := bvNone;
  Sidebar.StyleElements := [];
  Sidebar.ParentBackground := False;
  Sidebar.Color := SidebarBackground;
  Captions[0] := '歡迎';
  Captions[1] := '開放原始碼與第三方聲明';
  Captions[2] := '安裝位置';
  Captions[3] := '選擇輸入方式';
  Captions[4] := '通用輸入 .cin';
  Captions[5] := '開始功能表資料夾';
  Captions[6] := '確認選擇';
  Captions[7] := '安裝';
  Captions[8] := '完成';
  for I := 0 to 8 do begin
    Steps[I] := TNewStaticText.Create(WizardForm);
    Steps[I].Parent := Sidebar;
    Steps[I].StyleElements := [seClient, seBorder];
    Steps[I].Left := ScaleX(12);
    Steps[I].Width := ScaleX(138);
    Steps[I].Height := ScaleY(30);
    Steps[I].AutoSize := False;
    Steps[I].WordWrap := True;
    Steps[I].Caption := Captions[I];
  end;
#ifdef RollbackFixture
  WizardForm.DirEdit.Text := ExpandConstant('{param:DIR|{#FixtureRoot}\app}');
  WizardSelectComponents('core,!easy,!cangjie,!generic');
  WizardSelectComponents(ExpandConstant('{param:Components|core,easy}'));
  GenericCinPage.Values[0] := ExpandConstant('{param:TestCin|}');
#else
  { Install is interactive; the separate, compile-time UI build has no payload. }
  if WizardSilent then Abort;
#endif
end;
