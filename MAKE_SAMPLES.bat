@echo off
title G Tool - samples
cd /d "%~dp0"
if not exist "dist\gtool_cli.exe" (echo dist\gtool_cli.exe is missing. Run BUILD.bat first. & pause & exit /b)
if not exist "Games\" (echo There is no Games folder beside this file. & pause & exit /b)
if exist "GTool_samples\" (echo There is a GTool_samples folder already. Rename or delete it, then run this again. & pause & exit /b)
echo Collecting a few small files: animations, the Inception, the Bolide, one Asphalt 5 track, six Asphalt 5 cars, one Asphalt 6, one Urban GT 2.
"dist\gtool_cli.exe" samples "Games" "GTool_samples"
powershell -NoProfile -Command "Compress-Archive -Path 'GTool_samples\*' -DestinationPath 'GTool_samples.zip' -Force"
if exist "GTool_samples.zip" (echo. & echo Done: GTool_samples.zip - send this one file.) else (echo The zip was not made: zip the GTool_samples folder by hand.)
pause
