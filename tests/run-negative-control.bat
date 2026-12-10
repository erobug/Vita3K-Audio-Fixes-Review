@echo off
REM Negative control for the R30 fixes.
REM
REM A regression test is only worth the file it lives in if it would have failed before the fix.
REM The R30 review's complaint was precisely that the old 336 assertions passed while the three
REM behaviours were wrong, so the tests added for them are checked here the other way round: the
REM three R30 changes are undone in a scratch copy and the suites are expected to go red.
REM
REM Expected red, not green:
REM   envelope  3 durations x 4 assertions  -- the int32 narrowing
REM   scheduler 1 assertion                 -- the !finished mute gate
REM   scheduler 3 assertions                -- the missing snapshot recheck
REM Anything that still passes here is not actually testing its fix.
REM
REM The generated copies and their binaries are removed at the end, so running this
REM leaves the tree exactly as it was found.
setlocal
cd /d "%~dp0"

python make-negative-control.py
if errorlevel 1 (
    echo ERROR: could not generate the reverted models.
    exit /b 2
)

where cl >nul 2>&1
if errorlevel 1 (
    call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
)

echo.
echo === building the reverted models ===
cl /nologo /W3 /Fe:neg_scheduler.exe neg_scheduler.c > neg_build.log 2>&1
if errorlevel 1 (
    echo ERROR: the reverted scheduler model did not compile.
    type neg_build.log
    goto :cleanup
)
cl /nologo /W3 /Fe:neg_envelope.exe neg_envelope.cpp >> neg_build.log 2>&1
if errorlevel 1 (
    echo ERROR: the reverted envelope model did not compile.
    type neg_build.log
    goto :cleanup
)

echo.
echo === reverted scheduler model, expected to FAIL ===
neg_scheduler.exe
set SCHED=%errorlevel%
echo.
echo === reverted envelope model, expected to FAIL ===
neg_envelope.exe
set ENV=%errorlevel%

echo.
if %SCHED%==0 (
    echo FAIL: the scheduler suite passed with the R30 fixes reverted.
    echo       Those cases do not test what they claim to test.
) else (
    echo OK: the scheduler suite caught the reverted fixes.
)
if %ENV%==0 (
    echo FAIL: the envelope suite passed with the R30 fix reverted.
) else (
    echo OK: the envelope suite caught the reverted fix.
)

:cleanup
del /q neg_scheduler.c neg_scheduler.exe neg_scheduler.obj 2>nul
del /q neg_envelope.cpp neg_envelope.exe neg_envelope.obj 2>nul
del /q neg_build.log 2>nul

if %SCHED%==0 exit /b 1
if %ENV%==0 exit /b 1
exit /b 0
