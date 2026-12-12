; UI preview only. No production files, TSF registration or dictionary changes.
#ifdef RealInstall
  #error This preview has no installation backend.
#endif
#ifdef RealUninstall
  #error This preview has no removal backend.
#endif
#ifndef PreviewOutput
  #define PreviewOutput "build"
#endif
#define SurfaceColor "$FAFAFA"

[Setup]
AppId={{7B3DFEB0-CF3C-4797-A536-7472F71D6E81}
AppName=Open Typing Machine
AppVersion=0.1.0-methods-preview
AppVerName=OpenTPM 新增／移除輸入法介面預覽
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
ArchitecturesAllowed=x64compatible
WizardStyle=modern
WizardSizePercent=135,110
WizardBackColor={#SurfaceColor}
SetupIconFile=Assets\OpenTPM-InputMethods.ico
WizardSmallImageFile=Assets\OpenTPM-logo.png
OutputDir={#PreviewOutput}
OutputBaseFilename=OpenTPM-InputMethods-Preview
Compression=lzma2
SolidCompression=yes
UsePreviousAppDir=no
UsePreviousGroup=no
SetupLogging=no

[Languages]
Name: "zhTW"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"

[Messages]
SetupWindowTitle=Open Typing Machine 新增/移除輸入法程序
WelcomeLabel1=歡迎使用 OpenTPM 新增／移除輸入法程序
WelcomeLabel2=您可以選擇新增／移除輸入法。
ClickNext=
WizardInfoBefore=開放原始碼與第三方聲明
InfoBeforeLabel=請閱讀以下開放原始碼與第三方聲明摘要。
InfoBeforeClickLabel=請按「下一步」繼續。
WizardReady=準備安裝
ReadyLabel1=請確認本次新增及移除的項目。
ReadyLabel2a=請確認本次新增及移除的項目。
StatusLabel=正在完成流程預覽；不會變更輸入法。
FinishedHeadingLabel=安裝完成
FinishedLabelNoIcons=這是完成頁面的預覽，實際輸入法未變更。%n%n感謝您使用本程式，如果發現任何錯誤，請不吝來信通知。

[Code]
const
  SurfaceBackground = {#SurfaceColor};
  AccentColor = $00D0D881; { Tiffany green #81D8D0; Windows colors use BGR. }
  PrimaryText = $00171717;
  SecondaryText = $004D4D4D;
  ActiveColor = $00565C14; { Dark teal #145C56. }
  DemoInstalledMask = 1; { Explicit sample state, not a detected installation. }
  LogoSizeDip = 168;
  LogoMarginDip = 24;
  LogoOpacity = 38;

var
  MethodList: TNewCheckListBox;
  DemoLabel, SelectionHint, ReadyHeading, ReadyDetails: TNewStaticText;
  GenericCinPage: TInputFileWizardPage;
  Sidebar, ActiveStep: TPanel;
  Steps: array[0..4] of TNewStaticText;
  ReadyContentTop: Integer;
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
begin
  Source := TBitmap.Create;
  Background := TBitmap.Create;
  try
    Source.Assign(WizardForm.WizardSmallBitmapImage.PngImage);
    Background.Width := WizardForm.OuterNotebook.ClientWidth;
    Background.Height := WizardForm.OuterNotebook.ClientHeight;
    Background.Canvas.Brush.Color := SurfaceBackground;
    Background.Canvas.Pen.Color := SurfaceBackground;
    Background.Canvas.Rectangle(0, 0, Background.Width, Background.Height);
    if (SetStretchBltMode(Background.Canvas.Handle, 4) = 0) or
       not SetBrushOrgEx(Background.Canvas.Handle, 0, 0, 0) or
       not StretchBlt(Background.Canvas.Handle,
         Background.Width - ScaleX(LogoMarginDip + LogoSizeDip),
         Background.Height - ScaleY(LogoMarginDip) - ScaleX(LogoSizeDip),
         ScaleX(LogoSizeDip), ScaleX(LogoSizeDip), Source.Canvas.Handle,
         0, 0, Source.Width, Source.Height, $00CC0020) then
      RaiseException('Could not prepare the preview background');
    WizardSetBackImage([Background], False, False, LogoOpacity);
  finally
    Background.Free;
    Source.Free;
  end;
end;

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
  Result := DesiredMask and (7 xor DemoInstalledMask);
end;

function RemovedMask: Integer;
begin
  Result := DemoInstalledMask and (7 xor DesiredMask);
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
  { Selection only. The future importer must perform its own validation. }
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
    MsgBox('請選擇現有的 .cin 檔案。預覽只確認路徑，不會匯入或修改原檔。', mbError, MB_OK);
    Result := False;
  end;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := '新增：' + MethodNames(AddedMask) + NewLine +
    '移除：' + MethodNames(RemovedMask) + NewLine +
    '維持：' + MethodNames(DesiredMask and DemoInstalledMask) + NewLine + NewLine +
    '移除時保留詞庫與個人設定，方便日後加回。';
  if (AddedMask and 4) <> 0 then
    Result := Result + NewLine + '通用輸入檔案：' + ExtractFileName(GenericCinPage.Values[0]);
  Result := Result + NewLine + NewLine + '本次為介面預覽，不會變更目前的輸入法。';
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
    WizardForm.NextButton.Caption := '預覽完成步驟';
  end
  else if CurPageID = wpFinished then begin
    if (AddedMask <> 0) and (RemovedMask <> 0) then
      WizardForm.FinishedHeadingLabel.Caption := '變更完成'
    else if AddedMask <> 0 then WizardForm.FinishedHeadingLabel.Caption := '安裝完成'
    else if RemovedMask <> 0 then WizardForm.FinishedHeadingLabel.Caption := '移除完成'
    else WizardForm.FinishedHeadingLabel.Caption := '預覽完成';
  end
  else WizardForm.NextButton.Caption := SetupMessage(msgButtonNext);
end;

procedure CancelButtonClick(CurPageID: Integer; var Cancel, Confirm: Boolean);
begin
  Confirm := False;
end;

procedure Check(Condition: Boolean; const Name: String);
begin
  TestCount := TestCount + 1;
  if not Condition then begin
    TestFailures := TestFailures + 1;
    Log('METHOD_PREVIEW_FAILED: ' + Name);
  end;
end;

procedure RunSelfTests;
var
  Mask, I: Integer;
  ExpectedAdd, ExpectedRemove: array[0..7] of Integer;
  Report: String;
begin
  ExpectedAdd[0] := 0; ExpectedAdd[1] := 0;
  ExpectedAdd[2] := 2; ExpectedAdd[3] := 2;
  ExpectedAdd[4] := 4; ExpectedAdd[5] := 4;
  ExpectedAdd[6] := 6; ExpectedAdd[7] := 6;
  ExpectedRemove[0] := 1; ExpectedRemove[1] := 0;
  ExpectedRemove[2] := 1; ExpectedRemove[3] := 0;
  ExpectedRemove[4] := 1; ExpectedRemove[5] := 0;
  ExpectedRemove[6] := 1; ExpectedRemove[7] := 0;
  Check(DesiredMask = 1, 'demo_starts_with_easy_only');
  Check(MethodList.Checked[0] and not MethodList.ItemEnabled[0], 'core_fixed');
  for Mask := 0 to 7 do begin
    for I := 0 to 2 do MethodList.Checked[I + 1] := (Mask and (1 shl I)) <> 0;
    Check(AddedMask = ExpectedAdd[Mask], 'addition_plan_' + IntToStr(Mask));
    Check(RemovedMask = ExpectedRemove[Mask], 'removal_plan_' + IntToStr(Mask));
    Check(ShouldSkipPage(GenericCinPage.ID) = ((Mask and 4) = 0),
      'conditional_file_page_' + IntToStr(Mask));
    Check(Pos('保留詞庫與個人設定', UpdateReadyMemo('', #13#10,
      '', '', '', '', '', '')) > 0, 'retention_visible_' + IntToStr(Mask));
  end;
  GenericCinPage.Values[0] := ExpandConstant('{param:TestCin|}');
  Check(ValidCinChoice(GenericCinPage.Values[0]), 'existing_cin');
  Check(not ValidCinChoice(''), 'empty_cin');
  Check(not ValidCinChoice(GenericCinPage.Values[0] + '.missing.cin'), 'missing_cin');
  Check(not ValidCinChoice(ExpandConstant('{srcexe}')), 'wrong_extension');
  MethodList.Checked[3] := False;
  Check(Pos('通用輸入檔案', UpdateReadyMemo('', #13#10,
    '', '', '', '', '', '')) = 0, 'deselected_cin_excluded');
  Check((Sidebar.Color = AccentColor) and (AccentColor = $00D0D881), 'tiffany_accent');
  Check((MethodList.Left + MethodList.Width <
    WizardForm.OuterNotebook.ClientWidth - ScaleX(LogoMarginDip + LogoSizeDip)),
    'checklist_avoids_logo');
  Check(SelectionHint.Top + SelectionHint.Height < WizardForm.WelcomePage.ClientHeight,
    'welcome_text_in_bounds');
  Check((WizardForm.PageNameLabel.Font.Size = WizardForm.WelcomeLabel1.Font.Size) and
    (WizardForm.FinishedHeadingLabel.Font.Size = WizardForm.WelcomeLabel1.Font.Size),
    'consistent_heading_size');
  Check((WizardForm.MainPanel.Left + WizardForm.PageNameLabel.Left =
    WizardForm.WelcomeLabel1.Left) and
    (WizardForm.MainPanel.Top + WizardForm.PageNameLabel.Top =
    WizardForm.OuterNotebook.Top + WizardForm.WelcomeLabel1.Top), 'aligned_page_headings');
  Check(Pos('GNU GPL', WizardForm.InfoBeforeMemo.Text) > 0, 'notices_embedded');
  for I := 1 to 3 do MethodList.Checked[I] := False;
  Check((ChangeHeading = '準備移除') and
    (ActionText = '將移除輕鬆詞庫輸入法'), 'remove_only_copy');
  MethodList.Checked[2] := True;
  Check((ChangeHeading = '準備變更') and
    (ActionText = '將新增及移除下列輸入法'), 'mixed_change_copy');
  MethodList.Checked[1] := True;
  Check((ChangeHeading = '準備安裝') and
    (ActionText = '將安裝全字庫倉頡輸入法'), 'add_only_copy');
  MethodList.Checked[2] := False;
  Check((ChangeHeading = '確認選擇') and
    (ActionText = '目前沒有待變更的輸入法'), 'unchanged_copy');
  WizardForm.ReadyMemo.Text := '短摘要';
  UpdateReadyDisplay;
  Check(ReadyDetails.Visible, 'short_summary_has_no_scroll_box');
  WizardForm.ReadyMemo.Text := '';
  for I := 1 to 60 do WizardForm.ReadyMemo.Text := WizardForm.ReadyMemo.Text + '較長的摘要' + #13#10;
  UpdateReadyDisplay;
  Check(not ReadyDetails.Visible and WizardForm.ReadyMemo.Visible,
    'long_summary_remains_accessible');
  WizardForm.ReadyMemo.Text := '短摘要';
  UpdateReadyDisplay;
  Check(ReadyDetails.Visible and (ReadyHeading.Top = ReadyContentTop),
    'return_from_long_summary_preserves_layout');
  Report := '{"cases":' + IntToStr(TestCount) + ',"failures":' +
    IntToStr(TestFailures) + ',"mode":"methods-preview-no-changes"}';
  if not SaveStringToFile(ExpandConstant('{param:SelfTestOutput|}'), Report, False) then
    RaiseException('Could not write the self-test report');
  Abort;
end;

procedure InitializeWizard;
var
  I, HeightChange: Integer;
  Brand: TNewStaticText;
  Captions: array[0..4] of String;
begin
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
  DemoLabel := TNewStaticText.Create(WizardForm);
  DemoLabel.Parent := WizardForm.WelcomePage;
  DemoLabel.SetBounds(WizardForm.WelcomeLabel1.Left,
    WizardForm.WelcomeLabel2.Top + WizardForm.WelcomeLabel2.Height + ScaleY(8),
    WizardForm.WelcomeLabel1.Width, ScaleY(24));
  DemoLabel.Caption := '介面預覽 · 示範已安裝：輕鬆詞庫';
  DemoLabel.Font.Color := SecondaryText;
  MethodList := TNewCheckListBox.Create(WizardForm);
  MethodList.Parent := WizardForm.WelcomePage;
  MethodList.SetBounds(DemoLabel.Left, DemoLabel.Top + DemoLabel.Height + ScaleY(8),
    WizardForm.ClientWidth - ScaleX(380), ScaleY(128));
  MethodList.Flat := True;
  MethodList.BorderStyle := bsSingle;
  MethodList.MinItemHeight := ScaleY(30);
  MethodList.AddCheckBox('OpenTPM 主程式（必要）', '', 0, True, False, False, True, nil);
  MethodList.AddCheckBox('輕鬆詞庫', '', 0, True, True, False, True, nil);
  MethodList.AddCheckBox('全字庫倉頡', '', 0, False, True, False, True, nil);
  MethodList.AddCheckBox('通用輸入（自行提供 .cin）', '', 0, False, True, False, True, nil);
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
    '選擇要新增的通用輸入表格', '原始 .cin 檔案會保留。此預覽不會匯入檔案。');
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
  ApplyLogoBackground;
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
  if ExpandConstant('{param:SelfTestOutput|}') <> '' then RunSelfTests;
  if WizardSilent then Abort;
end;
