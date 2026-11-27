@echo off
rem ===========================================================================
rem  Rebuild VerticalRift.exe from VerticalRift.cpp (single file, MSVC).
rem  Usage: double-click, or "rebuild.bat /run" to start the game afterwards.
rem ===========================================================================
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "PF=%ProgramFiles%"
set "PF86=%ProgramFiles(x86)%"

rem ---------- locate Visual Studio ----------
set "VSDIR="
for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF!\Microsoft Visual Studio\18" 2^>nul`) do set "VSDIR=!PF!\Microsoft Visual Studio\18\%%i"
if not defined VSDIR for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF!\Microsoft Visual Studio\2022" 2^>nul`) do set "VSDIR=!PF!\Microsoft Visual Studio\2022\%%i"
if not defined VSDIR for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF86!\Microsoft Visual Studio\2019" 2^>nul`) do set "VSDIR=!PF86!\Microsoft Visual Studio\2019\%%i"
if not defined VSDIR goto :novs

rem ---------- locate MSVC toolset ----------
set "MSVC_ROOT="
for /f "usebackq tokens=*" %%i in (`dir /b /ad "!VSDIR!\VC\Tools\MSVC" 2^>nul`) do set "MSVC_ROOT=!VSDIR!\VC\Tools\MSVC\%%i"
if not defined MSVC_ROOT goto :novs

rem ---------- locate Windows SDK ----------
set "SDK_INC="
set "SDK_LIB="
for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF86!\Windows Kits\10\Include" 2^>nul`) do set "SDK_INC=!PF86!\Windows Kits\10\Include\%%i"
for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF86!\Windows Kits\10\Lib" 2^>nul`) do set "SDK_LIB=!PF86!\Windows Kits\10\Lib\%%i"
if not defined SDK_INC goto :nosdk

set "PATH=!MSVC_ROOT!\bin\Hostx64\x64;!PATH!"
set "INCLUDE=!MSVC_ROOT!\include;!SDK_INC!\ucrt;!SDK_INC!\shared;!SDK_INC!\um"
set "LIB=!MSVC_ROOT!\lib\x64;!SDK_LIB!\ucrt\x64;!SDK_LIB!\um\x64"

echo [info] MSVC : !MSVC_ROOT!
echo [info] SDK  : !SDK_INC!
echo [build] compiling VerticalRift.cpp ...
echo.

cl /nologo /std:c++17 /utf-8 /EHsc /O2 /W4 VerticalRift.cpp /Fe:VerticalRift.exe
if errorlevel 1 goto :fail

echo.
echo [OK] VerticalRift.exe
if /i "%~1"=="/run" start "" "VerticalRift.exe"
exit /b 0

:novs
echo [ERROR] Visual Studio with the C++ workload was not found.
echo         Install "Desktop development with C++" in Visual Studio Installer,
echo         or compile with MinGW:
echo         g++ -std=c++17 -O2 VerticalRift.cpp -o VerticalRift.exe -lgdi32 -luser32 -mwindows
pause
exit /b 1

:nosdk
echo [ERROR] Windows 10/11 SDK not found.
pause
exit /b 1

:fail
echo.
echo [FAILED] compile error, see messages above.
pause
exit /b 1
