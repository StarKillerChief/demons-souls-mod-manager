@echo off
rem Renders the main screens twice: with the interface kit cut from a game copy (read-only) and with our look-alike kit.
rem   tools\snapshots_ui.bat <OUTDIR> [USRDIR]
rem The cut pieces and the PNGs stay under OUTDIR (never in the repository). Without USRDIR only the look-alike set is made.
setlocal
set "OUT=%~1"
set "USR=%~2"
if "%OUT%"=="" (echo usage: snapshots_ui.bat OUTDIR [USRDIR] & exit /b 1)
set "EXE=C:\BoletariaWork\build\desmm\Release\desmm-ui.exe"
if not exist "%OUT%" mkdir "%OUT%"
for %%S in (library program-detail empty explore explore-installing explore-variants updates update-centre drop-review modal-uninstall restore collections setup error report notes) do (
  if not "%USR%"=="" "%EXE%" --snapshot "%OUT%\%%S-game.png" --screen %%S --kit-game "%USR%" || exit /b 1
  "%EXE%" --snapshot "%OUT%\%%S-fallback.png" --screen %%S || exit /b 1
)
exit /b 0
