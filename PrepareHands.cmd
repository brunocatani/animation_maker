@echo off
cd /d "%~dp0"
set TEMP=%CD%\local\tmp
set TMP=%TEMP%
set PYTHONPYCACHEPREFIX=%CD%\local\pycache
python tools\prepare_hands.py
pause
