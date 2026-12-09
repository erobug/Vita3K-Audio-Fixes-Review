@echo off
REM Lifecycle race checks for the C-1 fix. Pure C++20, no dependencies.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d "%~dp0"
cl /nologo /EHsc /std:c++20 /Fe:lifecycle_test.exe lifecycle_test.cpp
if errorlevel 1 exit /b 1
lifecycle_test.exe