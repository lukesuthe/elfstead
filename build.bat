@echo off
rem Builds Elfstead (and the Kestrel engine it uses) with the Visual Studio C++ tools.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build\CMakeCache.txt cmake -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -S . -B build || exit /b 1
cmake --build build || exit /b 1
