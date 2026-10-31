@echo off
setlocal enabledelayedexpansion
rem ---------------------------------------------------------------------------
rem Empaqueta Adza PCB Studio en una carpeta lista para copiar a otra PC: el .exe
rem con las DLL de Qt y de MinGW que necesita.
rem
rem Antes COMPILA en Release desde el codigo actual (carpeta de Qt Creator
rem build\Desktop_Qt_6_11_1_MinGW_64_bit_Release). Si la compilacion falla se
rem detiene y NO empaqueta nada: nunca copia un .exe viejo.
rem
rem Uso: doble clic (o: empaquetar_windows.bat [carpeta_de_Qt])
rem ---------------------------------------------------------------------------

set "PROYECTO=%~dp0"
set "REL=%PROYECTO%build\Desktop_Qt_6_11_1_MinGW_64_bit_Release"
set "DESTINO=%PROYECTO%AdzaPCB_portable"
set "ZIP=%PROYECTO%AdzaPCB_portable.zip"

set "QTROOT=%~1"
if "%QTROOT%"=="" set "QTROOT=C:\Qt"

rem --- Qt (windeployqt y la carpeta para CMake) ----------------------------------
set "QTBIN="
for /d %%D in ("%QTROOT%\6.11.1\mingw*") do if exist "%%D\bin\windeployqt.exe" set "QTBIN=%%D\bin"
if "%QTBIN%"=="" for /d %%V in ("%QTROOT%\6.*") do for /d %%D in ("%%V\mingw*") do if exist "%%D\bin\windeployqt.exe" set "QTBIN=%%D\bin"
if "%QTBIN%"=="" (
    echo No se encontro windeployqt.exe en %QTROOT%\6.x\mingw_64\bin
    echo Indique la carpeta de Qt:  empaquetar_windows.bat D:\Qt
    pause & exit /b 1
)
for %%Q in ("%QTBIN%\..") do set "QTPREFIX=%%~fQ"

rem --- MinGW (compilador: aporta las DLL de C++) --------------------------------
set "MINGWBIN="
for /d %%D in ("%QTROOT%\Tools\mingw*") do if exist "%%D\bin\g++.exe" set "MINGWBIN=%%D\bin"
if "%MINGWBIN%"=="" (
    echo No se encontro MinGW en %QTROOT%\Tools\mingw*\bin
    pause & exit /b 1
)

rem --- CMake (el que trae Qt) ---------------------------------------------------
set "CMAKE=%QTROOT%\Tools\CMake_64\bin\cmake.exe"
if not exist "%CMAKE%" (
    set "CMAKE="
    for %%C in (cmake.exe) do set "CMAKE=%%~$PATH:C"
)
if "%CMAKE%"=="" (
    echo No se encontro cmake.exe ^(%QTROOT%\Tools\CMake_64\bin^)
    pause & exit /b 1
)

set "PATH=%QTBIN%;%MINGWBIN%;%PATH%"

rem --- Version del codigo (CMakeLists.txt) --------------------------------------
set "VERSION="
for /f "tokens=3" %%V in ('findstr /r /c:"^project(Adza_pcb_studio VERSION" "%PROYECTO%CMakeLists.txt"') do set "VERSION=%%V"

echo Qt:      %QTBIN%
echo MinGW:   %MINGWBIN%
echo CMake:   %CMAKE%
echo Version: %VERSION%  (la del codigo actual)
echo.

rem --- Un programa abierto desde la carpeta de compilacion o del paquete bloquea el .exe
powershell -NoProfile -Command "$p = Get-Process Adza_pcb_studio -ErrorAction SilentlyContinue | Where-Object { $_.Path -and ($_.Path -like '*Desktop_Qt_6_11_1_MinGW_64_bit_Release*' -or $_.Path -like '*AdzaPCB_portable*') }; if ($p) { exit 1 } else { exit 0 }"
if errorlevel 1 (
    echo Hay un Adza_pcb_studio.exe abierto desde la carpeta Release o desde AdzaPCB_portable.
    echo Cierrelo ^(o detenga el depurador^) y vuelva a ejecutar este archivo.
    pause & exit /b 1
)

rem --- Compilar en Release ------------------------------------------------------
if not exist "%REL%\CMakeCache.txt" (
    echo Configurando la compilacion Release...
    "%CMAKE%" -S "%PROYECTO%." -B "%REL%" -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=%QTPREFIX%"
    if errorlevel 1 ( echo. & echo ERROR: no se pudo configurar la compilacion. No se empaqueta nada. & pause & exit /b 1 )
)
echo Compilando Adza PCB Studio %VERSION% en Release ^(puede tardar unos minutos^)...
"%CMAKE%" --build "%REL%" --config Release --target Adza_pcb_studio -j %NUMBER_OF_PROCESSORS%
if errorlevel 1 (
    echo.
    echo ERROR: la compilacion fallo ^(ver los mensajes de arriba^). No se empaqueta nada:
    echo el paquete anterior, si lo hay, NO corresponde al codigo actual.
    pause & exit /b 1
)

set "EXE=%REL%\Adza_pcb_studio.exe"
if not exist "%EXE%" set "EXE=%REL%\src\app\Adza_pcb_studio.exe"
if not exist "%EXE%" (
    echo ERROR: la compilacion termino pero no aparece Adza_pcb_studio.exe en %REL%
    pause & exit /b 1
)

rem --- Paquete ------------------------------------------------------------------
if exist "%DESTINO%" rmdir /s /q "%DESTINO%"
if exist "%DESTINO%" (
    echo ERROR: no se pudo borrar %DESTINO% ^(hay algun archivo abierto desde ahi^).
    pause & exit /b 1
)
mkdir "%DESTINO%"
copy /y "%EXE%" "%DESTINO%\" >nul
if errorlevel 1 ( echo ERROR: no se pudo copiar el .exe. & pause & exit /b 1 )

windeployqt --release --compiler-runtime --no-translations "%DESTINO%\Adza_pcb_studio.exe"
if errorlevel 1 ( echo windeployqt fallo. & pause & exit /b 1 )

rem Por si windeployqt no copio las DLL de MinGW
for %%F in (libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll) do (
    if not exist "%DESTINO%\%%F" if exist "%MINGWBIN%\%%F" copy /y "%MINGWBIN%\%%F" "%DESTINO%\" >nul
)
> "%DESTINO%\VERSION.txt" echo Adza PCB Studio %VERSION%

rem ZIP para llevarlo a la laptop
if exist "%ZIP%" del /q "%ZIP%"
powershell -NoProfile -Command "Compress-Archive -Path '%DESTINO%\*' -DestinationPath '%ZIP%' -Force"
if errorlevel 1 ( echo ERROR: no se pudo crear el ZIP. & pause & exit /b 1 )

echo.
echo Listo: Adza PCB Studio %VERSION%
echo   Carpeta: %DESTINO%
echo   ZIP:     %ZIP%
echo Pruebe Adza_pcb_studio.exe desde esa carpeta antes de copiarla.
pause
