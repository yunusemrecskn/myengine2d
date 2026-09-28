@echo off
rem MyEngine 2D - Windows baslatici. Cift tiklayin: editor derlenir ve acilir.
rem Ilk calistirmada bagimliliklar indirilip derlenir (birkac dakika).
rem Ayrintilar ve secenekler: tools\windows\MyEngine.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\windows\MyEngine.ps1" -Mode run %*
