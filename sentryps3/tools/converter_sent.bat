@echo off
cd /d "%~dp0"
if "%~1"=="" (
    python convert_to_sent.py
) else (
    python convert_to_sent.py "%~1"
    pause
)
