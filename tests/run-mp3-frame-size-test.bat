@echo off
REM Builds and runs the real-bitstream MP3 frame-size test.
REM Needs the FFmpeg import libraries from the emulator build tree.
setlocal
set FFDIR=%~dp0..\..\Vita3K
if not exist "%FFDIR%\external\ffmpeg\include\libavcodec\avcodec.h" (
  echo Set FFDIR to a Vita3K checkout first.
  exit /b 1
)
where cl >nul 2>&1 || (echo Run this from a Developer Command Prompt. & exit /b 1)
cl /nologo /W3 /EHsc /Fe:mp3_frame_size_test.exe mp3_frame_size_test.cpp ^
   /I"%FFDIR%\external\ffmpeg\include" ^
   /link /LIBPATH:"%FFDIR%\build\ci-windows-msvc\external\ffmpeg\lib" ^
   avcodec.lib avutil.lib bcrypt.lib ole32.lib user32.lib
if errorlevel 1 exit /b 1
mp3_frame_size_test.exe