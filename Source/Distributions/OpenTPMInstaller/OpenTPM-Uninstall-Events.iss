#include "OpenTPM-Uninstall-Route.iss"

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
#ifndef RollbackFixture
var
  Code: Integer;
  Done32, Done64, Verified, Restored: Boolean;
#endif
begin
#ifdef RollbackFixture
  if CurUninstallStep = usPostUninstall then
    RegDeleteKeyIfEmpty(HKCU, 'Software\OpenTPM\InstallerRollbackFixture111');
#endif
  if CurUninstallStep <> usUninstall then Exit;
#ifdef RepairCleanup
  CheckLegacyFiles;
#endif
#ifdef RollbackFixture
  RegDeleteKeyIncludingSubkeys(HKCU, 'Software\OpenTPM\InstallerRollbackFixture111\Machine32');
  RegDeleteKeyIncludingSubkeys(HKCU, 'Software\OpenTPM\InstallerRollbackFixture111\Machine64');
#else
  { Runs after the user's native confirmation, before any program files are deleted. }
  if not Exec(ExpandConstant('{app}\OpenTPMUserSetup.exe'),
    '/preflight-uninstall "' + ExpandConstant('{app}') + '"', ExpandConstant('{app}'),
    SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then begin
    SuppressibleMsgBox('安裝目錄、檔案安全性或輸入法註冊核對失敗，尚未刪除程式或個人資料。請保留解除安裝紀錄並回報。',
      mbError, MB_OK, IDOK);
    Abort;
  end;
  Done64 := RegistrationCommand(True, True, False);
  Done32 := RegistrationCommand(False, True, False);
  Verified := Exec(ExpandConstant('{app}\OpenTPMUserSetup.exe'), '/verify-absent',
    ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
  if not Verified then begin
    Restored := RegistrationCommand(False, False, False);
    Restored := RegistrationCommand(True, False, False) and Restored;
    SuppressibleMsgBox('輸入法取消註冊未完成，已嘗試恢復註冊，程式檔案與個人資料保留。請記錄此狀況並回報。', mbError, MB_OK, IDOK);
    Abort;
  end;
#endif
#ifdef RepairCleanup
  { Finish scheduling before the native uninstaller can signal its caller. }
  QueueLegacyFiles;
#endif
end;
