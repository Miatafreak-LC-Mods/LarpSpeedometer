@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
cd /d "%~dp0"
if not exist build\stage\speedo mkdir build\stage\speedo
cl /nologo /std:c++17 /O2 /EHsc /MT /W3 /LD src\SpeedoHUD.cpp /Fobuild\ /Febuild\stage\SpeedoHUD.dll /link user32.lib || exit /b 1
cl /nologo /std:c++17 /O2 /EHsc /MT /W3 test\hudtest.cpp /Fobuild\ /Febuild\hudtest.exe /link user32.lib || exit /b 1
