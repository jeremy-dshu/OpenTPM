; Production wizard for the existing StoreTest installation.
#ifndef UninstallOutput
  #define UninstallOutput "build"
#endif
#ifndef CoordinatorSHA256
  #error Build with the SHA256 of the verified x64 coordinator.
#endif
#define PreviewBackground "$F0F0F0"

[Setup]
AppId={{4DA40F26-FA7B-4284-B882-58957FC8D6B5}
AppName=Open Typing Machine
AppVersion=0.2.0
AppVerName=Open Typing Machine 解除安裝程序
DefaultDirName={commonpf64}\OpenTPM\StoreTest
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
SetupIconFile=Assets\OpenTPM-Uninstall.ico
WizardSmallImageFile=Assets\OpenTPM-logo.png
OutputDir={#UninstallOutput}
OutputBaseFilename=OpenTPM-Uninstall
Compression=lzma2
SolidCompression=yes
UsePreviousAppDir=no
UsePreviousGroup=no
UsePreviousSetupType=no
SetupLogging=no
SetupMutex=OpenTPM-Uninstall-Wizard-StoreTest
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
InstallingLabel=正在完成解除安裝。
StatusLabel=正在確認移除結果。
FinishedHeadingLabel=解除安裝已完成
FinishedLabelNoIcons=OpenTPM 已依您的需求移除。
ExitSetupTitle=結束解除安裝
ExitSetupMessage=要結束解除安裝程序嗎？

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
  BackgroundLogoLeft, BackgroundLogoTop, BackgroundLogoSize: Integer;
  BackgroundControlDelta: Integer;
  BackgroundApplied: Boolean;
  TestCount, TestFailures: Integer;
  OwnerSid: String;
  RemovalFinished, RemovalBusy: Boolean;
  RemovalExitCode: Integer;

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


function InstallRoot: String;
begin
  Result := ExpandConstant('{commonpf64}\\OpenTPM\\StoreTest');
end;

function CoordinatorPath: String;
begin
  Result := InstallRoot + '\\Uninstall\\x64\\OpenTPMUninstallCoordinator.exe';
end;

function CoordinatorMatches: Boolean;
begin
  Result := FileExists(CoordinatorPath) and
    (CompareText(GetSHA256OfFile(CoordinatorPath), '{#CoordinatorSHA256}') = 0);
end;

function RemovalArguments: String;
begin
  Result := '/uninstall --confirmed --user-sid "' + OwnerSid + '"';
  if RemoveData.Checked then Result := Result + ' --remove-data'
  else Result := Result + ' --keep-data';
end;

function CompletionText(Code: Integer): String;
begin
  if Code = 0 then Result := 'OpenTPM 已依您的需求移除。'
  else if Code = 3010 then
    Result := '輸入法註冊已移除；部分程式仍由其他應用程式使用，已安排於重新啟動後清理。' +
      '' + #13#10#13#10 + '請儲存工作後自行重新啟動 Windows，以完成解除安裝。'
  else Result := '解除安裝尚未完成。請關閉 OpenTPM 工具後重新執行；若仍失敗，請記錄錯誤代碼。';
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
begin
  Result := '';
  NeedsRestart := False;
  if (ExpandConstant('{param:SelfTestOutput|}') <> '') or WizardSilent then begin
    Result := '自測與靜默模式不執行解除安裝。';
    Exit;
  end;
  if RemovalFinished then Exit;
  if not CoordinatorMatches then begin
    Result := '解除安裝核心遺失或版本不符，請重新佈署解除安裝程式。';
    Exit;
  end;
  RemovalBusy := True;
  try
    WizardForm.StatusLabel.Caption := '正在解除安裝，請稍候。';
    if not ShellExec('runas', CoordinatorPath, RemovalArguments, InstallRoot,
      SW_HIDE, ewWaitUntilTerminated, Code) then begin
      Result := '未取得執行權限或無法啟動解除安裝核心。錯誤代碼：' + IntToStr(Code);
      Exit;
    end;
    RemovalExitCode := Code;
    RemovalFinished := (Code = 0) or (Code = 3010);
    if not RemovalFinished then
      Result := CompletionText(Code) + #13#10 + '錯誤代碼：' + IntToStr(Code);
  finally
    RemovalBusy := False;
  end;
end;

function GetCustomSetupExitCode: Integer;
begin
  Result := RemovalExitCode;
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
  Cancel := not RemovalBusy;
  Confirm := False;
end;

procedure CurPageChanged(CurPageID: Integer);
var
  I: Integer;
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
    WizardForm.FinishedLabel.Caption := CompletionText(RemovalExitCode);
    if RemovalExitCode = 3010 then
      WizardForm.FinishedHeadingLabel.Caption := '需要重新啟動以完成解除安裝';
    WizardForm.AdjustLabelHeight(WizardForm.FinishedHeadingLabel);
    WizardForm.FinishedLabel.Top := WizardForm.FinishedHeadingLabel.Top +
      WizardForm.FinishedHeadingLabel.Height + ScaleY(16);
    WizardForm.AdjustLabelHeight(WizardForm.FinishedLabel);
  end
  else
    WizardForm.NextButton.Caption := SetupMessage(msgButtonNext);
end;

procedure Check(Condition: Boolean; const Name: String);
begin
  TestCount := TestCount + 1;
  if not Condition then begin
    TestFailures := TestFailures + 1;
    Log('UNINSTALL_PRODUCTION_TEST_FAILED: ' + Name);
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
  Check(Pos('解除安裝', SetupMessage(msgButtonInstall)) > 0,
    'production_confirmation_button');
  Check((WizardForm.PageNameLabel.Font.Name = WizardForm.WelcomeLabel1.Font.Name) and
    (WizardForm.PageNameLabel.Font.Size = WizardForm.WelcomeLabel1.Font.Size) and
    (WizardForm.PageNameLabel.Font.Style = WizardForm.WelcomeLabel1.Font.Style) and
    (WizardForm.FinishedHeadingLabel.Font.Name = WizardForm.WelcomeLabel1.Font.Name) and
    (WizardForm.FinishedHeadingLabel.Font.Size = WizardForm.WelcomeLabel1.Font.Size) and
    (WizardForm.FinishedHeadingLabel.Font.Style = WizardForm.WelcomeLabel1.Font.Style),
    'all_headings_match_welcome_font');
  Check(WizardForm.PageNameLabel.Top + WizardForm.PageNameLabel.Height <=
    WizardForm.MainPanel.ClientHeight, 'large_page_heading_fits_header');
  Check(CompareText(ExtractFileName(InstallRoot), 'StoreTest') = 0,
    'actual_directory_name');
  Check(Pos(InstallRoot, ScopeText.Caption) > 0,
    'scope_shows_actual_directory');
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
  Check((SurfaceBackground = $00F0F0F0) and (Sidebar.Color = $005B4FC9) and
    (AccentStrip.Color = Sidebar.Color), 'red_sidebar_preserves_content_surface');
  Check((UninstallAccent = clBlack) and
    (WizardForm.PageNameLabel.Font.Color = UninstallAccent) and
    (WizardForm.FinishedHeadingLabel.Font.Color = UninstallAccent), 'headings_use_black_text');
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
    (Pos('解除安裝', SetupMessage(msgButtonInstall)) > 0),
    'remove_choice_keeps_confirmation_button');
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
  Check(Pos('解除安裝', WizardForm.NextButton.Caption) > 0, 'ready_button_labels_actual_removal');
  Check(WizardForm.PageDescriptionLabel.Caption = '', 'ready_subtitle_removed');
  Check((Steps[2].Font.Color = clBlack) and (fsBold in Steps[2].Font.Style),
    'current_step_has_black_text_and_weight');
  Check((Steps[1].Font.Color = clBlack) and not (fsBold in Steps[1].Font.Style),
    'inactive_step_is_readable_regular_text');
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
  Check(Pos('預覽', SetupMessage(msgFinishedHeadingLabel)) = 0,
    'completion_heading_is_production');
  OwnerSid := 'S-1-5-21-1-2-3-1001';
  Check(Pos('--keep-data', RemovalArguments) > 0, 'backend_keep_default');
  RemoveData.Checked := True;
  Check(Pos('--remove-data', RemovalArguments) > 0, 'backend_remove_explicit');
  Check(Pos('--keep-data', RemovalArguments) = 0, 'backend_one_data_choice');
  Check(Pos('--user-sid "' + OwnerSid + '"', RemovalArguments) > 0, 'identity_survives_elevation');
  Check(Pos('--confirmed', RemovalArguments) > 0, 'confirmation_argument');
  RemoveData.Checked := False;
  Check(Pos('重新啟動', CompletionText(3010)) > 0, 'reboot_is_not_complete');
  Check(Pos('尚未完成', CompletionText(1603)) > 0, 'failure_is_not_success');
  Check(Pos('已依您的需求移除', CompletionText(0)) > 0, 'verified_success_copy');
  Check(not RemovalFinished, 'no_removal_during_initialization');
  RemovalBusy := True;
  CancelButtonClick(wpReady, Cancel, Confirm);
  Check(not Cancel, 'cannot_close_during_core_execution');
  RemovalBusy := False;
  Report := '{"cases":' + IntToStr(TestCount) + ',"failures":' +
    IntToStr(TestFailures) + ',"mode":"production-selftest-no-uninstall"}';
  Log('UNINSTALL_PRODUCTION_SELFTEST ' + Report);
  if not SaveStringToFile(ExpandConstant('{param:SelfTestOutput|}'), Report, False) then
    RaiseException('Could not write preview self-test report');
  Abort;
end;

procedure InitializeWizard;
var
  I, HeightChange, Code: Integer;
  Identity: TExecOutput;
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
  { Use the fixed, deployed StoreTest root; o_tpm belongs to the future installer. }
  ScopeText.Caption := 'Open Typing Machine 所在位置：' + #13#10 +
    InstallRoot + #13#10#13#10 +
    '本程式將移除輸入法的註冊、程式檔案及開始功能表捷徑。' + #13#10#13#10 +
    '若勾選下方選項，會刪除目前 Windows 帳戶及本機共用的管理詞庫與設定；其他帳戶、原始 .cin 及歷史備份保留。';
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
  WizardForm.PageNameLabel.Font.Assign(WizardForm.WelcomeLabel1.Font);
  WizardForm.PageNameLabel.Font.Color := UninstallAccent;
  WizardForm.AdjustLabelHeight(WizardForm.PageNameLabel);
  WizardForm.FinishedHeadingLabel.StyleElements := [seClient, seBorder];
  WizardForm.FinishedHeadingLabel.Font.Assign(WizardForm.WelcomeLabel1.Font);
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
  if ExpandConstant('{param:SelfTestOutput|}') <> '' then RunSelfTests;
  if WizardSilent then Abort;
  if not CoordinatorMatches then begin
    MsgBox('解除安裝核心遺失或版本不符，請重新佈署解除安裝程式。', mbError, MB_OK);
    Abort;
  end;
  if not ExecAndCaptureOutput(CoordinatorPath, '/identity', InstallRoot,
    SW_HIDE, ewWaitUntilTerminated, Code, Identity) then Abort;
  if (Code <> 0) or Identity.Error or (GetArrayLength(Identity.StdOut) <> 1) then Abort;
  OwnerSid := Trim(Identity.StdOut[0]);
  if Pos('S-1-', OwnerSid) <> 1 then Abort;
end;


