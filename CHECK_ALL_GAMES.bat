@echo off
title G Tool - check every game
cd /d "%~dp0"
if not exist "dist\gtool_cli.exe" (echo Run BUILD.bat first. & pause & exit /b)
if not exist "Games\" (echo There is no Games folder here: E:\G-Tool\Games expected. & pause & exit /b)
echo Checking every game in the Games folder. This can take a while.
"dist\gtool_cli.exe" audit "Games" "GTool_check.txt" --each
if exist "GTool_check.txt" start "" notepad.exe "GTool_check.txt"
pause
