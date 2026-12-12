; Updates the existing uninstall journal without replacing loaded TSF images.
#define OPENTPM_INNO_VERSION
#include "..\..\Loaders\Windows-TSF\KeyKeyTSF\OpenTPMVersion.h"
#ifndef RepairEntries
  #error Supply the verified installed-file entries.
#endif
#define RepairCleanup
[Setup]
#ifdef RollbackFixture
AppId=OpenTPM111-Installer-Rollback-Fixture
DefaultDirName={#FixtureRoot}\app
PrivilegesRequired=lowest
#else
AppId={{A6036370-61BE-46CB-ACCA-F69C252AE823}
DefaultDirName={commonpf64}\o_tpm
PrivilegesRequired=admin
#endif
AppName=Open Typing Machine
AppVersion={#OPENTPM_VERSION_TEXT}
AppVerName=Open Typing Machine {#OPENTPM_VERSION_TEXT}
VersionInfoVersion={#OPENTPM_VERSION_TEXT}
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0
DisableDirPage=yes
DisableProgramGroupPage=yes
UninstallLogMode=append
UninstallDisplayIcon={app}\OpenTPM.ico
CloseApplications=no
RestartApplications=no
OutputDir={#RepairOutput}
OutputBaseFilename=OpenTPM-Repair-Uninstall
SetupIconFile=Assets\OpenTPM-Uninstall.ico
Compression=lzma2
SolidCompression=yes
SetupLogging=yes

[Languages]
Name: "zhTW"; MessagesFile: "compiler:Languages\ChineseTraditional.isl"

[Messages]
SetupWindowTitle=Open Typing Machine 解除安裝修復

[Files]
Source: "{#PackageRoot}\OpenTPMUserSetup.exe"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete
Source: "{#PackageRoot}\OpenTPM-Uninstall.exe"; DestDir: "{app}"; Flags: ignoreversion uninsrestartdelete
Source: "{#PackageRoot}\OpenTPMUserSetup.exe"; DestName: "OpenTPM-Repair-Check.exe"; Flags: dontcopy

[Code]
#include "OpenTPM-Legacy-Removal.iss"
#include RepairEntries
#include "OpenTPM-Uninstall-Route.iss"

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then ConfigureUninstallEntry;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
#ifndef RollbackFixture
var
  Code: Integer;
#endif
begin
  Result := '';
  NeedsRestart := False;
#ifndef RollbackFixture
  ExtractTemporaryFile('OpenTPM-Repair-Check.exe');
  if CompareText(GetSHA256OfFile(ExpandConstant('{tmp}\OpenTPM-Repair-Check.exe')), '{#HelperSHA256}') <> 0 then
    RaiseException('修復工具驗證失敗。');
  if not Exec(ExpandConstant('{tmp}\OpenTPM-Repair-Check.exe'),
    '/validate-removal "' + ExpandConstant('{app}') + '"', ExpandConstant('{tmp}'),
    SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
    Result := '找不到可修復的 OpenTPM 安裝，或安裝安全性檢查未通過。';
#endif
end;

function RegistrationCommand(Is64, Remove, Temporary: Boolean): Boolean;
var
  ProgramName, DllName, Arguments: String;
  Code: Integer;
begin
  if Is64 then ProgramName := ExpandConstant('{sys}\regsvr32.exe')
  else ProgramName := ExpandConstant('{syswow64}\regsvr32.exe');
  if Is64 then DllName := ExpandConstant('{app}\x64\KeyKeyTSF.dll')
  else DllName := ExpandConstant('{app}\x86\KeyKeyTSF.dll');
  Arguments := '/s ';
  if Remove then Arguments := Arguments + '/u ';
  Result := Exec(ProgramName, Arguments + '"' + DllName + '"', ExtractFileDir(DllName),
    SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
  Log('UNINSTALL_REGISTRATION exit=' + IntToStr(Code));
end;

#include "OpenTPM-Uninstall-Events.iss"
