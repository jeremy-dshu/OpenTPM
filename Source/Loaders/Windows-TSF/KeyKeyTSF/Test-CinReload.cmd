@echo off
setlocal EnableExtensions
for %%I in ("%~dp0..\..\..") do set "SOURCE_ROOT=%%~fI"
set "ARTIFACT_ROOT=%SOURCE_ROOT%\artifacts\OpenTPM\Release"
set "MENU_FIXTURES=%ARTIFACT_ROOT%\Tests\Fixtures\Menu"
set "BUILD_TEMP=%SOURCE_ROOT%\.opentpm-release-temp"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" exit /b 1
set "VSROOT="
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do if not defined VSROOT set "VSROOT=%%I"
if not defined VSROOT exit /b 1
if not exist "%BUILD_TEMP%" mkdir "%BUILD_TEMP%"
if errorlevel 1 exit /b 1
if not exist "%~dp0Tests\Fixtures\easy-test.cin" exit /b 1
if not exist "%~dp0Tests\Fixtures\cangjie-test.cin" exit /b 1
if not exist "%MENU_FIXTURES%" mkdir "%MENU_FIXTURES%"
if errorlevel 1 exit /b 1
copy /y /b "%~dp0Tests\Fixtures\Menu\*.txt" "%MENU_FIXTURES%\" >nul
if errorlevel 1 exit /b 1
copy /y /b "%~dp0Assets\About\coyanouce_ch.txt" "%MENU_FIXTURES%\" >nul
if errorlevel 1 exit /b 1
copy /y /b "%~dp0Assets\About\copyanouce_eng.txt" "%MENU_FIXTURES%\" >nul
if errorlevel 1 exit /b 1
set "Path="
set "TEMP=%BUILD_TEMP%"
set "TMP=%BUILD_TEMP%"
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
if errorlevel 1 exit /b 1
set "MSBUILD=%VSROOT%\MSBuild\Current\Bin\MSBuild.exe"
for %%P in (Win32 x64) do (
  for %%T in (TsfSecureMemoryTest TsfProfileNameTest TsfRegistrationRollbackTest TsfErrorSoundTest CinCompositionErrorTest CompositionHintErrorTest CinTableReloadTest CinDualSelectionKeyTest TsfInputScopeResolverTest CinTableStorageTest TsfTableReloadTest TsfFocusCancellationRegressionTest TsfInputScopeCompatibilityTest TsfCompositionRecoveryTest TsfCommitCompositionTest TsfFunctionMenuTest TsfMenuStyleTest TsfInputMethodSwitchTest) do (
    call :RunTest %%P %%T
    if errorlevel 1 exit /b 1
  )
)
exit /b 0

:RunTest
echo Building and running %2 %1...
"%MSBUILD%" "%~dp0CinReloadTests.vcxproj" /t:Build /p:Configuration=Release /p:Platform=%1 /p:TestName=%2 "/p:OpenTPMReleaseOutputRoot=%ARTIFACT_ROOT%" /p:BuildInParallel=false /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1
if "%2"=="TsfErrorSoundTest" (
  "%ARTIFACT_ROOT%\Tests\%1\%2.exe" "%~dp0Tests\Fixtures\error-sound-silent.mp3"
) else if "%2"=="TsfFunctionMenuTest" (
  "%ARTIFACT_ROOT%\Tests\%1\%2.exe" "%MENU_FIXTURES%"
) else if "%2"=="TsfMenuStyleTest" (
  "%ARTIFACT_ROOT%\Tests\%1\%2.exe" "%ARTIFACT_ROOT%\Tests\%1\MenuStyle"
) else if "%2"=="TsfInputMethodSwitchTest" (
  "%ARTIFACT_ROOT%\Tests\%1\%2.exe" "%~dp0Tests\Fixtures\easy-test.cin" "%~dp0Tests\Fixtures\cangjie-test.cin"
) else (
  "%ARTIFACT_ROOT%\Tests\%1\%2.exe"
)
exit /b %errorlevel%
