@echo off
setlocal EnableExtensions
if "%~1"=="" exit /b 64
for %%I in ("%~dp0..\..") do set "SOURCE_ROOT=%%~fI"
set "PAYLOAD_ROOT=%~f1"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" exit /b 2
set "VSROOT="
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do if not defined VSROOT set "VSROOT=%%I"
if not defined VSROOT exit /b 2
set "Path="
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
if errorlevel 1 exit /b 2
set "_CL_=/Z7"
set "_LINK_=/DEBUG:NONE"
set "MSBUILD=%VSROOT%\MSBuild\Current\Bin\MSBuild.exe"
set "TSF=%SOURCE_ROOT%\Loaders\Windows-TSF\KeyKeyTSF"
set "CININPUT=%SOURCE_ROOT%\Utilities\Cininput\Windows\Cininput.vcxproj"
if not exist "%PAYLOAD_ROOT%" mkdir "%PAYLOAD_ROOT%"
"%MSBUILD%" "%TSF%\KeyKeyTSF.vcxproj" /t:Build /p:Configuration=Release /p:Platform=Win32 /p:OpenTPMStandardInstall=true /p:OpenTPMReproducibleBuild=true "/p:OpenTPMReleaseOutputRoot=%PAYLOAD_ROOT%\native" /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1
"%MSBUILD%" "%TSF%\KeyKeyTSF.vcxproj" /t:Build /p:Configuration=Release /p:Platform=x64 /p:OpenTPMStandardInstall=true /p:OpenTPMReproducibleBuild=true "/p:OpenTPMReleaseOutputRoot=%PAYLOAD_ROOT%\native" /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1
"%MSBUILD%" "%CININPUT%" /t:Build /p:Configuration=Release /p:Platform=x64 /p:OpenTPMStandardInstall=true "/p:OutDir=%PAYLOAD_ROOT%\\" "/p:IntDir=%PAYLOAD_ROOT%\obj\Cininput-x64\\" /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1
"%MSBUILD%" "%TSF%\OpenTPMUserSetup.vcxproj" /t:Build /p:Configuration=Release /p:Platform=x64 "/p:OutDir=%PAYLOAD_ROOT%\\" "/p:IntDir=%PAYLOAD_ROOT%\obj\UserSetup\\" /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1
"%MSBUILD%" "%TSF%\OpenTPMUserSetup.vcxproj" /t:Build /p:Configuration=Release /p:Platform=x64 /p:OpenTPMUserSetupTest=true "/p:OutDir=%PAYLOAD_ROOT%\tests\\" "/p:IntDir=%PAYLOAD_ROOT%\obj\UserSetupTest\\" /m:1 /nr:false /v:minimal /nologo
if errorlevel 1 exit /b 1
"%PAYLOAD_ROOT%\tests\OpenTPMUserSetupTest.exe" "%PAYLOAD_ROOT%\native\x64\KeyKeyTSF.dll"
if errorlevel 1 exit /b 1
exit /b 0
