@echo off
rem SPDX-License-Identifier: GPL-3.0-or-later
rem JSG Guitar : signe le logiciel et le plug-in, fabrique l'installateur et le signe.
rem
rem  1. GitHub, onglet Actions, derniere compilation : telechargez "a-signer-certum"
rem     et extrayez le zip.
rem  2. Ouvrez SimplySign Desktop et connectez-vous avec le code du telephone.
rem  3. Double-cliquez sur ce fichier (dossier installateur).
rem  Resultat : installateur\sortie\JSG Guitar Setup.exe, signe.
rem
rem Il faut : SimplySign Desktop, le Windows SDK (signtool) et Inno Setup 6
rem (installe, ou simplement copie dans installateur\inno).
setlocal EnableExtensions
cd /d "%~dp0"
if not defined JSG_CERT set "JSG_CERT=Open Source Developer"
set "EXE=%~dp0fichiers\app\JSG Guitar.exe"
set "VST=%~dp0fichiers\vst3\JSG Guitar.vst3\Contents\x86_64-win\JSG Guitar.vst3"
if not exist "%EXE%" (echo Fichier introuvable : fichiers\app\JSG Guitar.exe & goto erreur)
if not exist "%VST%" (echo Plug-in introuvable dans fichiers\vst3 & goto erreur)

set "SIGNTOOL="
pushd "%ProgramFiles(x86)%\Windows Kits\10\bin" 2>nul && (
  for /d %%D in (10.*) do if exist "%%D\x64\signtool.exe" set "SIGNTOOL=%ProgramFiles(x86)%\Windows Kits\10\bin\%%D\x64\signtool.exe"
  popd
)
if not defined SIGNTOOL if exist "%ProgramFiles(x86)%\Windows Kits\10\App Certification Kit\signtool.exe" set "SIGNTOOL=%ProgramFiles(x86)%\Windows Kits\10\App Certification Kit\signtool.exe"
if not defined SIGNTOOL for /f "delims=" %%F in ('where signtool 2^>nul') do if not defined SIGNTOOL set "SIGNTOOL=%%F"
if not defined SIGNTOOL (echo signtool introuvable : installez le Windows SDK, "Signing Tools for Desktop Apps". & goto erreur)
set "ISCC="
if exist "%~dp0inno\ISCC.exe" set "ISCC=%~dp0inno\ISCC.exe"
if not defined ISCC if exist "%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not defined ISCC if exist "%ProgramFiles%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"
if not defined ISCC if exist "%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not defined ISCC (echo Inno Setup 6 introuvable : installez-le depuis jrsoftware.org. & goto erreur)

echo.
echo === 1/3  Signature du logiciel et du plug-in ===
"%SIGNTOOL%" sign /n "%JSG_CERT%" /fd sha256 /tr http://time.certum.pl /td sha256 "%EXE%" "%VST%"
if errorlevel 1 (echo SimplySign Desktop est-il connecte ? & goto erreur)

echo.
echo === 2/3  Installateur ===
"%ISCC%" /Q /DSignerCertum "/Scertum=$q%SIGNTOOL%$q sign /n $q%JSG_CERT%$q /fd sha256 /tr http://time.certum.pl /td sha256 $f" JSGGuitar.iss
if errorlevel 1 goto erreur

echo.
echo === 3/3  Verification ===
"%SIGNTOOL%" verify /pa "%EXE%" "%VST%" "%~dp0sortie\JSG Guitar Setup.exe"
if errorlevel 1 goto erreur

echo.
echo Termine : sortie\JSG Guitar Setup.exe est signe.
explorer /select,"%~dp0sortie\JSG Guitar Setup.exe"
pause
exit /b 0

:erreur
echo.
echo ECHEC : voir le message ci-dessus.
pause
exit /b 1
