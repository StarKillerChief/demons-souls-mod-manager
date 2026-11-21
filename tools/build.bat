@echo off
rem Configure, build and test with the Visual Studio that is installed (MSVC x64, Ninja, static runtime).
rem   tools\build.bat [debug|release] [test]
rem Set DESMM_VS to a Visual Studio install folder to use another one.
setlocal
set "CFG=%~1"
if "%CFG%"=="" set "CFG=debug"
set "VS=%DESMM_VS%"
if not "%VS%"=="" goto have_vs
for %%E in (Community Professional Enterprise BuildTools) do for %%V in (18 2022 2019) do if exist "C:\Program Files\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" if "%VS%"=="" set "VS=C:\Program Files\Microsoft Visual Studio\%%V\%%E"
:have_vs
if "%VS%"=="" (echo Visual Studio not found. Set DESMM_VS. & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
cd /d "%~dp0.."
cmake --preset msvc || exit /b 1
cmake --build --preset %CFG% || exit /b 1
if /i "%~2"=="test" ctest --preset %CFG% || exit /b 1
exit /b 0
