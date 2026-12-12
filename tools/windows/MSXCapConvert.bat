@echo off
rem MSX VDP Capture AVI -> MP4 converter. Double-click, or drop AVI files on this file.
start "" powershell.exe -NoProfile -ExecutionPolicy Bypass -STA -WindowStyle Hidden -File "%~dp0MSXCapConvert.ps1" %*
