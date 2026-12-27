@echo off
setlocal
cd /d "%~dp0"
set "PATH=%PATH%;%TEMP%\nd8-zig-0.14.1\zig-x86_64-windows-0.14.1;C:\Qt\Tools\mingw1510_64\bin"
set "ZIG_GLOBAL_CACHE_DIR=%TEMP%\m1-zig-cache"
set "ZIG_LOCAL_CACHE_DIR=%TEMP%\m1-zig-local"
mingw32-make -f win32.mk -j8 check %*
exit /b %errorlevel%
