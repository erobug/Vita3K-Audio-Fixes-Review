@echo off
REM Builds and runs the envelope replay test (release state across playback cycles).
setlocal
where cl >nul 2>&1 || (echo Run this from a Developer Command Prompt. & exit /b 1)
cl /nologo /W3 /Fe:envelope_replay_test.exe envelope_replay_test.cpp
if errorlevel 1 exit /b 1
envelope_replay_test.exe