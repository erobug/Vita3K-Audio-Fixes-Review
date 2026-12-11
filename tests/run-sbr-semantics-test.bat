@echo off
REM Task B: measures what swr_convert's frame count means, against libswresample itself.
setlocal
set FFDIR=E:\Program Files (x86)\ffmpeg-master-latest-win64-gpl-shared
where cl >nul 2>&1 || (echo Run from a Developer Command Prompt. & exit /b 1)
if not exist "%FFDIR%\include\libswresample\swresample.h" ( echo Missing FFmpeg headers in FFDIR. & exit /b 1 )
pushd "%~dp0"
cl /nologo /W3 /I"%FFDIR%\include" /Fe:sbr_semantics_test.exe sbr_semantics_test.cpp ^
   /link /LIBPATH:"%FFDIR%\lib" swresample.lib avutil.lib
if errorlevel 1 ( popd & exit /b 1 )
copy /y "%FFDIR%\bin\swresample*.dll" . >nul 2>&1
copy /y "%FFDIR%\bin\avutil*.dll" . >nul 2>&1
sbr_semantics_test.exe
set RESULT=%errorlevel%
popd
exit /b %RESULT%
