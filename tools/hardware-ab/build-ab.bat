@echo off
rem A/B hardware-test build driver. One branch, one fresh build directory, one log.
rem Sequential by design: both build directories read the same source tree, so the
rem checkout must not move while a build is running.
rem
rem Two things a fresh build directory cannot do on its own here:
rem  - Qt6 is not in vcpkg; it lives at C:\Qt\6.11.0\msvc2022_64 and has to go on
rem    CMAKE_PREFIX_PATH or configure stops at cmake/qt6.cmake:22.
rem  - external/CMakeLists.txt downloads the Discord game SDK from the network, which
rem    times out on this machine. The artifact is already unpacked in the original
rem    build directory, so seed the new one from there; it is a downloaded dependency,
rem    identical for both groups, and not touched by either patch.
setlocal
set BRANCH=%~1
set BDIR=%~2
set LOG=%~3
set SEED=F:\Github\Vita3K\build\ci-windows-msvc\external
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d F:\Github\Vita3K || exit /b 1

echo === checkout %BRANCH% === > "%LOG%"
git checkout %BRANCH% >> "%LOG%" 2>&1
if errorlevel 1 exit /b 1
echo --- HEAD --- >> "%LOG%"
git log --oneline -1 >> "%LOG%" 2>&1
git rev-parse HEAD >> "%LOG%" 2>&1
echo --- working tree (only CON is expected) --- >> "%LOG%"
git status --short >> "%LOG%" 2>&1

echo === seed downloaded dependencies === >> "%LOG%"
if not exist "build\%BDIR%\external" mkdir "build\%BDIR%\external"
if not exist "build\%BDIR%\external\discord_game_sdk.zip" copy /y "%SEED%\discord_game_sdk.zip" "build\%BDIR%\external\" >> "%LOG%" 2>&1
if not exist "build\%BDIR%\external\discord_game_sdk" xcopy /e /i /q /y "%SEED%\discord_game_sdk" "build\%BDIR%\external\discord_game_sdk" >> "%LOG%" 2>&1
if exist "%SEED%\openssl.zip" if not exist "build\%BDIR%\external\openssl.zip" copy /y "%SEED%\openssl.zip" "build\%BDIR%\external\" >> "%LOG%" 2>&1
echo seeded >> "%LOG%"

echo === configure build\%BDIR% === >> "%LOG%"
cmake -S . -B build\%BDIR% -G "Ninja Multi-Config" -DCMAKE_TOOLCHAIN_FILE="C:/Program Files/Microsoft Visual Studio/18/Community/VC/vcpkg/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static-md -DVCPKG_INSTALLED_DIR=F:/Github/Vita3K/build/ci-windows-msvc/vcpkg_installed -DCMAKE_PREFIX_PATH=C:/Qt/6.11.0/msvc2022_64 >> "%LOG%" 2>&1
if errorlevel 1 (
  echo CONFIGURE_FAILED >> "%LOG%"
  exit /b 1
)

echo === ninja -f build-Release.ninja === >> "%LOG%"
cd /d F:\Github\Vita3K\build\%BDIR% || exit /b 1
ninja -f build-Release.ninja >> "%LOG%" 2>&1
set RC=%errorlevel%
echo BUILD_EXIT=%RC% >> "%LOG%"
exit /b %RC%
