@echo off
title VoiceMidi setup
set "SOURCE=%~dp0VoiceMidi.vst3"
set "TARGET=%CommonProgramFiles%\VST3"
if not "%~1"=="" set "TARGET=%~1"
if not exist "%SOURCE%\Contents\x86_64-win\onnxruntime.dll" goto missing
if not "%~1"=="" goto copy
net session >nul 2>&1
if %errorlevel%==0 goto copy
echo Windows will ask for permission in a moment. Please choose Yes.
powershell -NoProfile -Command "try { Start-Process -FilePath '%~f0' -Verb RunAs -ErrorAction Stop } catch { exit 1 }"
if errorlevel 1 goto denied
exit /b 0

:copy
set "WAITED="
:wait
"%SystemRoot%\System32\tasklist.exe" /m "VoiceMidi.vst3" 2>nul | "%SystemRoot%\System32\find.exe" /i ".exe" >nul
if errorlevel 1 goto free
if not defined WAITED echo.
if not defined WAITED echo Your music program is using VoiceMidi right now.
if not defined WAITED echo Save your project and close the program. The setup then continues by itself.
set "WAITED=1"
"%SystemRoot%\System32\ping.exe" -n 3 127.0.0.1 >nul
goto wait
:free
"%SystemRoot%\System32\robocopy.exe" "%SOURCE%" "%TARGET%\VoiceMidi.vst3" /MIR /R:1 /W:1 /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 goto busy
echo.
echo Done. "VoiceMidi" is now in the plugin folder:
echo %TARGET%
echo.
echo Open FL Studio and click Options, Manage plugins, Find installed plugins.
if "%~1"=="" pause
exit /b 0

:missing
echo The folder "VoiceMidi.vst3" is missing next to this file. Extract the whole ZIP first.
if "%~1"=="" pause
exit /b 1
:denied
echo Not installed, because permission was not given. Nothing was changed.
pause
exit /b 1
:busy
echo Copying failed. Close your music program and start this file again.
if "%~1"=="" pause
exit /b 1
