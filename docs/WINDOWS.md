# qmodem on Windows

Extract `qmodem-2.2.6-windows-x64.zip` and run the executables in `qmodem/bin`.
qmodem 2.2.6 builds natively on Windows 11 x64. Use the vendor's Windows USB
serial driver for the modem. The first Windows hardware target is the Quectel EC25.

## Connect a modem

1. Plug in the modem and open Device Manager **Ports (COM & LPT)**. An EC25
   exposes separate **Quectel USB AT Port** and **Quectel USB NMEA Port** entries.
2. Run `qmodemctl.exe ports` or open qmodem. The port list matches USB interface
   numbers against the modem profile. Keep the DM diagnostic port free.
3. If automatic selection fails, use the port picker or pass the ports explicitly.
   Here COM4 is AT and COM6 is NMEA. Substitute the names shown by Device Manager.

   ```powershell
   .\qmodemctl.exe --port COM4 --profile quectel-ec25 at 'AT+CGMM'
   .\qmodem.exe --at COM4 --nmea COM6 --profile quectel-ec25
   ```

Open one program at a time on each COM port. Close serial consoles and vendor
tools before connecting. For GNSS, connect a suitable antenna, open **GNSS**
and enable the engine through qmodem's write guard. A running engine can return
NMEA sentences before it has a position fix.

## Platform scope

AT, radio and SIM queries, direct eUICC reads, and serial NMEA are available
through the modem. Windows manages the host data connection separately.
The Kigen TCP APDU bridge requires Linux peer authentication. CMUX AT
transport is available, while the PPP pseudo-terminal and the qmodem simulator
require a Unix PTY. Windows CTest builds the portable suites. The serial
session should also be checked against hardware.

## Build from source

Use the [MSYS2 UCRT64 environment](https://www.msys2.org/docs/environments/).
Run these commands from the checkout in a UCRT64 shell.

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-qt6-base \
  mingw-w64-ucrt-x86_64-qt6-declarative mingw-w64-ucrt-x86_64-qt6-shadertools \
  mingw-w64-ucrt-x86_64-qt6-serialport
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
cmake --build build --target qmodem_qmllint
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
./build/qmodem.exe
```

To stage the application and its runtime as a ZIP from that same shell, run
`packaging/windows/make-zip.sh build dist`.
