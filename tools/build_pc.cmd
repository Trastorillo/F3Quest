@echo off
rem Compila las herramientas de PC (f3info) en build-pc, junto a este repositorio (sirve también en un worktree)
setlocal
set ROOT=%~dp0..
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
"%LOCALAPPDATA%\Android\Sdk\cmake\3.31.6\bin\cmake.exe" -S "%ROOT%" -B "%ROOT%\build-pc" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="%LOCALAPPDATA%\Android\Sdk\cmake\3.31.6\bin\ninja.exe" || exit /b 1
"%LOCALAPPDATA%\Android\Sdk\cmake\3.31.6\bin\cmake.exe" --build "%ROOT%\build-pc"
