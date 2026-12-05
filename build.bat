@echo off
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"

if not defined VSDIR (
    echo Could not find Visual Studio with the C++ toolchain.
    exit /b 1
)

call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

if not exist build mkdir build

rc /nologo /fo build\app.res app.rc
if errorlevel 1 exit /b 1

cl /nologo /std:c++17 /EHsc /O2 /MT /DUNICODE /D_UNICODE /utf-8 /Isrc /Fo:build\ ^
    src\main.cpp src\common.cpp src\json.cpp src\zip.cpp src\http.cpp ^
    src\gdfinder.cpp src\patch.cpp src\license.cpp src\worker.cpp ^
    src\gfx.cpp src\widgets.cpp ^
    /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /OUT:MHC.exe ^
    build\app.res winhttp.lib bcrypt.lib comctl32.lib shell32.lib ole32.lib uxtheme.lib ^
    user32.lib gdi32.lib gdiplus.lib dwmapi.lib uuid.lib
if errorlevel 1 exit /b 1

del build\app.res >nul 2>nul
echo Built MHC.exe
