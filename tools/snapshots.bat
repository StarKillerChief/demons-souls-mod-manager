@echo off
rem Renders every screen of the window to a PNG, from fixture data (nothing real is read or written).
rem   tools\snapshots.bat [debug|release] [en]
rem Output: C:\BoletariaWork\build\desmm\snapshots\<screen>[-en].png
rem The header paintings are the player's own and are never in this repository. To see the header art, point
rem DESMM_SNAPSHOT_ART at a folder holding NN.png and logo.png (a test copy outside the repository); without it the
rem snapshots show the plain dark header. The "noart" screen never uses art, on purpose.
setlocal
set "CFG=%~1"
if "%CFG%"=="" set "CFG=debug"
set "LANGARG="
set "SUFFIX="
if /i "%~2"=="en" (set "LANGARG=--lang en" & set "SUFFIX=-en")
set "BIN=C:\BoletariaWork\build\desmm"
if /i "%CFG%"=="release" (set "EXE=%BIN%\Release\desmm-ui.exe") else (set "EXE=%BIN%\Debug\desmm-ui.exe")
if not exist "%EXE%" (echo %EXE% not found. Run tools\build.bat %CFG% first. & exit /b 1)
set "OUT=%BIN%\snapshots"
if not exist "%OUT%" mkdir "%OUT%"
for %%S in (setup empty found firstdone library files variants restore install-progress error modal-uninstall open modal-variants modal-restore-new modal-restore-apply report notes explore setup-notfound setup-old drop about error-generic explore-variants explore-installing updates modal-unverified modal-options modal-requirements modal-sources collections collections-import setup-art explore-nexus explore-nexus-files explore-nexus-signedout explore-github-soon nexus-login nexus-account nexus-free-download nexus-site-manual nexus-link) do (
  call :run %%S "%DESMM_SNAPSHOT_ART%" || exit /b 1
)
call :run noart "" || exit /b 1
echo Done: %OUT%
exit /b 0

:run
set "ARTARG="
if not "%~2"=="" set "ARTARG=--art "%~2""
set "SIZEARG="
rem the Nexus side panel is long: this one is taller so the file list shows
if "%~1"=="explore-nexus-files" set "SIZEARG=--size 1180x1300"
"%EXE%" --snapshot "%OUT%\%~1%SUFFIX%.png" --screen %~1 %LANGARG% %ARTARG% %SIZEARG%
exit /b %errorlevel%
