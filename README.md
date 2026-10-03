# qmodem

**A cellular modem workbench for Linux**, for the Quectel EC25 and the Sierra Wireless WP76xx,
with a generic 3GPP fallback for other modems. It covers radio, SIM/eSIM, the data
connection, GNSS and an AT terminal in one window. It takes its ideas from Quectel
QNavigator and is built in C++/Qt 6 to look like part of [Omarchy](https://omarchy.org).

![Overview](docs/screenshots/overview.png)

| | |
|---|---|
| ![Radio](docs/screenshots/radio.png) | ![GNSS](docs/screenshots/gnss.png) |
| ![Commands](docs/screenshots/commands.png) | ![SIM / eSIM](docs/screenshots/sim.png) |
| ![Sierra WP76xx radio: band presets](docs/screenshots/wp76-radio.png) | ![Sierra WP76xx device: modem profile](docs/screenshots/wp76-device.png) |

## Highlights

- **Several modems, one interface:** qmodem recognises the modem (USB id or ATI) and loads its
  profile: ports, driver, command library, quick commands. Pages show what that modem
  supports. Profiles can be overridden or added as JSON files ([MODEMS.md](docs/MODEMS.md)).
- **Radio:** serving cell decoded (eNB/sector, EARFCN to MHz, bandwidth), live
  RSRP/RSRQ/SINR/RSSI charts, a neighbour table with the gap to the serving cell, the LTE band
  editor (EC25 masks, WP76 presets) with revert, access technology, operator scan and
  selection, cell lock (EC25).
- **SIM / eSIM:** PIN/PUK retries and PIN management, and an **eUICC read-out over AT** (EID,
  SGP.22 versions, free memory, profile list) with every logical channel tracked and closed.
- **Data:** NetworkManager gsm profiles (create, edit, connect, metric), IP/DNS, throughput,
  module PDP contexts, and module-side ping, DNS and NTP (EC25).
- **GNSS:** an OSM map recoloured to your theme, sky plot, C/N0 bars, DOP, TTFF, cold start,
  GPX/NMEA recording.
- **Terminal and Commands:**
  - an AT console that shares the polling queue, so it never interleaves with qmodem's own
    queries
  - history, completion and a live risk hint
  - editable quick-command chips
  - a 145-entry command library (3GPP, Quectel, Sierra, Qualcomm) with parameter forms beside
    it, filtered for the connected modem
- **Omarchy-native:** follows the active theme (`colors.toml` + `shell.toml`) and switches
  live, uses the shell's font, Nerd Font icons and keyboard navigation.
- **Safe by default:** read-only mode blocks every write until you turn it off. Redaction mode
  hides identifiers and position when you share your screen.
- **Scriptable:** `qmodemctl` prints JSON for status, eUICC, GNSS and the data connection.

## Requirements

- A supported modem:
  - Quectel EC25 (USB `2c7c:0125`, tested on EC25-E firmware `EC25EFAR08A07M4G`)
  - Sierra Wireless WP76xx (USB `1199:68c0`, tested on a WP7607 `SWI9X07Y_02.37.06.05` on a
    mangOH board)
  - other 3GPP modems with a profile of your own (generic commands only)
- Linux with Qt 6.5+ (base, declarative, wayland) and polkit. Omarchy has all of these.
- Optional: ModemManager + NetworkManager (data connection), gpsd, lpac (eSIM profile changes).

## Install

```sh
git clone https://github.com/lbonvarl/qmodem.git
cd qmodem/packaging && makepkg -si
```

Release packages are also attached to the
[GitHub releases](https://github.com/lbonvarl/qmodem/releases):
`sudo pacman -U qmodem-1.1.0-1-x86_64.pkg.tar.zst`.

From source:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
./build/src/app/qmodem
```

## First run

Open **Setup** (`Ctrl+9`) and follow the checklist. In short:

1. Be in the `uucp` group, then log out and back in.
2. Enable ModemManager: `sudo systemctl enable --now ModemManager`.
3. Make sure the port rule is active. It's installed by the package; for source builds use
   **Install rule**. It hands the NMEA and AT ports (`ttyUSB1`, `ttyUSB2`) to qmodem and leaves
   the QMI port (`cdc-wdm0`) to ModemManager. Setup checks that the rule lists your modem.
4. Create a data profile on the **Data** page and connect.

## Documentation

| Document | For |
|---|---|
| [User guide](docs/USER-GUIDE.md) | Every page, the terminal and quick commands, safety, privacy, theming, CLI, files, troubleshooting |
| [Modems](docs/MODEMS.md) | Supported modems and their features, recognition, profile files, adding a modem |
| [Developer guide](docs/DEVELOPER.md) | Architecture, drivers and the state model, extending the library and parsers, simulator, tests, CI, releasing |
| [AT command catalogue](docs/AT-COMMANDS.md) | Commands by area, with risk and verification status (EC25, WP7607) |
| [Design](docs/DESIGN.md) | Original plan, engine evaluation and the decisions taken |
| [Changelog](CHANGELOG.md) | Release notes |
| `man qmodem`, `man qmodemctl` | Command-line reference |

## Command line

```sh
qmodemctl status                      # identity, registration, signal, serving cell… (JSON)
qmodemctl at 'AT+QENG="servingcell"'
qmodemctl eid                         # eUICC EID and profiles
qmodemctl profiles                    # known modem profiles
qmodemctl connect "My profile"        # through NetworkManager
qmodem-sim --model wp76               # simulated EC25 (default) or WP7607 on two PTYs
qmodem --no-system --at /dev/pts/N --nmea /dev/pts/M   # run against qmodem-sim
```

## Status

Supported: the Quectel EC25 and the Sierra Wireless WP76xx; other modems get generic 3GPP
support through a profile. SMS/USSD screens and eSIM profile management (left to lpac) are
not included; the commands are in the library and work from the terminal.
