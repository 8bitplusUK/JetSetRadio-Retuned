@echo off
rem Jet Set Radio Retuned first-run recompile. See README.md.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
echo.
pause
