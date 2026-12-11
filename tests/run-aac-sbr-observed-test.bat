@echo off
REM Asserts the SBR stream shapes observed in a real log. No FFmpeg needed -- pure arithmetic.
setlocal
where cl >nul 2>&1 || (echo Run from a Developer Command Prompt. & exit /b 1)
pushd "%~dp0"
cl /nologo /W3 /Fe:aac_sbr_observed_test.exe aac_sbr_observed_test.c
if errorlevel 1 ( popd & exit /b 1 )
aac_sbr_observed_test.exe
set RESULT=%errorlevel%
popd
exit /b %RESULT%
