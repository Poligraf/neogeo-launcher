@echo off
rem Translates the Neo Geo games in a folder for the Pandory DX (choose it, or drop the folder on this file).
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0builder\windows.ps1" %*
echo.
pause
