@echo off
REM Builds and runs the patch-lifecycle order test.
REM Requires the same MSVC toolchain used for the emulator; no FFmpeg needed.
setlocal
where cl >nul 2>&1 || (echo Run this from a Developer Command Prompt. & exit /b 1)
cl /nologo /W3 /Fe:patch_lifecycle_test.exe patch_lifecycle_test.cpp
if errorlevel 1 exit /b 1
patch_lifecycle_test.exe