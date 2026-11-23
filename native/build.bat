@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d C:\Dev\wallpaper\native
cl /nologo /utf-8 /O1 /MT /GS- /W3 /EHsc countdown.cpp /Fe:SignalCountdown.exe /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF user32.lib gdi32.lib
