@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0lib\setup.ps1" %*
set CODE=%ERRORLEVEL%
if not "%1"=="-Quiet" pause
exit /b %CODE%
