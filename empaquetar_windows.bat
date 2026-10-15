@echo off
setlocal enabledelayedexpansion
rem ---------------------------------------------------------------------------
rem Empaqueta Adza PCB Studio (compilacion Release) en una carpeta lista para
rem copiar a otra PC: el .exe con las DLL de Qt y de MinGW que necesita.
rem Uso: doble clic (o: empaquetar_windows.bat [carpeta_de_Qt])
rem ---------------------------------------------------------------------------

set "PROYECTO=%~dp0"
set "REL=%PROYECTO%build\Desktop_Qt_6_11_1_MinGW_64_bit_Release"
set "EXE=%REL%\Adza_pcb_studio.exe"
if not exist "%EXE%" set "EXE=%REL%\src\app\Adza_pcb_studio.exe"
set "DESTINO=%PROYECTO%AdzaPCB_portable"

set "QTROOT=%~1"
if "%QTROOT%"=="" set "QTROOT=C:\Qt"

rem --- Qt (windeployqt) ---------------------------------------------------------
set "QTBIN="
for /d %%D in ("%QTROOT%\6.11.1\mingw*") do if exist "%%D\bin\windeployqt.exe" set "QTBIN=%%D\bin"
if "%QTBIN%"=="" for /d %%V in ("%QTROOT%\6.*") do for /d %%D in ("%%V\mingw*") do if exist "%%D\bin\windeployqt.exe" set "QTBIN=%%D\bin"
if "%QTBIN%"=="" (
    echo No se encontro windeployqt.exe en %QTROOT%\6.x\mingw_64\bin
    echo Indique la carpeta de Qt:  empaquetar_windows.bat D:\Qt
    pause & exit /b 1
)

rem --- MinGW (compilador: aporta las DLL de C++) --------------------------------
set "MINGWBIN="
for /d %%D in ("%QTROOT%\Tools\mingw*") do if exist "%%D\bin\g++.exe" set "MINGWBIN=%%D\bin"
if "%MINGWBIN%"=="" (
    echo No se encontro MinGW en %QTROOT%\Tools\mingw*\bin
    pause & exit /b 1
)

if not exist "%EXE%" (
    echo No se encontro Adza_pcb_studio.exe en %REL%
    echo Compile primero en Qt Creator con el kit MinGW 64-bit en configuracion Release.
    pause & exit /b 1
)

echo Qt:     %QTBIN%
echo MinGW:  %MINGWBIN%
echo.
set "PATH=%QTBIN%;%MINGWBIN%;%PATH%"

if exist "%DESTINO%" rmdir /s /q "%DESTINO%"
mkdir "%DESTINO%"
copy /y "%EXE%" "%DESTINO%\" >nul

windeployqt --release --compiler-runtime --no-translations "%DESTINO%\Adza_pcb_studio.exe"
if errorlevel 1 ( echo windeployqt fallo. & pause & exit /b 1 )

rem Por si windeployqt no copio las DLL de MinGW
for %%F in (libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll) do (
    if not exist "%DESTINO%\%%F" if exist "%MINGWBIN%\%%F" copy /y "%MINGWBIN%\%%F" "%DESTINO%\" >nul
)

rem ZIP para llevarlo a la laptop
powershell -NoProfile -Command "Compress-Archive -Path '%DESTINO%\*' -DestinationPath '%PROYECTO%AdzaPCB_portable.zip' -Force"

echo.
echo Listo:
echo   Carpeta: %DESTINO%
echo   ZIP:     %PROYECTO%AdzaPCB_portable.zip
echo Pruebe Adza_pcb_studio.exe desde esa carpeta antes de copiarla.
pause
