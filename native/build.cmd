@echo off
setlocal
cd /d "%~dp0"
if not defined VCToolsInstallDir (
 for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul
)
if not exist ..\dist mkdir ..\dist
if not exist ..\obj\native mkdir ..\obj\native
rc /nologo /fo ..\obj\native\app.res app.rc || exit /b 1
cl /nologo /std:c++20 /utf-8 /EHsc /O2 /MT /DUNICODE /D_UNICODE /Fo..\obj\native\app.obj app.cpp ..\obj\native\app.res /Fe..\dist\AutoPause.exe /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF windowsapp.lib ole32.lib user32.lib shell32.lib advapi32.lib gdi32.lib gdiplus.lib uuid.lib propsys.lib || exit /b 1
dumpbin /dependents ..\dist\AutoPause.exe
