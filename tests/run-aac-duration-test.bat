@echo off
REM Builds and runs the AAC duration self-consistency test.
REM Needs the packaged FFmpeg (avcodec-61 / avutil-59 / swresample-5).
setlocal

if not defined FFDIR set FFDIR=F:\Github\Vita3K
set FFBIN=%FFDIR%\build\ci-windows-msvc\bin\Release

if not exist "%FFDIR%\external\ffmpeg\include\libavcodec\avcodec.h" (
  echo ERROR: no FFmpeg headers under "%FFDIR%".
  exit /b 1
)
if not exist "%FFDIR%\build\ci-windows-msvc\external\ffmpeg\lib\avcodec.lib" (
  echo ERROR: no FFmpeg import libraries. Build the emulator once.
  exit /b 1
)
if not exist "%FFBIN%\avcodec*.dll" (
  echo ERROR: no FFmpeg runtime DLLs under "%FFBIN%".
  exit /b 1
)

where cl >nul 2>&1 || (echo Run from a Developer Command Prompt. & exit /b 1)

pushd "%~dp0"

cl /nologo /W3 /EHsc /Fe:aac_duration_test.exe aac_duration_test.cpp ^
   /I"%FFDIR%\external\ffmpeg\include" ^
   /link /LIBPATH:"%FFDIR%\build\ci-windows-msvc\external\ffmpeg\lib" ^
   avcodec.lib avformat.lib avutil.lib swresample.lib bcrypt.lib ole32.lib user32.lib ws2_32.lib secur32.lib
if errorlevel 1 (
  popd
  exit /b 1
)

copy /y "%FFBIN%\av*.dll" . >nul 2>&1
copy /y "%FFBIN%\swresample*.dll" . >nul 2>&1

aac_duration_test.exe
set RESULT=%errorlevel%
popd
exit /b %RESULT%
