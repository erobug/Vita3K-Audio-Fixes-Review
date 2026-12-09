@echo off
rem Measurement behind the 0.95 damping ceiling: tail energy of the comb at each candidate
rem coefficient. Not an assertion test -- it prints the numbers quoted in reverb.cpp.
rem Needs only a C compiler; no Vita3K build is required.
setlocal
where cl >nul 2>&1
if errorlevel 1 (
    echo Looking for MSVC...
    call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
)
cl /nologo /W3 /O2 /Fe:probe_tail_energy.exe probe_tail_energy.c
if errorlevel 1 exit /b 1
probe_tail_energy.exe
set rc=%errorlevel%
del /q probe_tail_energy.obj 2>nul
exit /b %rc%
