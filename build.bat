@echo off
rem Builds the ready-to-install mod in the build folder with Visual Studio 2022.
cd /d "%~dp0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
set NAME=BGS - Better Gun Sounds
if not exist build\obj mkdir build\obj
cl /nologo /std:c++20 /O2 /arch:AVX2 /MT /EHsc /utf-8 /W3 /wd4324 /LD src\main.cpp /Fobuild\obj\ /Fe:"build\%NAME%.asi" /link /IMPLIB:build\obj\main.lib user32.lib ole32.lib avrt.lib || exit /b 1
copy /y "%NAME%.ini" build >nul || exit /b 1
xcopy /y /i /q sounds "build\%NAME%\sounds" >nul || exit /b 1
