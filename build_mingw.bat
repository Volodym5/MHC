@echo off
setlocal

where g++ >nul 2>nul
if errorlevel 1 (
    echo g++ was not found on PATH.
    exit /b 1
)

windres app.rc -O coff -o app.res.o
if errorlevel 1 exit /b 1

g++ -std=c++17 -O2 -municode -mwindows -DUNICODE -D_UNICODE -Isrc ^
    src\main.cpp src\common.cpp src\json.cpp src\zip.cpp src\http.cpp ^
    src\gdfinder.cpp src\patch.cpp src\license.cpp src\worker.cpp ^
    src\gfx.cpp src\widgets.cpp ^
    app.res.o -o MHC.exe ^
    -lwinhttp -lbcrypt -lcomctl32 -lshell32 -lole32 -luxtheme -luser32 -lgdi32 ^
    -lgdiplus -ldwmapi -luuid ^
    -static -static-libgcc -static-libstdc++

del app.res.o >nul 2>nul
if errorlevel 1 exit /b 1

echo Built MHC.exe
