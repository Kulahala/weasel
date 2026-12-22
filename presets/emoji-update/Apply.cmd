@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Apply.ps1"
if errorlevel 1 echo Configuration update failed. See the message above.
pause
