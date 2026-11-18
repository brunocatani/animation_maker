@echo off
set "TEMP=%~dp0local\tmp"
set "TMP=%~dp0local\tmp"
set "PYTHONPYCACHEPREFIX=%~dp0local\pycache"
python "%~dp0tools\prepare_catalog.py" %*
