@echo off
rem Module-pass behaviour: biquad history across playbacks, and the two reverb endpoints (16 checks).
rem Needs only a C compiler; no Vita3K build is required.
setlocal
where cl >nul 2>&1
if errorlevel 1 (
    echo Looking for MSVC...
    call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
)
cl /nologo /W3 /Fe:module_pass_test.exe module_pass_test.c
if errorlevel 1 exit /b 1
module_pass_test.exe
set rc=%errorlevel%
del /q *.obj 2>nul
echo.
if %rc%==0 (echo ALL CHECKS PASSED) else (echo SOME CHECKS FAILED)
exit /b %rc%
