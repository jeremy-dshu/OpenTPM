#ifndef OpenTPMUninstallRouteIncluded
#define OpenTPMUninstallRouteIncluded
#ifndef RemovalWizardMutex
  #define RemovalWizardMutex "OpenTPM-RC1-Remove-Wizard"
#endif

var
  UninstallRoutePending: Boolean;

procedure ConfigureUninstallEntry;
var
  RootKey: Integer;
  Key, Command, ReadCommand: String;
begin
#ifdef RollbackFixture
  RootKey := HKCU;
#ifdef UpgradeFixtureNonce
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenTPM-Upgrade-Fixture-{#UpgradeFixtureNonce}_is1';
#else
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenTPM111-Installer-Rollback-Fixture_is1';
#endif
#else
  RootKey := HKLM64;
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{A6036370-61BE-46CB-ACCA-F69C252AE823}_is1';
#endif
  Command := '"' + ExpandConstant('{app}\OpenTPMUserSetup.exe') +
    '" /launch-user-removal "' + ExpandConstant('{app}') + '"';
  UninstallRoutePending := not RegKeyExists(RootKey, Key) or
    not FileExists(ExpandConstant('{app}\OpenTPM-Uninstall.exe')) or
    not FileExists(ExpandConstant('{app}\OpenTPMUserSetup.exe'));
  if not UninstallRoutePending then
    UninstallRoutePending := not RegWriteStringValue(RootKey, Key, 'UninstallString', Command) or
      (RegValueExists(RootKey, Key, 'QuietUninstallString') and
        not RegDeleteValue(RootKey, Key, 'QuietUninstallString')) or
      not RegQueryStringValue(RootKey, Key, 'UninstallString', ReadCommand) or
      (ReadCommand <> Command) or RegValueExists(RootKey, Key, 'QuietUninstallString');
  Log('UNINSTALL_WRAPPER_ROUTE_VERIFIED=' + IntToStr(Ord(not UninstallRoutePending)));
  if UninstallRoutePending then
    SuppressibleMsgBox('程式檔案已安裝，但 Windows 的解除安裝入口尚未設定完成。請保留安裝紀錄並回報。',
      mbError, MB_OK, IDOK);
end;

function GetCustomSetupExitCode: Integer;
begin
#ifdef SetupUpgradeSupport
  FinalizeUpgrade;
  if UpgradeExitCode <> 0 then begin
    Result := UpgradeExitCode;
    Exit;
  end;
#endif
  if UninstallRoutePending then Result := 1603 else Result := 0;
end;

function InitializeUninstall: Boolean;
begin
#ifdef RollbackFixture
  Result := True;
#else
  { A routing guard; existing path and registration checks remain the authority. }
  Result := (ExpandConstant('{param:OpenTPMWrapper|}') = '1') and
    CheckForMutexes('{#RemovalWizardMutex}');
  if not Result then begin
    Log('UNINSTALL_REQUIRES_WRAPPER');
    SuppressibleMsgBox('請到 Windows「設定」→「應用程式」→「已安裝的應用程式」，選擇 Open Typing Machine 的「解除安裝」，以完成本帳號輸入法清單的移除。',
      mbInformation, MB_OK, IDOK);
  end;
#endif
end;
#endif
