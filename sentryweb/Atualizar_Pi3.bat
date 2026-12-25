@echo off
title SENTRYweb — Atualizador Pi 3
powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%~dp0scripts\deploy-pi3-gui.ps1"
