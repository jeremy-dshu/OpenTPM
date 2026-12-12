{ Repair-only cleanup for files recorded by installers without uninsrestartdelete. }
var
  LegacyRemovalPending: Boolean;

function UninstallNeedRestart: Boolean;
begin
  Result := LegacyRemovalPending;
end;

function LegacyRemovalGetFileAttributes(FileName: String): Cardinal;
  external 'GetFileAttributesW@kernel32.dll stdcall';
function LegacyRemovalSetFileAttributes(FileName: String; Attributes: Cardinal): Boolean;
  external 'SetFileAttributesW@kernel32.dll stdcall';

function LegacyRemovalPath(const RelativeName: String; AllowRoot: Boolean): String;
var
  Remaining, Part: String;
  Separator: Integer;
begin
  if (RelativeName = '') and not AllowRoot then
    RaiseException('解除安裝清理項目的檔案名稱不可為空白。');
  if (Pos('/', RelativeName) <> 0) or (Pos(':', RelativeName) <> 0) then
    RaiseException('解除安裝清理項目的路徑不安全。');
  Remaining := RelativeName;
  while Remaining <> '' do begin
    Separator := Pos('\', Remaining);
    if Separator = 0 then begin
      Part := Remaining;
      Remaining := '';
    end else begin
      Part := Copy(Remaining, 1, Separator - 1);
      Remaining := Copy(Remaining, Separator + 1, Length(Remaining));
      if Remaining = '' then
        RaiseException('解除安裝清理項目的路徑不安全。');
    end;
    if (Part = '') or (Part = '.') or (Part = '..') then
      RaiseException('解除安裝清理項目的路徑不安全。');
    if (Part[Length(Part)] = '.') or (Part[Length(Part)] = ' ') then
      RaiseException('解除安裝清理項目的路徑不安全。');
  end;
  Result := ExpandConstant('{app}');
  if RelativeName <> '' then Result := AddBackslash(Result) + RelativeName;
end;

function LegacyRemovalInspectPath(const Path: String; DirectoryTarget: Boolean): Boolean;
var
  Current, Parent: String;
  Attributes: Cardinal;
  ErrorCode: Integer;
  IsTarget: Boolean;
begin
  Result := False;
  Current := Path;
  IsTarget := True;
  while Current <> '' do begin
    Attributes := LegacyRemovalGetFileAttributes(Current);
    if Attributes = $FFFFFFFF then begin
      ErrorCode := DLLGetLastError;
      if (ErrorCode <> 2) and (ErrorCode <> 3) then
        RaiseException('無法檢查解除安裝清理項目的路徑。錯誤代碼：' + IntToStr(ErrorCode));
    end else begin
      if (Attributes and $400) <> 0 then
        RaiseException('解除安裝清理項目的路徑含有重新解析點，已停止清理。');
      if IsTarget and not DirectoryTarget then begin
        if (Attributes and $10) <> 0 then
          RaiseException('解除安裝清理項目的檔案已變成資料夾，已停止清理。');
      end else if (Attributes and $10) = 0 then
        RaiseException('解除安裝清理項目的上層路徑不是資料夾，已停止清理。');
      if IsTarget then Result := True;
    end;
    Parent := ExtractFileDir(Current);
    if Parent = Current then Exit;
    Current := Parent;
    IsTarget := False;
  end;
end;

procedure CheckLegacyFile(const RelativeName: String);
begin
  LegacyRemovalInspectPath(LegacyRemovalPath(RelativeName, False), False);
end;

procedure QueueLegacyFile(const RelativeName: String);
var
  Path: String;
  Attributes: Cardinal;
begin
  Path := LegacyRemovalPath(RelativeName, False);
  if LegacyRemovalInspectPath(Path, False) then begin
    Attributes := LegacyRemovalGetFileAttributes(Path);
    if ((Attributes and 1) <> 0) and
      not LegacyRemovalSetFileAttributes(Path, Attributes and $FFFFFFFE) then
      RaiseException('無法清除受管理檔案的唯讀屬性，已停止清理。');
    if DeleteFile(Path) then Exit;
    RestartReplace(Path, '');
    LegacyRemovalPending := True;
    Log('LEGACY_REMOVAL_FILE_QUEUED=' + Path);
  end;
end;

procedure QueueLegacyDirectory(const RelativeName: String);
var
  Path: String;
begin
  if not LegacyRemovalPending then Exit;
  Path := LegacyRemovalPath(RelativeName, True);
  if LegacyRemovalInspectPath(Path, True) then begin
    { Windows removes a queued directory only if it is empty at restart. }
    RestartReplace(Path, '');
    LegacyRemovalPending := True;
    Log('LEGACY_REMOVAL_DIRECTORY_QUEUED=' + Path);
  end;
end;
