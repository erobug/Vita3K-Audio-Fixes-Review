@echo off
REM Runs aac_drain_semantics_test.exe and reports the exit code.
REM
REM The test prints both the compile-time and the runtime libswresample version and fails if they
REM disagree or if the major is not 5, so a run that picked up the system FFmpeg cannot pass quietly.

setlocal
if not exist "%~dp0aac_drain_semantics_test.exe" (
    echo ERROR: the test is not built. Run build-aac-drain-semantics-test.bat first.
    exit /b 1
)

"%~dp0aac_drain_semantics_test.exe"
set RC=%errorlevel%
echo.
if %RC% neq 0 (
    echo FAILED ^(exit %RC%^)
) else (
    echo OK
)
exit /b %RC%
