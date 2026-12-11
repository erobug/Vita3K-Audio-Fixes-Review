@echo off
rem Package one A/B build into a self-contained folder the tester can run.
rem usage: _abpack.bat ab-a A
setlocal
set BDIR=%~1
set NAME=%~2
set SRC=F:\Github\Vita3K\build\%BDIR%\bin\Release
set DEST=C:\Users\28940\Desktop\Vita3K_AB\%NAME%

if not exist "%SRC%\Vita3K.exe" (
  echo ERROR: no Vita3K.exe under "%SRC%"
  exit /b 2
)

rem Anything a previous launch left behind must not travel into the package.
for %%d in (cache shaderlog texturelog cheats patch gui-configs) do (
  if exist "%SRC%\%%d" rd /s /q "%SRC%\%%d"
)
if exist "%SRC%\config.yml" del /q "%SRC%\config.yml"
if exist "%SRC%\vita3k.log" del /q "%SRC%\vita3k.log"

if exist "%DEST%" rd /s /q "%DEST%"
mkdir "%DEST%"
robocopy "%SRC%" "%DEST%" /E /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 exit /b 1

for %%d in (cache shaderlog texturelog cheats patch gui-configs) do (
  if exist "%DEST%\%%d" rd /s /q "%DEST%\%%d"
)
if exist "%DEST%\config.yml" del /q "%DEST%\config.yml"
if exist "%DEST%\vita3k.log" del /q "%DEST%\vita3k.log"

echo PACKED=%DEST%
certutil -hashfile "%DEST%\Vita3K.exe" SHA256 | findstr /r /v "^SHA256\|^CertUtil\|^$"
exit /b 0
