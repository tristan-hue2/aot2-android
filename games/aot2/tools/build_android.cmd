@echo off
rem Android build of AOT2: lib aot2.so (NDK) and private\aot2\apk\aot2.apk, through android\build_apk.ps1. cmake and
rem ninja come from the venv, the Vulkan headers from private\third_party. Usage: build_android.cmd [-Install]
setlocal
cd /d "%~dp0..\..\.."
set "PATH=%CD%\private\venv\Scripts;%PATH%"
set "VULKAN_SDK=%CD%\private\third_party\Vulkan-Headers-1.4.357"
powershell -NoProfile -ExecutionPolicy Bypass -File android\build_apk.ps1 -Game aot2 %*
