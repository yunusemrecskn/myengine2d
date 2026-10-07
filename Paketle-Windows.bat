@echo off
rem MyEngine 2D - Windows paketi. Cift tiklayin: Release derlenir; dist\ altinda
rem kurulum programi (MyEngine2D-<surum>-Windows-x64-Setup.exe, Inno Setup
rem gerekir) ve kurulumsuz kullanim icin zip olusur.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\windows\MyEngine.ps1" -Mode package %*
