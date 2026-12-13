@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /std:c++17 /O2 /EHsc /MT /W3 /LD /I sdk\inc /I src src\Speedometer.cpp /Fobuild\ /Febuild\Speedometer.asi /link sdk\lib\ViceHook.lib user32.lib delayimp.lib /DELAYLOAD:ViceHook.dll
