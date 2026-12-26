@echo off
rem Builds the firmware for the RetroDisks WiRSa v3 into the folder bin. Then connect the board and run flash.cmd.
rem Needs the Arduino IDE 2 or arduino-cli with the ESP32 boards of Espressif, version 3.3.12.
setlocal

set CLI=arduino-cli
where arduino-cli >nul 2>nul && goto haveCli

for %%d in ("%LOCALAPPDATA%\Programs\Arduino IDE" "%ProgramFiles%\Arduino IDE") do (
  if exist "%%~d\resources\app\lib\backend\resources\arduino-cli.exe" set CLI=%%~d\resources\app\lib\backend\resources\arduino-cli.exe
)

if "%CLI%"=="arduino-cli" (
  echo Install the Arduino IDE 2 from https://www.arduino.cc/en/software first.
  exit /b 1
)

:haveCli
"%CLI%" core list | findstr /b /c:"esp32:esp32 " >nul

if errorlevel 1 (
  echo The ESP32 boards are missing. This gets them:
  echo   "%CLI%" core install esp32:esp32@3.3.12
  exit /b 1
)

pushd "%~dp0"

rem The clients are inside the firmware, for whoever calls with a terminal program. Within the whole project of PC RetroNET
rem they are taken from there, which needs Node.js. Elsewhere the firmware brings its own.
if not exist ..\..\client\win\retronet.h goto compile
if not exist ..\..\client\win\bin\retro32.exe call ..\..\client\win\build.cmd || goto failed
if not exist ..\..\client\dos\bin\retro.exe call ..\..\client\dos\build.cmd || goto failed
node assets.mjs || goto failed

:compile
set WORK=%TEMP%\retronet-wirsa

rem Without this the names of folders on this computer end up in the firmware.
set HIDE=\"-fmacro-prefix-map=%LOCALAPPDATA%\Arduino15=esp32\"
"%CLI%" compile --jobs 0 --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs,FlashMode=dio --build-property "compiler.c.extra_flags=%HIDE%" --build-property "compiler.cpp.extra_flags=%HIDE%" --build-path "%WORK%" RetroNet || goto failed

if not exist bin mkdir bin
copy /y "%WORK%\RetroNet.ino.bootloader.bin" bin\bootloader.bin >nul || goto failed
copy /y "%WORK%\RetroNet.ino.partitions.bin" bin\partitions.bin >nul || goto failed
copy /y "%WORK%\boot_app0.bin" bin\boot_app0.bin >nul || goto failed
copy /y "%WORK%\RetroNet.ino.bin" bin\retronet.bin >nul || goto failed

popd
echo Built bin\retronet.bin and the three small files it needs. flash.cmd writes them to the board.
exit /b 0

:failed
popd
exit /b 1
