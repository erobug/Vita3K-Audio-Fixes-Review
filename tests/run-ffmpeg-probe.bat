@echo off
REM Verify the bundled FFmpeg mp3 decoder's output sample format.
REM The decoder assumes 2 bytes per sample; this proves it.
setlocal
set FFINC=%~dp0..\..\Vita3K\external\ffmpeg\include
set FFLIB=%~dp0..\..\Vita3K\build\ci-windows-msvc\external\ffmpeg\lib
set FFBIN=%~dp0..\..\Vita3K\build\ci-windows-msvc\bin\Release

call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d "%~dp0"
cl /nologo /W0 /Fe:ffmpeg_probe.exe ffmpeg_probe.c /I"%FFINC%" /link /LIBPATH:"%FFLIB%" avcodec.lib avutil.lib bcrypt.lib ole32.lib user32.lib
if errorlevel 1 exit /b 1
copy /y "%FFBIN%\av*.dll" . >nul 2>&1
ffmpeg_probe.exe