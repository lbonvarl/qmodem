# qmodem on Windows

qmodem 2.3.1 runs on Windows 11 x64. See [the port notes](WINDOWS-PORT.md) for the implementation history.

**Status:** checked on hardware on 2026-11-17, on Windows 11 Pro 23H2 (build 22631), with
the portable zip:

- a Nordic Thingy:91 X (modem firmware 2.0.4, Serial Modem 1.0.1) on Windows' own USB serial
  driver, with discovery, the AT session over CMUX, GNSS, eSIM through the Kigen SDK and
  `qmodemctl`;
- a Quectel EC25 (EC25EFAR08A07M4G) on Quectel's Windows drivers, with discovery, the AT
  session, GNSS and the host data connection through Windows' mobile broadband service.

The test suites run on Windows against the simulator, which serves named pipes there.

For v2.3.0, the portable ZIP was checked with the EC25 (EC25EFAR08A07M4G) on
Windows 11 Pro build 26300. USB discovery matched the AT, NMEA, diagnostic and
modem ports. The modem reported a ready SIM and roaming registration. Windows
Mobile Broadband reported the cellular interface with its radio on and the link
disconnected. This pass used read-only queries and left GNSS and cellular
connection settings untouched.

## Install

Unzip `qmodem-2.3.1-windows-x64.zip` anywhere. The `qmodem` folder holds everything, Qt and
the Microsoft C++ runtime included, so nothing else has to be installed:

```
qmodem\qmodem.exe        the GUI, with the options of qmodem(1)
qmodem\qmodemctl.exe     qmodemctl(1)
qmodem\qmodem-sim.exe    the simulator
```

The executables are not signed. A copy downloaded with a browser makes SmartScreen say "Windows
protected your PC": choose **More info** → **Run anyway**, or tick **Unblock** in the zip's
Properties before unzipping. Double-click `qmodem.exe` to start the GUI; start it from a
terminal to see its log.

## Modems

| Modem | Driver | What Windows shows |
|---|---|---|
| Nordic Thingy:91 X | Windows' own USB serial driver (`usbser`): nothing to install | Two COM ports: the AT port (interface 1) and the modem trace port (interface 4) |
| Quectel EC25, EG91 | Quectel's Windows USB drivers (from Quectel) | COM ports for DM, NMEA, AT and the modem, and a "Quectel Wireless Ethernet Adapter" for data |
| Sierra Wireless WP76xx | Sierra Wireless' drivers | COM ports for DM, NMEA and AT, plus a Sierra Wireless Mobile Broadband Network Adapter |
| Cinterion ELS61 | Not tested | |

With the GUI closed, check that qmodem finds the modem and its ports:

```
qmodemctl ports
```

The result shows `"found": true`, the profile, and the COM port of each role (`at`, `nmea`,
`dm`, `modem`). `usbSerialPorts` lists every USB COM port with its USB id, interface number,
product name and serial number. If `at` is empty or wrong, name the port yourself, and please
report the `ports` output:

```
qmodemctl --port COM7 at AT+CGMM
qmodem --at COM7 --profile nordic-nrf9151
```

**A COM port takes one program at a time on Windows.** If another program has it open (nRF
Connect, a terminal, a second qmodem), qmodem says "port busy" and retries. There is no group,
udev rule or exclusive-port setting to set up. The Nordic firmware requirements are the same as
on Linux ([Nordic guide](NORDIC.md)).

## What differs from Linux

| Feature | Windows |
|---|---|
| AT session, radio, SIM, device, terminal, command library | Same as Linux |
| GNSS: the EC25's NMEA port, the Nordic Serial Modem over the AT/CMUX channel, ping, DNS | Same as Linux |
| Nordic CMUX | The AT channel, which also carries GNSS. There is no PPP serial port: Windows has no PTY to offer one |
| USB discovery, plug and unplug | SetupAPI and device notifications instead of sysfs and udev |
| Host data connection | Windows' mobile broadband service instead of NetworkManager and ModemManager ([below](#host-data-connection)) |
| eSIM profile changes through the Kigen SDK | The SDK's Windows build (`lpa.exe`, `ipa.exe`), [below](#esim) |
| Port rule, `uucp` group, polkit helper, "Exclusive AT port" | Not needed: Setup and Settings hide them |
| Desktop notifications, Omarchy themes | Not available; the bundled qmodem themes apply |
| Ctrl+C in `qmodemctl` | Shuts down as on Linux: eUICC channels are closed, a CMUX link returns to plain AT |

Icons come from a Nerd Font when one is installed, otherwise from the bundled Font Awesome 4.7.
The monospace font is JetBrainsMono Nerd Font when installed, else Cascadia Mono, else Consolas.

Files:

| What | Where |
|---|---|
| Settings | `%APPDATA%\qmodem\qmodem.ini` (`%XDG_CONFIG_HOME%\qmodem\` when set) |
| Terminal history and logs, GPX tracks, eSIM exports | `%LOCALAPPDATA%\State\qmodem\` (`%XDG_STATE_HOME%\qmodem\` when set) |
| Your modem profiles, `commands.json`, `theme.toml` | `%LOCALAPPDATA%\qmodem\` |
| Map tile cache | `%LOCALAPPDATA%\cache\qmodem\tiles\` |

## Host data connection

On Linux, NetworkManager over ModemManager brings the data link up. On Windows, a modem whose
driver presents a mobile broadband interface (the EC25 with Quectel's drivers, an MBIM modem)
belongs to Windows' mobile broadband service: the one behind Settings → Network & internet →
Cellular. qmodem's Data page drives that service:

- the mobile radio switch;
- the connection state, and the adapter's address, gateway and DNS once connected;
- Connect and Disconnect, with a profile;
- the service's profiles for the current SIM: APN, user name and password, connect
  automatically, home network only. Windows has neither an IP type nor a route metric for them.

The service never opens a COM port, so qmodem keeps the AT port meanwhile. Windows names the
profiles that the modem itself provisions `!!##MBIMModemProvisionedContext…##<ICCID>`; those
come back whenever the SIM does, so qmodem shows them as **Modem · Internet** and
**Windows · provisioned** (for the one Windows makes from its operator database) and does not
rename them. The Thingy:91 X has no such interface.

The Data page matches the Windows mobile broadband adapter to the USB modem in the current
session. With multiple modems attached, use `qmodemctl ports` to find their AT ports and pass
`--port` to select the adapter in the CLI:

```powershell
qmodemctl --port COM9 data
```

Without `--port`, CLI data commands use Windows' first mobile broadband interface.

**Roaming:** Windows connects only on the home network unless roaming is allowed, and an IoT
SIM always roams. When Connect is refused while roaming, allow it in Settings → Network &
internet → Cellular → **Roaming options**, if the SIM's roaming costs allow. The command
`netsh mbn show dataroamcontrol` shows the current setting.

## eSIM

Profile changes run the Kigen SDK's `lpa.exe` and `ipa.exe`, as `lpa` and `ipa` on Linux
([eSIM](ESIM.md)). Unpack the SDK's Windows build anywhere, then either:

- add its folder to `PATH`;
- set the variable `KIGEN_SDK` to its folder; or
- copy `lpa.exe` and `ipa.exe` next to `qmodem.exe`.

qmodem looks for the tools when it starts. The eSIM page shows their paths and version, and
`qmodemctl esim getEid` reads the EID through them. Reading the eUICC works without the SDK.

## Troubleshooting

| Symptom | Cause and fix |
|---|---|
| "port busy: another program has it open" | Another program holds the COM port (`Access is denied`, or `error 170` with Quectel's driver). Close it, or click Disconnect in the other qmodem |
| Connect on the Data page fails with `0x8007139F` | Windows refuses to connect while roaming: see [Roaming](#host-data-connection) |
| A Windows dial-up connection on the EC25's modem port fails with 619 or 829 | The modem answers `CONNECT`, then drops the call as PPP starts. Context 1 is held by the module's own TCP/IP stack (`AT+QIACT?` shows it active; qmodem's ping, DNS and clock use it) or by the mobile broadband link. A second context with the same APN is refused too. Release it with `AT+QIDEACT=1` and disconnect the mobile broadband link, then dial `*99***1#`. Windows' modem log (Device Manager → the modem → Diagnostics → Append to Log) is written to `C:\Windows\ModemLogs` |
| Letters drawn as boxes in `--screenshot` captures | The offscreen platform reads fonts from a folder: set `QT_QPA_FONTDIR=C:\Windows\Fonts` |
| `lpa.exe` "not found" | See [eSIM](#esim). An environment variable changed in Settings reaches programs started afterwards |

## Hardware test checklist (nRF9151)

Run on 2026-11-17 with the portable zip, as on macOS ([macOS](MACOS.md#hardware-test-checklist-nrf9151)):

| # | Check | Result on Windows |
|---|---|---|
| 1 | `qmodemctl ports` finds the AT port | Passed: COM7 (`at`) and COM8 (`dm`), and the EC25's four ports with their roles |
| 2 | `qmodemctl --port <at> at AT+CGMM` answers `nRF9151-LACA` | Passed |
| 3 | GUI: Setup shows the modem and the AT session; Overview shows the model and firmware | Passed, unaided discovery, the session over CMUX |
| 4 | SIM: **Enable SIM** (`+CFUN=41`) reads the ICCID and IMSI | The ICCID and IMSI are read. The action was not exercised: the SIM was already active |
| 5 | Device: **Radio on** (`+CFUN=1`); Radio shows registration and the serving cell | Registration (roaming) and the serving cell (LTE-M band 20, EARFCN, cell, PCI, TAC) shown. The action was not exercised: the radio was already on |
| 6 | GNSS (outdoors): the receiver starts and NMEA arrives over the AT channel | Data arrives over the AT channel, with the receiver running; indoors, so no fix |
| 7 | Terminal: `AT#XSMVER` reports the Serial Modem version | Passed: v1.0.1 |

Also checked: unplugging and plugging the Thingy back in (its ports leave the picker and return,
and the session reconnects), and the EID read through `lpa.exe`. Ctrl+C in `qmodemctl` was
checked against the simulator.

| Modem | On Windows |
|---|---|
| Nordic Thingy:91 X (nRF9151) | Tested: the checklist above |
| Quectel EC25 | Tested: discovery and roles, the AT session, GNSS with a fix, and host data through the mobile broadband service (connected, with roaming allowed) |
| Sierra Wireless WP7607 | Tested: discovery, the AT session, NMEA reception and per-modem Windows Mobile Broadband status with an EC25 attached |
| Quectel EG91, Cinterion ELS61 | Not tested on Windows |

## Building from source

You need Visual Studio 2022 Build Tools with the C++ workload, Qt 6.8.3 for `msvc2022_64`
(with `qtshadertools`; for example `aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -m
qtshadertools`), CMake, Ninja, Git for Windows and Python 3. In an x64 Native Tools Command Prompt for VS 2022:

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64 -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl
cmake --build build
set PATH=C:\Qt\6.8.3\msvc2022_64\bin;%PATH%
cmake --build build --target qmodem_qmllint
ctest --test-dir build --output-on-failure
build\qmodem.exe
```

Name `cl` as the compiler when a MinGW GCC is also on `PATH`. The executables land in `build\`.
To make the portable zip and check it runs without Qt:

```
python packaging\windows\make-zip.py build dist
python packaging\windows\smoke-test.py dist\qmodem-X.Y.Z-windows-x64.zip dist\smoke
```
