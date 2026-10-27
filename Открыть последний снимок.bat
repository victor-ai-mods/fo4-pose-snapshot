@echo off
rem The newest pose snapshot (F12 in the game) -> a Blender scene, opened in Blender.
python "%~dp0tools\snapshot_blend.py" %*
if errorlevel 1 pause
