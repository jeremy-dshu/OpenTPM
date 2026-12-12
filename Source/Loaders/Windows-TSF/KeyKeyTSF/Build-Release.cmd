@echo off
setlocal EnableExtensions

for %%I in ("%~dp0..\..\..") do set "SOURCE_ROOT=%%~fI"
set "PROJECT=%~dp0KeyKeyTSF.vcxproj"
set "CININPUT_PROJECT=%SOURCE_ROOT%\Utilities\Cininput\Windows\Cininput.vcxproj"
set "CRYPTO_TEST_PROJECT=%~dp0CinTableCryptoTest.vcxproj"
set "MIGRATION_PROJECT=%~dp0CinTableMigration.vcxproj"
set "UNINSTALL_PROJECT=%~dp0OpenTPMUninstallCoordinator.vcxproj"
set "ARTIFACT_ROOT=%SOURCE_ROOT%\artifacts\OpenTPM\Release"
set "BUILD_TEMP=%SOURCE_ROOT%\.opentpm-release-temp"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"

if not exist "%PROJECT%" (
  echo ERROR: Project not found: %PROJECT%
  exit /b 1
)

if not exist "%VSWHERE%" (
  echo ERROR: Visual Studio Installer could not be found.
  exit /b 1
)

set "VSROOT="
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do if not defined VSROOT set "VSROOT=%%I"

if not defined VSROOT (
  echo ERROR: Visual Studio with MSBuild and the C++ x86/x64 tools was not found.
  exit /b 1
)

if not exist "%BUILD_TEMP%" mkdir "%BUILD_TEMP%"
if errorlevel 1 (
  echo ERROR: Could not create the build temp directory: %BUILD_TEMP%
  exit /b 1
)

rem Start from one normalized Path entry. This avoids MSBuild failing when the
rem parent process contains both Path and PATH environment keys.
set "Path="
set "TEMP=%BUILD_TEMP%"
set "TMP=%BUILD_TEMP%"
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
if errorlevel 1 (
  echo ERROR: Visual Studio build environment initialization failed.
  exit /b 1
)

set "MSBUILD=%VSROOT%\MSBuild\Current\Bin\MSBuild.exe"
if not exist "%MSBUILD%" (
  echo ERROR: MSBuild not found: "%MSBUILD%"
  exit /b 1
)

echo.
echo Building Release Win32...
"%MSBUILD%" "%PROJECT%" /t:Rebuild /p:Configuration=Release /p:Platform=Win32 "/p:OpenTPMReleaseOutputRoot=%ARTIFACT_ROOT%" /p:OpenTPMReproducibleBuild=true /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1

echo.
echo Building Release x64...
"%MSBUILD%" "%PROJECT%" /t:Rebuild /p:Configuration=Release /p:Platform=x64 "/p:OpenTPMReleaseOutputRoot=%ARTIFACT_ROOT%" /p:OpenTPMReproducibleBuild=true /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1

echo.
echo Building Cininput Release Win32...
"%MSBUILD%" "%CININPUT_PROJECT%" /t:Rebuild /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=%ARTIFACT_ROOT%\Cininput\Win32\\" "/p:IntDir=%ARTIFACT_ROOT%\obj\Win32\Cininput\\" /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1

echo.
echo Building Cininput Release x64...
"%MSBUILD%" "%CININPUT_PROJECT%" /t:Rebuild /p:Configuration=Release /p:Platform=x64 "/p:OutDir=%ARTIFACT_ROOT%\Cininput\x64\\" "/p:IntDir=%ARTIFACT_ROOT%\obj\x64\Cininput\\" /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1

echo.
echo Building DPAPI migration tool Release x64...
"%MSBUILD%" "%MIGRATION_PROJECT%" /t:Rebuild /p:Configuration=Release /p:Platform=x64 "/p:OutDir=%ARTIFACT_ROOT%\Migration\x64\\" "/p:IntDir=%ARTIFACT_ROOT%\obj\x64\CinTableMigration\\" /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1

echo.
echo Building uninstall coordinator Release Win32...
"%MSBUILD%" "%UNINSTALL_PROJECT%" /t:Rebuild /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=%ARTIFACT_ROOT%\Uninstall\Win32\\" "/p:IntDir=%ARTIFACT_ROOT%\obj\Win32\OpenTPMUninstallCoordinator\\" /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1

echo.
echo Building uninstall coordinator Release x64...
"%MSBUILD%" "%UNINSTALL_PROJECT%" /t:Rebuild /p:Configuration=Release /p:Platform=x64 "/p:OutDir=%ARTIFACT_ROOT%\Uninstall\x64\\" "/p:IntDir=%ARTIFACT_ROOT%\obj\x64\OpenTPMUninstallCoordinator\\" /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1

echo.
echo Building crypto tests Release Win32...
"%MSBUILD%" "%CRYPTO_TEST_PROJECT%" /t:Rebuild /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=%ARTIFACT_ROOT%\Tests\Win32\\" "/p:IntDir=%ARTIFACT_ROOT%\obj\Win32\CinTableCryptoTest\\" /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1

echo.
echo Building crypto tests Release x64...
"%MSBUILD%" "%CRYPTO_TEST_PROJECT%" /t:Rebuild /p:Configuration=Release /p:Platform=x64 "/p:OutDir=%ARTIFACT_ROOT%\Tests\x64\\" "/p:IntDir=%ARTIFACT_ROOT%\obj\x64\CinTableCryptoTest\\" /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1

if not exist "%ARTIFACT_ROOT%\Win32\KeyKeyTSF.dll" (
  echo ERROR: Win32 Release DLL was not produced.
  exit /b 1
)

if not exist "%ARTIFACT_ROOT%\x64\KeyKeyTSF.dll" (
  echo ERROR: x64 Release DLL was not produced.
  exit /b 1
)

if not exist "%ARTIFACT_ROOT%\Cininput\Win32\Cininput.exe" (
  echo ERROR: Win32 Release Cininput.exe was not produced.
  exit /b 1
)

if not exist "%ARTIFACT_ROOT%\Cininput\x64\Cininput.exe" (
  echo ERROR: x64 Release Cininput.exe was not produced.
  exit /b 1
)

if not exist "%ARTIFACT_ROOT%\Migration\x64\CinTableMigration.exe" (
  echo ERROR: DPAPI migration tool was not produced.
  exit /b 1
)

if not exist "%ARTIFACT_ROOT%\Uninstall\Win32\OpenTPMUninstallCoordinator.exe" (
  echo ERROR: Win32 uninstall coordinator was not produced.
  exit /b 1
)

if not exist "%ARTIFACT_ROOT%\Uninstall\x64\OpenTPMUninstallCoordinator.exe" (
  echo ERROR: x64 uninstall coordinator was not produced.
  exit /b 1
)

if not exist "%ARTIFACT_ROOT%\Tests\Win32\CinTableCryptoTest.exe" (
  echo ERROR: Win32 Release crypto test was not produced.
  exit /b 1
)

if not exist "%ARTIFACT_ROOT%\Tests\x64\CinTableCryptoTest.exe" (
  echo ERROR: x64 Release crypto test was not produced.
  exit /b 1
)

"%ARTIFACT_ROOT%\Tests\Win32\CinTableCryptoTest.exe"
if errorlevel 1 exit /b 1

"%ARTIFACT_ROOT%\Tests\x64\CinTableCryptoTest.exe"
if errorlevel 1 exit /b 1

"%ARTIFACT_ROOT%\Uninstall\Win32\OpenTPMUninstallCoordinator.exe" /self-test
if errorlevel 1 exit /b 1

"%ARTIFACT_ROOT%\Uninstall\x64\OpenTPMUninstallCoordinator.exe" /self-test
if errorlevel 1 exit /b 1

call "%~dp0Test-CinReload.cmd"
if errorlevel 1 exit /b 1

echo.
echo Release build completed successfully.
echo Win32: %ARTIFACT_ROOT%\Win32\KeyKeyTSF.dll
echo x64:   %ARTIFACT_ROOT%\x64\KeyKeyTSF.dll
echo Cininput Win32: %ARTIFACT_ROOT%\Cininput\Win32\Cininput.exe
echo Cininput x64:   %ARTIFACT_ROOT%\Cininput\x64\Cininput.exe
echo Migration x64:  %ARTIFACT_ROOT%\Migration\x64\CinTableMigration.exe
echo Uninstall Win32: %ARTIFACT_ROOT%\Uninstall\Win32\OpenTPMUninstallCoordinator.exe
echo Uninstall x64:   %ARTIFACT_ROOT%\Uninstall\x64\OpenTPMUninstallCoordinator.exe
echo Crypto tests:   %ARTIFACT_ROOT%\Tests
exit /b 0
