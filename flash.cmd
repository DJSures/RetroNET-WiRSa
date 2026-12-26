@echo off
rem Writes the firmware in the folder bin to a WiRSa that is connected by USB: flash.cmd COM5
rem The settings on the board stay. "flash.cmd COM5 clean" erases them, and everything else, first.
setlocal

if "%~1"=="" (
  echo Which port has the board? For example: flash.cmd COM5
  echo These ports are there:
  powershell -NoProfile -Command "Get-CimInstance Win32_PnPEntity | Where-Object Name -match '\(COM\d+\)' | ForEach-Object { '  ' + $_.Name }"
  exit /b 1
)

if not exist "%~dp0bin\retronet.bin" (
  echo Run build.cmd first.
  exit /b 1
)

rem esptool comes with the ESP32 boards of the Arduino IDE.
set TOOL=
for /d %%d in ("%LOCALAPPDATA%\Arduino15\packages\esp32\tools\esptool_py\*") do if exist "%%d\esptool.exe" set TOOL=%%d\esptool.exe

if "%TOOL%"=="" (
  echo esptool was not found. It comes with the ESP32 boards of the Arduino IDE.
  exit /b 1
)

pushd "%~dp0bin"

if /i "%~2"=="clean" "%TOOL%" --chip esp32 --port %1 erase-flash || goto failed

"%TOOL%" --chip esp32 --port %1 --baud 460800 write-flash --flash-mode dio --flash-freq 80m --flash-size 4MB 0x1000 bootloader.bin 0x8000 partitions.bin 0xe000 boot_app0.bin 0x10000 retronet.bin || goto failed

popd
echo Done. Without settings the board now shows the name and the key of its setup network.
exit /b 0

:failed
popd
echo The board was not written. If it does not answer, hold its BOOT button while the first dots appear, and try again.
exit /b 1
