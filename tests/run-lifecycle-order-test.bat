@echo off
REM Compiles and runs the R6 lock-order test. Needs MSVC on PATH.
setlocal
where cl >nul 2>&1
if errorlevel 1 (
    echo cl.exe not found. Run from a Developer Command Prompt.
    exit /b 1
)
cl /nologo /W3 /Fe:lifecycle_order_test.exe lifecycle_order_test.cpp
if errorlevel 1 exit /b 1
lifecycle_order_test.exe
exit /b %errorlevel%