# <img src="data/icons/qmodem.svg" alt="" width="56" align="center"> qmodem

**A cellular modem workbench for Linux**, for Quectel EC25 and EG91, Sierra Wireless WP76xx,
Nordic nRF9151 on Thingy:91 X, and Cinterion ELS61-E R2 / Zoom 4625, with a generic 3GPP fallback
for other modems. It covers radio, SIM/eSIM, the data
connection, GNSS and an AT terminal in one window. It takes its ideas from Quectel
QNavigator and is built in C++/Qt 6 to look like part of [Omarchy](https://omarchy.org).
It also runs on macOS with CDC-ACM modems such as the Thingy:91 X ([macOS](docs/MACOS.md))
and on Windows 11 x64 with modem COM ports ([Windows](docs/WINDOWS.md)).

![Overview](docs/screenshots/overview.png)

| | |
|---|---|
| ![Radio](docs/screenshots/radio.png) | ![GNSS](docs/screenshots/gnss.png) |
| ![eSIM: an IoT eUICC (SGP.32) and its eIM](docs/screenshots/esim.png) | ![Commands](docs/screenshots/commands.png) |
| ![Sierra WP76xx radio: band presets](docs/screenshots/wp76-radio.png) | ![Sierra WP76xx device: modem profile](docs/screenshots/wp76-device.png) |
| ![nRF9151 simulator: radio](docs/screenshots/nrf9151-radio.png) | ![nRF9151 simulator: GNSS on the AT port](docs/screenshots/nrf9151-gnss.png) |

## Highlights

- **Several modems, one interface:** qmodem recognises the modem (USB id or ATI/CGMM) and loads its
  profile: ports, driver, command library, quick commands. Pages show what that modem
  supports. Profiles can be overridden or added as JSON files ([MODEMS.md](docs/MODEMS.md)).
- **Radio:** serving cell decoded (eNB/sector, EARFCN to MHz, bandwidth), live
  RSRP/RSRQ/SINR/RSSI charts, a neighbour table with the gap to the serving cell, the LTE band
  editor (EC25 masks, WP76 presets, Nordic runtime masks, Cinterion LTE mask) with revert, access technology, operator scan and
  selection, cell lock (EC25).
- **SIM:** PIN/PUK retries and PIN management.
- **eSIM:** an **eUICC read-out over AT** (EID, SGP.22 versions, free memory, certificate
  issuers, profiles, default SM-DP+, pending notifications) with every logical channel tracked
  and closed (EC25 and Cinterion use CCHO/CGLA; Sierra and Nordic use MANAGE CHANNEL through
  CSIM), and **profile management** (enable, disable, rename, delete, download from an
  activation code or SM-DS, notifications, memory reset) by the Kigen SDK's `lpa`, which reaches
  the eUICC through qmodem. **IoT eUICCs (SGP.32)** get their eIM: poll it for eUICC packages,
  add the first eIM, local downloads, fallback, emergency and rollback, EIS and certificate
  exports, by the SDK's `ipa` ([eSIM](docs/ESIM.md)).
- **Data:** NetworkManager gsm profiles (create, edit, connect, metric), IP/DNS, throughput,
  module PDP contexts, and module-side ping/DNS (EC25, Nordic serial firmware, Cinterion),
  NTP (EC25), and Nordic PSM/eDRX and connectivity statistics.
- **GNSS:** an OSM map recoloured to your theme, sky plot, C/N0 bars, DOP, TTFF, cold start,
  GPX/NMEA recording.
- **Terminal and Commands:**
  - an AT console that shares the polling queue, so it never interleaves with qmodem's own
    queries
  - history, completion and a live risk hint
  - editable quick-command chips
  - a command library (3GPP, Quectel, Sierra, Qualcomm, Nordic, Cinterion) with parameter forms beside
    it, filtered for the connected modem
- **Omarchy-native:** follows the active theme (`colors.toml` + `shell.toml`) and switches
  live, uses the shell's font, Nerd Font icons and keyboard navigation.
- **Safe by default:** read-only mode blocks every write until you turn it off. Redaction mode
  hides identifiers and position when you share your screen.
- **Scriptable:** `qmodemctl` prints JSON for status, eUICC, GNSS and the data connection.

## Requirements

- A supported modem:
  - Quectel EC25 (USB `2c7c:0125`, tested on EC25-E firmware `EC25EFAR08A07M4G`)
  - Quectel EG91 (USB `2c7c:0191`, tested on EG91-E firmware `EG91EFBR06A06M4G`; no GNSS on
    the -E; [details](docs/EG91.md))
  - Sierra Wireless WP76xx (USB `1199:68c0`, tested on a WP7607 `SWI9X07Y_02.37.06.05` on a
    mangOH board)
  - Nordic nRF9151 / Thingy:91 X (USB `1915:910a`, requires an application exposing AT commands;
    [firmware requirements and validation status](docs/NORDIC.md))
  - Cinterion ELS61-E R2 / Zoom 4625 (USB `1e2d:005b`; current profile uses secondary AT if02
    and the ECM host data interfaces; [feature scope and test status](docs/CINTERION.md))
  - other 3GPP modems with a profile of your own (generic commands only)
- Linux with Qt 6.5+ (base, declarative, wayland) and polkit. Omarchy has all of these.
  On Windows 11 x64, install the modem vendor's USB serial driver.
  On macOS 12+, the release's `qmodem.app` includes Qt ([macOS](docs/MACOS.md)).
- Optional: ModemManager + NetworkManager (data connection), gpsd, kigen-sdk (eSIM profile changes).

## Install

```sh
git clone https://github.com/lbonvarl/qmodem.git
cd qmodem/packaging && makepkg -si
```

Release packages are also attached to the
[GitHub releases](https://github.com/lbonvarl/qmodem/releases):
`sudo pacman -U qmodem-2.2.6-1-x86_64.pkg.tar.zst`. For macOS, the release has a universal
`qmodem-2.2.6-macos.zip`; see the [macOS guide](docs/MACOS.md) for installing it.

For Windows, download `qmodem-2.3.1-windows-x64.zip` and follow the [Windows guide](docs/WINDOWS.md).

From source:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
./build/src/app/qmodem
```

On macOS, build with Homebrew's Qt as described in the [macOS guide](docs/MACOS.md#building-from-source).

## First run

On Windows, start with the [COM-port setup](docs/WINDOWS.md#modems).
On macOS, use the [Thingy:91 X setup](docs/MACOS.md).
On Linux, open **Setup** (`Ctrl+0`) and follow the checklist. In short:

1. Be in the `uucp` group, then log out and back in.
2. For EC25/WP76/Cinterion host data, enable ModemManager: `sudo systemctl enable --now ModemManager`.
3. Make sure the port rule is active. It's installed by the package; for source builds use
   **Install rule**. It reserves the profile's AT ports for qmodem and leaves EC25/WP76 QMI,
   Thingy:91 X trace, and Cinterion primary AT plus ECM interfaces available to their system
   managers. Setup checks that the rule lists your modem when USB discovery is used.
4. On EC25/WP76 and Cinterion, create a host data profile on **Data** and connect. On Thingy:91 X,
   follow [Nordic setup](docs/NORDIC.md): cellular data runs on the device, and GNSS
   uses the shared AT port with serial modem firmware.

## Documentation

| Document | For |
|---|---|
| [Windows](docs/WINDOWS.md) | Native build, USB driver and COM-port setup |
| [User guide](docs/USER-GUIDE.md) | Every page, the terminal and quick commands, safety, privacy, theming, CLI, files, troubleshooting |
| [Modems](docs/MODEMS.md) | Supported modems and their features, recognition, profile files, adding a modem |
| [Nordic / Thingy:91 X](docs/NORDIC.md) | Firmware choice, supported features, limitations, review findings and tests |
| [Quectel EG91](docs/EG91.md) | EG91-E validation, bands, no GNSS on the -E, 3G readings, differences from the EC25 |
| [Cinterion ELS61-E R2](docs/CINTERION.md) | USB interfaces, radio/SIM/data support, CMUX decision, limitations and validation status |
| [eSIM](docs/ESIM.md) | Profile management with the Kigen SDK, the APDU bridge and safety |
| [Developer guide](docs/DEVELOPER.md) | Architecture, drivers and the state model, extending the library and parsers, simulator, tests, CI, releasing |
| [AT command catalogue](docs/AT-COMMANDS.md) | Commands by area, with risk and verification status (EC25, WP7607, nRF9151, Cinterion) |
| [Design](docs/DESIGN.md) | Original plan, engine evaluation and the decisions taken |
| [Changelog](CHANGELOG.md) | Release notes |
| `man qmodem`, `man qmodemctl` | Command-line reference |

## Command line

```sh
qmodemctl status                      # identity, registration, signal, serving cell… (JSON)
qmodemctl at 'AT+QENG="servingcell"'
qmodemctl eid                         # eUICC EID and profiles
qmodemctl esim listProfiles --all     # the Kigen lpa through qmodem (JSON)
qmodemctl esim --tool ipa list        # the SGP.32 ipa: the eUICC's eIMs
qmodemctl bridge                      # serve the eUICC to lpa/ipa --tcp
qmodemctl profiles                    # known modem profiles
qmodemctl --cmux status               # Nordic AT/GNSS through CMUX
qmodemctl connect "My profile"        # through NetworkManager
qmodem-sim --model els61              # simulated ec25 (default), eg91, wp76, nrf9151*, els61
qmodem-sim --euicc sgp32              # with an IoT eUICC (SGP.32) and its eIM
qmodem-sim --model nrf9151-sm          # Nordic Serial Modem on the AT PTY
qmodem --no-system --at /dev/pts/N --nmea /dev/pts/M   # run against qmodem-sim
```

## Status

Integrated: Quectel EC25 and EG91, Sierra Wireless WP76xx, Nordic nRF9151 and Cinterion ELS61-E R2.
The Cinterion ELS61-E R2 (`1e2d:005b`, firmware `02.000`) has hardware-validated AT
telemetry, eUICC read-out and module-side ping/DNS. Host ECM connectivity remains a separate
validation item; see [Cinterion guide](docs/CINTERION.md).
Nordic USB discovery
and native read-only telemetry were checked on a connected Thingy:91 X. It now runs
modem firmware 2.0.4 and Serial Modem 1.0.1 with GNSS/CMUX/PPP enabled. Since 1.3.0,
qmodem automatically opens CMUX for supported Nordic firmware and exposes a separate
PPP serial port on the Data page. AT commands, SIM status and GNSS start/status/stop
were checked through the native transport. The patched Serial Modem application
also streams real NMEA and satellite data over CMUX; 80 sentences passed checksum
checks in a 16-second hardware measurement. No position fix was acquired in that
test. Radio writes and network application features have simulator coverage;
cellular PPP connectivity remains unverified (see [Nordic guide](docs/NORDIC.md)).
Other modems get generic 3GPP support through a profile. SMS/USSD screens are not included; the
commands are in the library and work from the terminal. eSIM profile management (2.0) runs the
Kigen SDK's `lpa` through qmodem: reads, nickname and profile switching are validated on the
EC25.
macOS support (2.2) is built and tested in CI against the simulator; it has not been validated
on hardware yet ([macOS](docs/MACOS.md)).

## License

Copyright (C) 2026 Loic Bonvarlet.

qmodem is free software under the [GNU General Public License](LICENSE), version 3 or, at your
option, any later version. It comes with no warranty. If you distribute a modified qmodem, for
example with support for another modem, you must make its source available under the same license.

Third-party parts keep their own licenses: the Font Awesome font
([OFL 1.1](data/fonts/FontAwesome-OFL.txt)) and the Nordic Serial Modem sources that
`tools/nordic/serial-modem-1.0.1-nmea.patch` modifies.

Support for another modem is welcome as a pull request: see [CONTRIBUTING](CONTRIBUTING.md).
