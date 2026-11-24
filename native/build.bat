@echo off
rem Builds SignalCountdown.exe (x64, static CRT -> no redistributable needed). Needs VS Build Tools / Visual Studio with the C++ workload.
setlocal
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio C++ tools not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
rc /nologo app.rc || exit /b 1
cl /nologo /utf-8 /O1 /MT /GS- /W3 /EHsc countdown.cpp app.res /Fe:SignalCountdown.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /OPT:REF /OPT:ICF || exit /b 1
del countdown.obj app.res 2>nul
echo Built %~dp0SignalCountdown.exe
