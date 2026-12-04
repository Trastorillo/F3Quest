@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
"%LOCALAPPDATA%\Android\Sdk\cmake\3.31.6\bin\cmake.exe" -S C:\Users\trast\source\f3quest -B C:\Users\trast\source\f3quest\build-pc -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="%LOCALAPPDATA%\Android\Sdk\cmake\3.31.6\bin\ninja.exe" || exit /b 1
"%LOCALAPPDATA%\Android\Sdk\cmake\3.31.6\bin\cmake.exe" --build C:\Users\trast\source\f3quest\build-pc
