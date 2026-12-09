@echo off
cd /d "%~dp0"
if not exist build\elfstead.exe call build.bat || exit /b 1
start "" build\elfstead.exe
