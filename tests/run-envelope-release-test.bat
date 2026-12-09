@echo off
REM Builds and runs the envelope release behaviour test.
setlocal
where cl >nul 2>&1 || (echo Run this from a Developer Command Prompt. & exit /b 1)
pushd "%~dp0"
cl /nologo /W3 /Fe:envelope_release_test.exe envelope_release_test.cpp
if errorlevel 1 (
  popd
  exit /b 1
)
envelope_release_test.exe
set RESULT=%errorlevel%
popd
exit /b %RESULT%