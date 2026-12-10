@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d C:\\Users\\28940\\WorkBuddy\\Vita3K-Audio-Fixes-Review\\tests
cl /nologo /W3 /std:c17 /Fe:_bt.exe boundary_math_test.c > _bt.log 2>&1
echo CL_EXIT=%errorlevel% >> _bt.log
if exist _bt.exe _bt.exe >> _bt.log 2>&1
