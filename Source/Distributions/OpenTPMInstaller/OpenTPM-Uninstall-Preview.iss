; UI/flow preview only. Never invokes the production uninstall coordinator.
#ifdef RealInstall
  #error This preview cannot perform installation or uninstallation.
#endif
#ifdef RealUninstall
  #error This preview cannot perform installation or uninstallation.
#endif
#ifndef PreviewOutput
  #define PreviewOutput "build"
#endif
#define PreviewBackground "$F0F0F0"

[Setup]
AppId={{A2B37FE1-8B3F-4B66-A398-EDD6743989A2}
AppName=Open Typing Machine
AppVersion=0.1.1-uninstall-preview
AppVerName=Open Typing Machine 解除安裝流程預覽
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
ArchitecturesAllowed=x64compatible
WizardStyle=modern
WizardSizePercent=135,110
WizardBackColor={#PreviewBackground}
SetupIconFile=Assets\OpenTPM.ico
WizardSmallImageFile=Assets\OpenTPM-logo.png
OutputDir={#PreviewOutput}
OutputBaseFilename=OpenTPM-Uninstall-Preview
Compression=lzma2
SolidCompression=yes
UsePreviousAppDir=no
UsePreviousGroup=no
UsePreviousSetupType=no
SetupLogging=no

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
ButtonInstall=預覽解除安裝 (&I)
ButtonFinish=關閉 (&F)
InstallingLabel=正在完成解除安裝流程預覽；不執行實際移除。
StatusLabel=正在完成流程預覽；不會移除程式。
FinishedHeadingLabel=解除安裝流程預覽已完成
FinishedLabelNoIcons=OpenTPM 已依您的需求移除。
ExitSetupTitle=結束解除安裝預覽
ExitSetupMessage=要結束解除安裝流程預覽嗎？現有 OpenTPM 不會被移除。

[Code]
const
  UninstallAccent = $003030B0; { #B03030, a restrained warm red. }
  SurfaceBackground = {#PreviewBackground};
  SidebarBackground = $00E6E6E6;
  StripBackground = $00909090;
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
  BackgroundLogoLeft, BackgroundLogoTop, BackgroundLogoSize: Integer;
  BackgroundControlDelta: Integer;
  BackgroundApplied: Boolean;
  TestCount, TestFailures: Integer;

function StretchBlt(Destination: HDC; X, Y, Width, Height: Integer;
  Source: HDC; SourceX, SourceY, SourceWidth, SourceHeight: Integer;
  Operation: Cardinal): Boolean;
  external 'StretchBlt@gdi32.dll stdcall';
function SetStretchBltMode(DC: HDC; Mode: Integer): Integer;
  external 'SetStretchBltMode@gdi32.dll stdcall';
function SetBrushOrgEx(DC: HDC; X, Y: Integer; PreviousOrigin: NativeUInt): Boolean;
  external 'SetBrushOrgEx@gdi32.dll stdcall';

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
    WizardSetBackImage([Background], False, False, LogoOpacity);
    BackgroundApplied := True;
  finally
    Background.Free;
    Source.Free;
  end;
  BackgroundControlDelta := WizardForm.ControlCount - ControlCount;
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
  else if PageID = wpInstalling then Result := 3
  else if PageID = wpFinished then Result := 4;
end;

procedure CancelButtonClick(CurPageID: Integer; var Cancel, Confirm: Boolean);
begin
  { No changes have been made, so cancellation needs no extra confirmation. }
  Cancel := True;
  Confirm := False;
end;

procedure CurPageChanged(CurPageID: Integer);
var
  I: Integer;
begin
  for I := 0 to 4 do begin
    Steps[I].Font.Color := clGrayText;
    Steps[I].Font.Style := [];
    if I = StepIndex(CurPageID) then begin
      Steps[I].Font.Color := UninstallAccent;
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
  else if CurPageID = wpFinished then
    WizardForm.NextButton.Caption := SetupMessage(msgButtonFinish)
  else
    WizardForm.NextButton.Caption := SetupMessage(msgButtonNext);
end;

procedure Check(Condition: Boolean; const Name: String);
begin
  TestCount := TestCount + 1;
  if not Condition then begin
    TestFailures := TestFailures + 1;
    Log('UNINSTALL_PREVIEW_TEST_FAILED: ' + Name);
  end;
end;

procedure RunSelfTests;
var
  I: Integer;
  Summary, LongSummary, Report: String;
  Cancel, Confirm: Boolean;
begin
  Check(not RemoveData.Checked, 'data_retained_by_default');
  Check(RemoveData.TabStop, 'data_option_keyboard_accessible');
  Check(not RemoveData.AllowGrayed, 'data_option_has_only_two_states');
  Check(ScopePage.ID > wpWelcome, 'scope_page_follows_welcome');
  Check(StepIndex(wpWelcome) = 0, 'welcome_step');
  Check(StepIndex(ScopePage.ID) = 1, 'scope_step');
  Check(StepIndex(wpReady) = 2, 'ready_step');
  Check(StepIndex(wpInstalling) = 3, 'preview_step');
  Check(StepIndex(wpFinished) = 4, 'finished_step');
  Check(StepIndex(wpSelectDir) = -1, 'no_install_directory_step');
  Summary := UpdateReadyMemo('  ', #13#10, '', '', '', '', '', '');
  Check(Pos('保留 OpenTPM 管理的個人詞庫與個人設定', Summary) > 0, 'default_data_summary');
  Check(Pos('刪除', Summary) = 0, 'remove_data_not_selected');
  Check(Summary = 'OpenTPM 輸入法註冊、程式及開始功能表捷徑' + #13#10#13#10 +
    DataChoice, 'summary_has_only_requested_sections');
  Check(Pos('預覽解除安裝', SetupMessage(msgButtonInstall)) > 0,
    'preview_button_keeps_non_removal_mode');
  Check(WizardForm.PageNameLabel.Font.Size = WizardForm.WelcomeLabel1.Font.Size,
    'page_heading_matches_welcome_font_size');
  Check(WizardForm.PageNameLabel.Top + WizardForm.PageNameLabel.Height <=
    WizardForm.MainPanel.ClientHeight, 'large_page_heading_fits_header');
  Check(CompareText(ExtractFileName(ExpandConstant('{commonpf64}\o_tpm')), 'o_tpm') = 0,
    'future_directory_name');
  Check(Pos(ExpandConstant('{commonpf64}\o_tpm'), ScopeText.Caption) > 0,
    'scope_shows_future_directory');
  Check(ScopeText.Width = ScopePage.SurfaceWidth, 'scope_uses_full_text_width');
  Check(ScopeText.Height <= ScopePage.SurfaceHeight, 'scope_text_fits');
  Check(RemoveData.Width = ScopePage.SurfaceWidth, 'data_checkbox_fits_width');
  Check(ScopeText.Top + ScopeText.Height < RemoveData.Top, 'checkbox_follows_scope_text');
  Check(RemoveData.Top + RemoveData.Height <= ScopePage.SurfaceHeight, 'data_option_fits');
  Check(Pos('本程式將移除輸入法的註冊、程式檔案及開始功能表捷徑',
    ScopeText.Caption) > 0, 'scope_uses_requested_copy');
  Check(not WizardForm.WizardSmallBitmapImage.PngImage.Empty, 'embedded_logo_loaded');
  Check(BackgroundLogoSize = ScaleX(LogoSizeDip), 'logo_square_proportions');
  Check(BackgroundApplied and (BackgroundControlDelta = 0), 'native_background_no_overlay');
  Check((LogoOpacity > 0) and (LogoOpacity <= 64), 'subtle_watermark');
  Check((BackgroundLogoTop >= 0) and
    (BackgroundLogoTop + BackgroundLogoSize < WizardForm.OuterNotebook.ClientHeight),
    'logo_above_navigation');
  Check((WizardForm.InnerNotebook.Left + WizardForm.InnerNotebook.Width > BackgroundLogoLeft) and
    (WizardForm.InnerNotebook.Left + WizardForm.InnerNotebook.Width =
      WizardForm.ClientWidth - ScaleX(ContentRightMarginDip)), 'no_reserved_logo_column');
  Check((SurfaceBackground = $00F0F0F0) and (Sidebar.Color = $00E6E6E6) and
    (AccentStrip.Color = $00909090), 'neutral_gray_surfaces');
  Check((UninstallAccent = $003030B0) and
    (WizardForm.PageNameLabel.Font.Color = UninstallAccent) and
    (WizardForm.FinishedHeadingLabel.Font.Color = UninstallAccent), 'existing_red_text_preserved');
  Check(ReadySummary.Font.Color = WizardForm.ReadyMemo.Font.Color,
    'summary_keeps_existing_text_color');
  Check((WizardForm.WelcomeLabel1.Font.Color = UninstallAccent) and
    not (seFont in WizardForm.WelcomeLabel1.StyleElements), 'native_style_preserves_heading_accent');
  Cancel := False;
  Confirm := True;
  CancelButtonClick(wpReady, Cancel, Confirm);
  Check(Cancel and not Confirm, 'cancel_closes_without_installation_prompt');
  RemoveData.Checked := True;
  Check((Pos('刪除', DataChoice) = 1) and
    (Pos('預覽解除安裝', SetupMessage(msgButtonInstall)) > 0),
    'remove_choice_keeps_preview_button');
  Summary := UpdateReadyMemo('  ', #13#10, '', '', '', '', '', '');
  Check(Pos('刪除 OpenTPM 管理的個人詞庫與個人設定', Summary) > 0, 'remove_data_summary');
  Check((Pos('.cin', Summary) = 0) and (Pos('C:\', Summary) = 0),
    'remove_summary_excludes_external_file_paths');
  RemoveData.Checked := False;
  Summary := UpdateReadyMemo('  ', #13#10, '', '', '', '', '', '');
  Check((Pos('保留', Summary) > 0) and (Pos('刪除', Summary) = 0),
    'back_then_restore_data_choice');
  WizardForm.ReadyMemo.Text := Summary;
  UpdateReadyDisplay;
  Check(ReadySummary.Caption = WizardForm.ReadyMemo.Text, 'summary_text_preserved');
  Check(ReadySummary.Height <= WizardForm.ReadyMemo.Height, 'default_summary_fits');
  Check(ReadySummary.Visible and not WizardForm.ReadyMemo.Visible, 'short_summary_has_no_scroll_box');
  Check(ReadySummary.WordWrap and not ReadySummary.ShowAccelChar, 'summary_wraps_literal_text');
  Check(ReadySummary.Width = WizardForm.ReadyMemo.Width, 'summary_uses_full_width');
  LongSummary := '';
  for I := 1 to 80 do LongSummary := LongSummary + '較長的預覽摘要 ' + IntToStr(I) + #13#10;
  WizardForm.ReadyMemo.Text := LongSummary;
  UpdateReadyDisplay;
  Check(not ReadySummary.Visible and WizardForm.ReadyMemo.Visible, 'long_summary_scrolls_only_when_needed');
  Check(WizardForm.ReadyMemo.WordWrap and (WizardForm.ReadyMemo.ScrollBars = ssVertical) and
    (WizardForm.ReadyMemo.BorderStyle = bsNone), 'no_horizontal_scrollbar_or_frame');
  Check(WizardForm.ReadyMemo.Text = LongSummary, 'long_summary_not_truncated');
  WizardForm.ReadyMemo.Text := Summary;
  UpdateReadyDisplay;
  Check(ReadySummary.Visible and not WizardForm.ReadyMemo.Visible, 'short_summary_restored');
  CurPageChanged(wpReady);
  Check(Pos('預覽解除安裝', WizardForm.NextButton.Caption) > 0, 'ready_button_not_actual_removal');
  Check(WizardForm.PageDescriptionLabel.Caption = '', 'ready_subtitle_removed');
  Check((Steps[2].Font.Color = UninstallAccent) and (fsBold in Steps[2].Font.Style),
    'current_step_has_color_and_weight');
  Check((Steps[1].Font.Color = clGrayText) and not (fsBold in Steps[1].Font.Style),
    'inactive_step_is_secondary');
  CurPageChanged(wpWelcome);
  Check(WizardForm.NextButton.Caption = SetupMessage(msgButtonNext), 'back_restores_next_button');
  CurPageChanged(wpFinished);
  Check(WizardForm.NextButton.Caption = '關閉 (&F)', 'finish_closes_preview');
  Check(Pos('「關閉」', SetupMessage(msgClickFinish)) > 0, 'finish_instruction_matches_button');
  Check(WizardForm.WelcomeLabel1.Caption =
    '遺憾讓您選擇使用 Open Typing Machine 解除安裝程序', 'welcome_heading_matches_feedback');
  Check(WizardForm.WelcomeLabel2.Caption = SetupMessage(msgWelcomeLabel2),
    'welcome_body_has_no_duplicate_instruction');
  Check(WizardForm.WelcomeLabel1.Top + WizardForm.WelcomeLabel1.Height + ScaleY(12) <=
    WizardForm.WelcomeLabel2.Top, 'wrapped_heading_does_not_overlap_body');
  Check(not WizardForm.ReadyLabel.Visible, 'old_ready_instructions_removed');
  Check(WizardForm.WelcomeLabel2.Top + WizardForm.WelcomeLabel2.Height <=
    WizardForm.OuterNotebook.ClientHeight, 'welcome_body_fits');
  Check(SetupMessage(msgFinishedLabelNoIcons) = 'OpenTPM 已依您的需求移除。',
    'completion_body_matches_requested_copy');
  Check(Pos('流程預覽', SetupMessage(msgFinishedHeadingLabel)) > 0,
    'completion_heading_still_identifies_preview');
  Report := '{"cases":' + IntToStr(TestCount) + ',"failures":' +
    IntToStr(TestFailures) + ',"mode":"preview-no-uninstall"}';
  Log('UNINSTALL_PREVIEW_SELFTEST ' + Report);
  if not SaveStringToFile(ExpandConstant('{param:SelfTestOutput|}'), Report, False) then
    RaiseException('Could not write preview self-test report');
  Abort;
end;

procedure InitializeWizard;
var
  I, HeightChange: Integer;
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
  { This path remains illustrative; the preview does not inspect an installation. }
  ScopeText.Caption := 'Open Typing Machine 所在位置：' + #13#10 +
    ExpandConstant('{commonpf64}\o_tpm') + #13#10#13#10 +
    '本程式將移除輸入法的註冊、程式檔案及開始功能表捷徑';
  WizardForm.AdjustLabelHeight(ScopeText);
  RemoveData := TNewCheckBox.Create(WizardForm);
  RemoveData.Parent := ScopePage.Surface;
  RemoveData.SetBounds(0, ScopeText.Top + ScopeText.Height + ScaleY(20),
    ScopePage.SurfaceWidth, ScaleY(24));
  RemoveData.Caption := '同時移除 OpenTPM 管理的詞庫與個人設定 (&D)';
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
  WizardForm.PageNameLabel.Font.Color := UninstallAccent;
  WizardForm.PageNameLabel.Font.Size := WizardForm.WelcomeLabel1.Font.Size;
  WizardForm.AdjustLabelHeight(WizardForm.PageNameLabel);
  WizardForm.FinishedHeadingLabel.StyleElements := [seClient, seBorder];
  WizardForm.FinishedHeadingLabel.Font.Color := UninstallAccent;
  ApplyLogoBackground;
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
  Captions[3] := '流程預覽';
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
  if ExpandConstant('{param:SelfTestOutput|}') <> '' then RunSelfTests;
  if WizardSilent then Abort;
end;
