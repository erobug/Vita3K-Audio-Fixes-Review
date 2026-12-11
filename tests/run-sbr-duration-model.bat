@echo off
REM Builds and runs the SBR duration model. No FFmpeg needed -- this is arithmetic.
setlocal
where cl >nul 2>&1 || (echo Run from a Developer Command Prompt. & exit /b 1)
pushd "%~dp0"
cl /nologo /W3 /Fe:sbr_duration_model.exe sbr_duration_model.c
if errorlevel 1 (
  popd
  exit /b 1
)
sbr_duration_model.exe
set RESULT=%errorlevel%
popd
exit /b %RESULT%
