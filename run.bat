@echo off
rem ===========================================================================
rem  VerticalRift - double-click to play.
rem  If VerticalRift.exe is missing, it compiles VerticalRift.cpp with MSVC
rem  and starts it. Requires Visual Studio with the C++ workload.
rem ===========================================================================
setlocal enabledelayedexpansion
cd /d "%~dp0"

if exist "VerticalRift.exe" (
  echo [run] launching VerticalRift.exe ...
  start "" "VerticalRift.exe"
  exit /b 0
)

echo [build] VerticalRift.exe not found, compiling with MSVC ...
call "%~dp0rebuild.bat" /run
exit /b %errorlevel%
