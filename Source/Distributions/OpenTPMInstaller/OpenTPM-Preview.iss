; UI/flow preview only. No production files, registration, import or uninstall.
#ifdef RealInstall
  #error The production installation backend is not implemented in this preview.
#endif
#ifndef PreviewOutput
  #define PreviewOutput "build"
#endif
#define PreviewBackground "$F0F0F0"

[Setup]
AppId={{719E933E-6D64-43B6-9EB7-C5B9C678A21B}
AppName=Open Typing Machine
AppVersion=0.1.6-preview
AppVerName=Open Typing Machine 安裝流程預覽
InfoBeforeFile=ReleaseNotices\INSTALL-NOTICE.txt
DefaultDirName={commonpf64}\o_tpm
CreateAppDir=no
Uninstallable=no
CreateUninstallRegKey=no
DisableProgramGroupPage=yes
DisableWelcomePage=no
DisableReadyPage=no
PrivilegesRequired=lowest
MinVersion=10.0
ArchitecturesAllowed=x64compatible
WizardStyle=modern
WizardSizePercent=135,110
WizardBackColor={#PreviewBackground}
SetupIconFile=Assets\OpenTPM.ico
WizardSmallImageFile=Assets\OpenTPM-logo.png
OutputDir={#PreviewOutput}
OutputBaseFilename=OpenTPM-Setup-Preview
Compression=lzma2
SolidCompression=yes
UsePreviousAppDir=no
UsePreviousGroup=no
UsePreviousSetupType=no
SetupLogging=no

[Languages]
Name: "zhTW"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"

[Messages]
SetupWindowTitle=Open Typing Machine 安裝程序
WelcomeLabel1=歡迎使用 Open Typing Machine 安裝程序
WelcomeLabel2=您可以選擇安裝位置、元件及通用輸入法的 .cin 檔案。
ClickNext=請按「下一步」繼續，或按「取消」結束安裝程式。
WizardInfoBefore=開放原始碼與第三方聲明
InfoBeforeLabel=請閱讀以下開放原始碼與第三方聲明摘要。
InfoBeforeClickLabel=請按「下一步」繼續預覽。
ReadyLabel1=流程預覽已準備完成。
ReadyLabel2a=請確認下列選擇：
StatusLabel=正在完成流程預覽；不會安裝程式。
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
  BackgroundLogoLeft, BackgroundLogoTop, BackgroundLogoSize: Integer;
  BackgroundControlDelta: Integer;
  BackgroundApplied: Boolean;
  Steps: array[0..8] of TNewStaticText;
  TestCount, TestFailures: Integer;

function StretchBlt(Destination: HDC; X, Y, Width, Height: Integer;
  Source: HDC; SourceX, SourceY, SourceWidth, SourceHeight: Integer;
  Operation: Cardinal): Boolean;
  external 'StretchBlt@gdi32.dll stdcall';
function SetStretchBltMode(DC: HDC; Mode: Integer): Integer;
  external 'SetStretchBltMode@gdi32.dll stdcall';
function SetBrushOrgEx(DC: HDC; X, Y: Integer; PreviousOrigin: NativeUInt): Boolean;
  external 'SetBrushOrgEx@gdi32.dll stdcall';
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

procedure ApplyLogoBackground;
var
  Source, Background: TBitmap;
  ControlCount: Integer;
begin
  ControlCount := WizardForm.ControlCount;
  Source := TBitmap.Create;
  Background := TBitmap.Create;
  try
    Source.Assign(WizardForm.WizardSmallBitmapImage.PngImage);
    Background.Width := WizardForm.OuterNotebook.ClientWidth;
    Background.Height := WizardForm.OuterNotebook.ClientHeight;
    Background.Canvas.Brush.Color := SurfaceBackground;
    Background.Canvas.Pen.Color := SurfaceBackground;
    Background.Canvas.Rectangle(0, 0, Background.Width, Background.Height);
    BackgroundLogoSize := ScaleX(LogoSizeDip);
    BackgroundLogoLeft := Background.Width - ScaleX(LogoMarginDip) - BackgroundLogoSize;
    BackgroundLogoTop := Background.Height - ScaleY(LogoMarginDip) - BackgroundLogoSize;
    if (SetStretchBltMode(Background.Canvas.Handle, 4) = 0) or
       not SetBrushOrgEx(Background.Canvas.Handle, 0, 0, 0) or
       not StretchBlt(Background.Canvas.Handle, BackgroundLogoLeft, BackgroundLogoTop,
         BackgroundLogoSize, BackgroundLogoSize, Source.Canvas.Handle,
         0, 0, Source.Width, Source.Height, $00CC0020) then
      RaiseException('Could not prepare the preview logo background');
    { Native background painting, below controls, with no image file rewritten. }
    WizardSetBackImage([Background], False, False, LogoOpacity);
    BackgroundApplied := True;
  finally
    Background.Free;
    Source.Free;
  end;
  BackgroundControlDelta := WizardForm.ControlCount - ControlCount;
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
  Result := (PageID = GenericCinPage.ID) and
    not WizardIsComponentSelected('generic');
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := False;
  if (CurPageID = InstallPathPage.ID) and
     (Trim(InstallPathPage.Values[0]) = '') then
    MsgBox('請指定未來的安裝位置。', mbError, MB_OK)
  else if (CurPageID = GenericCinPage.ID) and
          WizardIsComponentSelected('generic') and
          not ValidCinChoice(GenericCinPage.Values[0]) then
    MsgBox('請選擇現有的 .cin 檔案。此預覽版只確認路徑，不會匯入或修改原檔。', mbError, MB_OK)
  else if (CurPageID = StartMenuPage.ID) and
          not ValidGroupName(StartMenuPage.Values[0]) then
    MsgBox('請輸入開始功能表資料夾名稱，不可包含路徑分隔符號或無效字元。', mbError, MB_OK)
  else
    Result := True;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := '未來安裝位置：' + NewLine + Space + InstallPathPage.Values[0] +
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
  Row := 0;
  for I := 0 to 8 do begin
    Steps[I].Visible := (I <> 4) or WizardIsComponentSelected('generic');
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
    WizardForm.NextButton.Caption := '預覽完成步驟';
  end
  else if CurPageID <> wpFinished then
    WizardForm.NextButton.Caption := SetupMessage(msgButtonNext);
end;

procedure Check(Condition: Boolean; const Name: String);
begin
  TestCount := TestCount + 1;
  if not Condition then begin
    TestFailures := TestFailures + 1;
    Log('PREVIEW_TEST_FAILED: ' + Name);
  end;
end;

procedure RunSelfTests;
var
  Mask, I: Integer;
  Fixture, Report, SavedSummary, LongSummary: String;
begin
  TestCount := 0;
  TestFailures := 0;
  Log('PREVIEW_LAYOUT welcome=' + IntToStr(WizardForm.WelcomeLabel1.Top) + ',' +
    IntToStr(WizardForm.WelcomeLabel1.Height) + ' heading=' +
    IntToStr(WizardForm.PageNameLabel.Top) + ',' + IntToStr(WizardForm.PageNameLabel.Height) +
    ' subtitle=' + IntToStr(WizardForm.PageDescriptionLabel.Top) + ',' +
    IntToStr(WizardForm.PageDescriptionLabel.Height) + ' panel=' +
    IntToStr(WizardForm.MainPanel.Height) + ' content=' + IntToStr(WizardForm.InnerNotebook.Top));
  Check(WizardIsComponentSelected('core'), 'core_default');
  Check(WizardIsComponentSelected('easy'), 'easy_default');
  Check(not WizardIsComponentSelected('cangjie'), 'cangjie_optional');
  Check(not WizardIsComponentSelected('generic'), 'generic_optional');
  Check(CompareText(ExtractFileName(InstallPathPage.Values[0]), 'o_tpm') = 0,
    'future_install_directory');
  Check(StepIndex(wpInfoBefore) = 1, 'open_source_notice_step_mapped');
  Check(Steps[1].Visible and
    (Steps[1].Caption = '開放原始碼與第三方聲明'), 'open_source_notice_sidebar_caption');
  Check(wpInfoBefore < InstallPathPage.ID, 'open_source_notice_precedes_install_path');
  Check(Pos('OpenTPM 開放原始碼與第三方聲明（摘要）',
    WizardForm.InfoBeforeMemo.Text) > 0, 'user_notice_summary_loaded');
  Check(Pos('GNU GPL', WizardForm.InfoBeforeMemo.Text) > 0,
    'user_notice_dictionary_license_loaded');
  Check((Pos('https://github.com/jeremy-dshu/OpenTPM', WizardForm.InfoBeforeMemo.Text) > 0) and
    (Pos('https://github.com/jeremy-dshu/OpenTPM_Easyphrase', WizardForm.InfoBeforeMemo.Text) > 0) and
    (Pos('https://github.com/jeremy-dshu/OpenTPM_CNSCJ', WizardForm.InfoBeforeMemo.Text) > 0),
    'user_notice_repository_links_loaded');
  Check(not WizardForm.WizardSmallBitmapImage.PngImage.Empty, 'embedded_logo_loaded');
  Check(BackgroundLogoSize = ScaleX(LogoSizeDip), 'logo_keeps_square_proportions');
  Check((WizardForm.InnerNotebook.Left + WizardForm.InnerNotebook.Width > BackgroundLogoLeft) and
    (WizardForm.InnerNotebook.Left + WizardForm.InnerNotebook.Width =
      WizardForm.ClientWidth - ScaleX(ContentRightMarginDip)),
    'text_reaches_right_boundary_without_logo_column');
  Check(WizardForm.InnerNotebook.Left + WizardForm.ComponentsList.Left +
    WizardForm.ComponentsList.Width < BackgroundLogoLeft,
    'selection_box_does_not_cover_background_logo');
  Check(BackgroundApplied and (BackgroundControlDelta = 0),
    'background_adds_no_foreground_control');
  Check((LogoOpacity > 0) and (LogoOpacity <= 64), 'logo_is_subtle_watermark');
  Check((SurfaceBackground = $00F0F0F0) and (Sidebar.Color = $00E6E6E6),
    'neutral_gray_surfaces');
  Check(ReadySummary.Font.Color = WizardForm.ReadyMemo.Font.Color,
    'summary_keeps_existing_text_color');
  CurPageChanged(wpWelcome);
  Check(Steps[0].Font.Color = clWindowText, 'current_step_keeps_existing_text_color');
  Check(Steps[1].Font.Color = clGrayText, 'inactive_step_keeps_existing_text_color');
  Check((BackgroundLogoTop >= 0) and
    (BackgroundLogoTop + BackgroundLogoSize < WizardForm.OuterNotebook.ClientHeight),
    'logo_stays_above_navigation_buttons');
  Check((InstallPathPage.Buttons[0].Left >= 0) and
    (InstallPathPage.Buttons[0].Left + InstallPathPage.Buttons[0].Width <=
      InstallPathPage.SurfaceWidth), 'directory_browse_button_in_bounds');
  Check((GenericCinPage.Buttons[0].Left >= 0) and
    (GenericCinPage.Buttons[0].Left + GenericCinPage.Buttons[0].Width <=
      GenericCinPage.SurfaceWidth), 'cin_browse_button_in_bounds');
  Check((WizardForm.PageNameLabel.Font.Name = WizardForm.WelcomeLabel1.Font.Name) and
    (WizardForm.PageNameLabel.Font.Size = WizardForm.WelcomeLabel1.Font.Size) and
    (WizardForm.PageNameLabel.Font.Style = WizardForm.WelcomeLabel1.Font.Style) and
    (WizardForm.PageNameLabel.Font.Color = WizardForm.WelcomeLabel1.Font.Color),
    'page_heading_matches_welcome_font');
  Check((WizardForm.MainPanel.Left + WizardForm.PageNameLabel.Left =
      WizardForm.WelcomeLabel1.Left) and
    (WizardForm.MainPanel.Top + WizardForm.PageNameLabel.Top =
      WizardForm.OuterNotebook.Top + WizardForm.WelcomeLabel1.Top),
    'page_heading_matches_welcome_position');
  Check(WizardForm.PageNameLabel.Top + WizardForm.PageNameLabel.Height + ScaleY(8) <=
    WizardForm.PageDescriptionLabel.Top, 'heading_does_not_overlap_subtitle');
  Check(WizardForm.PageDescriptionLabel.Top + WizardForm.PageDescriptionLabel.Height <=
    WizardForm.MainPanel.ClientHeight, 'subtitle_fits_header');
  Check((WizardForm.FinishedHeadingLabel.Font.Name = WizardForm.WelcomeLabel1.Font.Name) and
    (WizardForm.FinishedHeadingLabel.Font.Size = WizardForm.WelcomeLabel1.Font.Size) and
    (WizardForm.FinishedHeadingLabel.Font.Style = WizardForm.WelcomeLabel1.Font.Style) and
    (WizardForm.FinishedHeadingLabel.Font.Color = WizardForm.WelcomeLabel1.Font.Color),
    'finished_heading_matches_welcome_font');
  Check((WizardForm.FinishedHeadingLabel.Left = WizardForm.WelcomeLabel1.Left) and
    (WizardForm.FinishedHeadingLabel.Top = WizardForm.WelcomeLabel1.Top),
    'finished_heading_matches_welcome_position');
  Check(SetupMessage(msgFinishedHeadingLabel) = '安裝完成',
    'finished_heading_matches_feedback');
  Check(StartMenuPage.Caption = '開始功能表資料夾名稱',
    'start_menu_heading_matches_feedback');
  Check((wpInfoBefore < InstallPathPage.ID) and
    (InstallPathPage.ID < GenericCinPage.ID) and
    (GenericCinPage.ID < StartMenuPage.ID), 'custom_page_order');
  for Mask := 0 to 7 do begin
    WizardSelectComponents('core,!easy,!cangjie,!generic');
    if (Mask and 1) <> 0 then WizardSelectComponents('easy');
    if (Mask and 2) <> 0 then WizardSelectComponents('cangjie');
    if (Mask and 4) <> 0 then WizardSelectComponents('generic');
    Check(WizardIsComponentSelected('core'), 'core_retained');
    Check(WizardIsComponentSelected('easy') = ((Mask and 1) <> 0), 'easy_selection');
    Check(WizardIsComponentSelected('cangjie') = ((Mask and 2) <> 0), 'cangjie_selection');
    Check(ShouldSkipPage(GenericCinPage.ID) = ((Mask and 4) = 0), 'conditional_cin_page');
    Check(not ShouldSkipPage(wpInfoBefore), 'open_source_notice_not_skipped');
  end;
  Fixture := ExpandConstant('{param:TestCin|}');
  GenericCinPage.Values[0] := Fixture;
  Check(Pos('通用輸入 .cin', UpdateReadyMemo('  ', #13#10,
    '', '', '', '', '', '')) > 0, 'generic_in_ready_memo');
  WizardSelectComponents('!generic');
  Check(ShouldSkipPage(GenericCinPage.ID), 'back_deselect_generic_skips_page');
  Check(Pos('通用輸入 .cin', UpdateReadyMemo('  ', #13#10,
    '', '', '', '', '', '')) = 0, 'stale_cin_excluded_from_ready_memo');
  WizardSelectComponents('!easy');
  Check(not WizardIsComponentSelected('easy'), 'easy_can_be_deselected');
  Check(ValidCinChoice(Fixture), 'existing_cin_path');
  Check(not ValidCinChoice(''), 'empty_cin_path');
  Check(not ValidCinChoice(Fixture + '.missing.cin'), 'missing_cin_path');
  Check(not ValidCinChoice(ExpandConstant('{srcexe}')), 'non_cin_path');
  Check(ValidGroupName('OpenTPM'), 'start_menu_name');
  Check(not ValidGroupName(''), 'empty_start_menu_name');
  Check(not ValidGroupName('..'), 'parent_start_menu_name');
  Check(not ValidGroupName('OpenTPM\Startup'), 'nested_start_menu_name');
  SavedSummary := WizardForm.ReadyMemo.Text;
  WizardForm.ReadyMemo.Text := '摘要測試 & OpenTPM';
  UpdateReadyDisplay;
  Check(ReadySummary.Visible and not WizardForm.ReadyMemo.Visible,
    'short_summary_has_no_scroll_box');
  Check((ReadySummary.Caption = WizardForm.ReadyMemo.Text) and
    not ReadySummary.ShowAccelChar, 'summary_text_and_ampersands_preserved');
  LongSummary := '';
  for I := 1 to 80 do
    LongSummary := LongSummary + '較長的測試摘要 ' + IntToStr(I) + #13#10;
  WizardForm.ReadyMemo.Text := LongSummary;
  UpdateReadyDisplay;
  Check(not ReadySummary.Visible and WizardForm.ReadyMemo.Visible and
    (WizardForm.ReadyMemo.Text = LongSummary), 'long_summary_keeps_accessible_text');
  Check(WizardForm.ReadyMemo.WordWrap and
    (WizardForm.ReadyMemo.ScrollBars = ssVertical), 'no_horizontal_summary_scrollbar');
  WizardForm.ReadyMemo.Text := '摘要測試';
  UpdateReadyDisplay;
  Check(ReadySummary.Visible and not WizardForm.ReadyMemo.Visible,
    'short_summary_restored_after_long_summary');
  WizardForm.ReadyMemo.Text := SavedSummary;
  Report := '{"cases":' + IntToStr(TestCount) + ',"failures":' +
    IntToStr(TestFailures) + ',"mode":"preview-no-install"}';
  Log('PREVIEW_SELFTEST ' + Report);
  if not SaveStringToFile(ExpandConstant('{param:SelfTestOutput|}'), Report, False) then
    RaiseException('Could not write preview self-test report');
  Abort;
end;

procedure InitializeWizard;
var
  I, HeightChange: Integer;
  Captions: array[0..8] of String;
begin
  { The logo is background decoration, not a separate layout column. }
  WizardForm.InnerNotebook.Left := ScaleX(168);
  WizardForm.InnerNotebook.Width := WizardForm.ClientWidth -
    WizardForm.InnerNotebook.Left - ScaleX(ContentRightMarginDip);
  { Keep the existing selection box from covering the background artwork. }
  WizardForm.ComponentsList.Width := WizardForm.ClientWidth - ScaleX(380);
  WizardForm.TypesCombo.Width := WizardForm.ComponentsList.Width;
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
    '選擇未來的程式安裝位置', '', False, '');
  InstallPathPage.Add('安裝資料夾：');
  InstallPathPage.Values[0] := ExpandConstant('{commonpf64}\o_tpm');
  GenericCinPage := CreateInputFilePage(wpSelectComponents, '通用輸入 .cin',
    '指定通用輸入使用的表格', '');
  GenericCinPage.Add('.cin 檔案位置：', 'CIN 表格 (*.cin)|*.cin', '.cin');
  StartMenuPage := CreateInputQueryPage(GenericCinPage.ID, '開始功能表資料夾名稱',
    '設定未來捷徑的資料夾名稱', '本 OpenTPM 平台將會在「開始」資料夾建立捷徑。');
  StartMenuPage.Add('資料夾名稱：', False);
  StartMenuPage.Values[0] := 'OpenTPM';
  WizardSelectComponents('core,easy,!cangjie,!generic');
  WizardForm.WizardBitmapImage.Visible := False;
  WizardForm.WizardBitmapImage2.Visible := False;
  WizardForm.WizardSmallBitmapImage.Visible := False;
  WizardForm.WelcomeLabel1.Left := ScaleX(180);
  WizardForm.WelcomeLabel1.Width := WizardForm.ClientWidth - ScaleX(192);
  WizardForm.WelcomeLabel2.Left := ScaleX(180);
  WizardForm.WelcomeLabel2.Width := WizardForm.WelcomeLabel1.Width;
  WizardForm.WelcomeLabel1.Caption := SetupMessage(msgWelcomeLabel1);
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
  ApplyLogoBackground;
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
  Captions[3] := '選擇元件／詞庫';
  Captions[4] := '通用輸入 .cin';
  Captions[5] := '開始功能表資料夾';
  Captions[6] := '確認選擇';
  Captions[7] := '流程預覽';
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
  if ExpandConstant('{param:SelfTestOutput|}') <> '' then
    RunSelfTests;
  if WizardSilent then
    Abort;
end;
