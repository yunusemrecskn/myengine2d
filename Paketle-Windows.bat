@echo off
rem MyEngine 2D - Windows paketi. Cift tiklayin: Release derlenir ve
rem dist\MyEngine2D-Windows-x64.zip olusur. Zip'i acan kisinin hicbir sey
rem kurmasi gerekmez (exe + DLL'ler + proje icerigi).
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\windows\MyEngine.ps1" -Mode package %*
