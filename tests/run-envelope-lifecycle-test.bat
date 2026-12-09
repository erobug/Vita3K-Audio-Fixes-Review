@echo off
REM Builds and runs the envelope lifecycle test (clamp ordering, replay reset, pause/resume).
setlocal
where cl >nul 2>&1 || (echo Run this from a Developer Command Prompt. & exit /b 1)
cl /nologo /W3 /Fe:envelope_lifecycle_test.exe envelope_lifecycle_test.cpp
if errorlevel 1 exit /b 1
envelope_lifecycle_test.exe