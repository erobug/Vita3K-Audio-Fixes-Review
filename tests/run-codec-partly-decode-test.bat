@echo off
rem R24 A-8: the four findings of the review of 30056a51.
rem Modelled, not linked -- same reason as run-decoder-lock-drain-test.bat.
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d "%~dp0"
cl /nologo /W4 /EHsc /std:c++20 /Fe:codec_partly_decode_test.exe codec_partly_decode_test.cpp
if errorlevel 1 exit /b 1
codec_partly_decode_test.exe
set RC=%errorlevel%
del /q codec_partly_decode_test.exe *.obj 2>nul
exit /b %RC%
