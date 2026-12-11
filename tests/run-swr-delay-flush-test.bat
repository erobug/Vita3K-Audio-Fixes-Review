@echo off
REM Tests whether the resampler's delay ever returns to zero after a flush.
setlocal
set FFDIR=E:\Program Files (x86)\ffmpeg-master-latest-win64-gpl-shared
where cl >nul 2>&1 || (echo Run from a Developer Command Prompt. & exit /b 1)
if not exist "%FFDIR%\include\libswresample\swresample.h" ( echo Missing FFmpeg headers in FFDIR. & exit /b 1 )
pushd "%~dp0"
cl /nologo /W3 /I"%FFDIR%\include" /Fe:swr_delay_flush_test.exe swr_delay_flush_test.cpp ^
   /link /LIBPATH:"%FFDIR%\lib" swresample.lib avutil.lib
if errorlevel 1 ( popd & exit /b 1 )
copy /y "%FFDIR%\bin\swresample*.dll" . >nul 2>&1
copy /y "%FFDIR%\bin\avutil*.dll" . >nul 2>&1
swr_delay_flush_test.exe
set RESULT=%errorlevel%
popd
exit /b %RESULT%
