@echo off
rem Runs Setup.ps1 (see the README). Example: Setup.bat -Project "D:\Projects\MyGame\MyGame.uproject"
setlocal
rem Started from PowerShell 7, Windows PowerShell would inherit PowerShell 7's module path
set "PSModulePath="
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Setup.ps1" %*
set SETUP_EXIT=%ERRORLEVEL%
rem Keep the window open when the script was started by double-click (no arguments)
if "%~1"=="" pause
exit /b %SETUP_EXIT%
