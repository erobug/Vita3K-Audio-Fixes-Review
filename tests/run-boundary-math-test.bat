@echo off
rem Builds and runs boundary_math_test.c, the numeric model for the NGS review findings.
rem No external dependencies: it needs only a C compiler.
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d "%~dp0"

cl /nologo /W4 /std:c17 /Fe:boundary_math_test.exe boundary_math_test.c > _bm_build.log 2>&1
if errorlevel 1 (
    echo BUILD FAILED
    type _bm_build.log
    exit /b 1
)

boundary_math_test.exe
set RC=%errorlevel%
del /q boundary_math_test.exe *.obj 2>nul
del /q _bm_build.log 2>nul
exit /b %RC%
