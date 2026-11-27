@echo off
rem ===========================================================================
rem  Build the native Windows version with MSVC (GDI+ renderer).
rem  Requires Visual Studio with the "Desktop development with C++" workload.
rem  This script locates the toolchain by itself, no vcvars64.bat needed.
rem ===========================================================================
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "PF=%ProgramFiles%"
set "PF86=%ProgramFiles(x86)%"

rem ---------- locate Visual Studio installation ----------------------------
set "VSDIR="
for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF!\Microsoft Visual Studio\18" 2^>nul`) do set "VSDIR=!PF!\Microsoft Visual Studio\18\%%i"
if not defined VSDIR for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF!\Microsoft Visual Studio\2022" 2^>nul`) do set "VSDIR=!PF!\Microsoft Visual Studio\2022\%%i"
if not defined VSDIR for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF86!\Microsoft Visual Studio\2019" 2^>nul`) do set "VSDIR=!PF86!\Microsoft Visual Studio\2019\%%i"
if not defined VSDIR (
  echo [ERROR] Visual Studio not found. Install it with the C++ workload.
  exit /b 1
)

rem ---------- locate MSVC toolset -----------------------------------------
set "MSVC_ROOT="
for /f "usebackq tokens=*" %%i in (`dir /b /ad "!VSDIR!\VC\Tools\MSVC" 2^>nul`) do set "MSVC_ROOT=!VSDIR!\VC\Tools\MSVC\%%i"
if not defined MSVC_ROOT (
  echo [ERROR] MSVC toolset not found under !VSDIR!
  exit /b 1
)

rem ---------- locate Windows SDK ------------------------------------------
set "SDK_INC="
set "SDK_LIB="
for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF86!\Windows Kits\10\Include" 2^>nul`) do set "SDK_INC=!PF86!\Windows Kits\10\Include\%%i"
for /f "usebackq tokens=*" %%i in (`dir /b /ad "!PF86!\Windows Kits\10\Lib" 2^>nul`) do set "SDK_LIB=!PF86!\Windows Kits\10\Lib\%%i"
if not defined SDK_INC (
  echo [ERROR] Windows 10/11 SDK not found.
  exit /b 1
)

set "PATH=!MSVC_ROOT!\bin\Hostx64\x64;!PATH!"
set "INCLUDE=!MSVC_ROOT!\include;!SDK_INC!\ucrt;!SDK_INC!\shared;!SDK_INC!\um"
set "LIB=!MSVC_ROOT!\lib\x64;!SDK_LIB!\ucrt\x64;!SDK_LIB!\um\x64"

echo [info] MSVC : !MSVC_ROOT!
echo [info] SDK  : !SDK_INC!
echo.

if not exist build mkdir build

cl /nologo /std:c++17 /utf-8 /EHsc /O2 /MT /W3 ^
   /Fe:build\rift.exe /Fo:build\ ^
   src\platform\win32_main.cpp src\game\World.cpp src\game\Entity.cpp ^
   src\game\EnemyAI.cpp src\render\Render.cpp ^
   /Isrc ^
   /link /SUBSYSTEM:WINDOWS gdiplus.lib ole32.lib user32.lib gdi32.lib shell32.lib
if errorlevel 1 (
  echo.
  echo [FAILED] compile error
  exit /b 1
)
echo.
copy /y build\rift.exe "ÊúÆÁÏ¿¹È.exe" >nul
echo [OK] build\rift.exe  +  ÊúÆÁÏ¿¹È.exe
