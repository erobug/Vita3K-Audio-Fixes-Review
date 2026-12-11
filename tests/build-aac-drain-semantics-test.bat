@echo off
REM Builds aac_drain_semantics_test.cpp against the FFmpeg that Vita3K actually links.
REM
REM Not the system FFmpeg. This machine has FFmpeg 8.x installed (swresample-6, avutil-60) while
REM Vita3K pins Vita3K/ffmpeg-core at eaf918c, whose libswresample major is 5. Measuring the delay
REM on the system version answers a question about a library this project never loads.
REM
REM Run from a Developer Command Prompt, or let this script find vcvars64 itself.

setlocal
set VITA3K_ROOT=%~dp0..\..\..\..\Github\Vita3K
if not exist "%VITA3K_ROOT%\external\ffmpeg\include" set VITA3K_ROOT=F:\Github\Vita3K

if not exist "%VITA3K_ROOT%\external\ffmpeg\include\libswresample\swresample.h" (
    echo ERROR: cannot find the project's FFmpeg headers under "%VITA3K_ROOT%\external\ffmpeg".
    echo Set VITA3K_ROOT to the checkout that has the ffmpeg submodule populated.
    exit /b 1
)

set BUILD_LIB=%VITA3K_ROOT%\build\ci-windows-msvc\external\ffmpeg\lib
if not exist "%BUILD_LIB%\swresample.lib" (
    echo ERROR: "%BUILD_LIB%\swresample.lib" is missing.
    echo Build the emulator once so the FFmpeg import libraries are generated.
    exit /b 1
)

where cl >nul 2>&1
if errorlevel 1 (
    call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
    where cl >nul 2>&1
    if errorlevel 1 (
        echo ERROR: cl.exe not found. Run from a Developer Command Prompt.
        exit /b 1
    )
)

echo Building against %VITA3K_ROOT%\external\ffmpeg
cl /nologo /std:c++17 /EHsc /MD /O2 ^
   /I "%VITA3K_ROOT%\external\ffmpeg\include" ^
   "%~dp0aac_drain_semantics_test.cpp" /Fe:"%~dp0aac_drain_semantics_test.exe" ^
   /link /LIBPATH:"%BUILD_LIB%" swresample.lib avutil.lib ^
   bcrypt.lib ole32.lib user32.lib ws2_32.lib secur32.lib
if errorlevel 1 (
    echo BUILD FAILED
    exit /b 1
)

REM The import libraries are only a stub: the DLLs have to be reachable at run time, and they must
REM be the 5.x pair. Copying them next to the exe is the only way to be sure which one loads.
copy /y "%VITA3K_ROOT%\build\ci-windows-msvc\bin\Release\swresample-5.dll" "%~dp0" >nul
copy /y "%VITA3K_ROOT%\build\ci-windows-msvc\bin\Release\avutil-59.dll"    "%~dp0" >nul

echo.
echo BUILD OK -- now run run-aac-drain-semantics-test.bat
