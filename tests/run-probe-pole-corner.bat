@echo off
rem Measurement behind the 0.95 damping ceiling: the low-pass corner each candidate coefficient
rem produces. Shows why "just below 1" is not a fix. Not an assertion test.
rem Needs only a C compiler; no Vita3K build is required.
setlocal
where cl >nul 2>&1
if errorlevel 1 (
    echo Looking for MSVC...
    call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
)
cl /nologo /W3 /O2 /D_USE_MATH_DEFINES /Fe:probe_pole_corner.exe probe_pole_corner.c
if errorlevel 1 exit /b 1
probe_pole_corner.exe
set rc=%errorlevel%
del /q probe_pole_corner.obj 2>nul
exit /b %rc%
