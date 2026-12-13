@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
cd /d "%~dp0"
if not exist out\full mkdir out\full
if not exist out\part mkdir out\part
cl /nologo /O2 /MT /LD /DFULL fake.cpp /Foout\ /Feout\full\ViceHook.dll >nul || exit /b 1
cl /nologo /O2 /MT /LD fake.cpp /Foout\ /Feout\part\ViceHook.dll >nul || exit /b 1
cl /nologo /O2 /MT load.cpp /Foout\ /Feout\load.exe >nul || exit /b 1
