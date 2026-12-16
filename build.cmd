@echo off
rem Builds RyzenZ1Tweaks.dll. Output: build\RyzenZ1Tweaks.dll
setlocal
set ROOT=%~dp0
set VCPKG=C:\Modding\Build\vcpkg
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
cd /d "%ROOT%"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=%VCPKG%\scripts\buildsystems\vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static-md || exit /b 1
cmake --build build || exit /b 1
echo BUILD OK
