@echo off
REM Verify the bundled FFmpeg mp3 decoder's output sample format.
REM The decoder assumes 2 bytes per sample; this proves it.
REM
REM Set FFDIR to a Vita3K checkout before running. If it is already set, this keeps it;
REM only an unset FFDIR falls back to a sibling Vita3K directory.
setlocal

if not defined FFDIR set FFDIR=%~dp0..\..\Vita3K
echo Using FFDIR=%FFDIR%

if not exist "%FFDIR%\external\ffmpeg\include\libavcodec\avcodec.h" (
  echo ERROR: no FFmpeg headers under "%FFDIR%".
  echo        Set FFDIR to a Vita3K checkout that has external\ffmpeg\include.
  exit /b 1
)
if not exist "%FFDIR%\build\ci-windows-msvc\external\ffmpeg\lib\avcodec.lib" (
  echo ERROR: no FFmpeg import libraries under "%FFDIR%\build\ci-windows-msvc".
  echo        Build the emulator once, or point FFDIR at a tree that has them.
  exit /b 1
)

set FFBIN=%FFDIR%\build\ci-windows-msvc\bin\Release
if not exist "%FFBIN%\avcodec*.dll" (
  echo ERROR: no FFmpeg runtime DLLs under "%FFBIN%".
  exit /b 1
)

where cl >nul 2>&1 || (echo Run this from a Developer Command Prompt. & exit /b 1)

REM Work relative to this script, and leave the caller's directory as it was.
pushd "%~dp0"

cl /nologo /W3 /Fe:ffmpeg_probe.exe ffmpeg_probe.c ^
   /I"%FFDIR%\external\ffmpeg\include" ^
   /link /LIBPATH:"%FFDIR%\build\ci-windows-msvc\external\ffmpeg\lib" ^
   avcodec.lib avutil.lib bcrypt.lib ole32.lib user32.lib
if errorlevel 1 (
  popd
  exit /b 1
)

copy /y "%FFBIN%\av*.dll" . >nul 2>&1
if errorlevel 1 (
  echo ERROR: could not copy the FFmpeg DLLs from "%FFBIN%".
  popd
  exit /b 1
)

ffmpeg_probe.exe
set RESULT=%errorlevel%

popd
exit /b %RESULT%