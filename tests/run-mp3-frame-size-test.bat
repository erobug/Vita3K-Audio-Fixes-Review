@echo off
REM Builds and runs the real-bitstream MP3 frame-size test.
REM Needs the FFmpeg import libraries from a Vita3K build tree.
REM
REM Set FFDIR to that checkout before running. If it is already set, this keeps it;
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

where cl >nul 2>&1 || (echo Run this from a Developer Command Prompt. & exit /b 1)

cl /nologo /W3 /EHsc /Fe:mp3_frame_size_test.exe mp3_frame_size_test.cpp ^
   /I"%FFDIR%\external\ffmpeg\include" ^
   /link /LIBPATH:"%FFDIR%\build\ci-windows-msvc\external\ffmpeg\lib" ^
   avcodec.lib avutil.lib bcrypt.lib ole32.lib user32.lib
if errorlevel 1 exit /b 1

mp3_frame_size_test.exe