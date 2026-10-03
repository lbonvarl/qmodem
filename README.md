# qmodem

A standalone modem workbench for the **Quectel EC25** on Linux. It takes its ideas from
Quectel QNavigator and is built in Qt 6 / QML to look like part of
[Omarchy](https://omarchy.org): flat surfaces, the active Omarchy theme, live theme switching
and keyboard-first navigation.

![Overview](docs/screenshots/overview.png)

| Area | What you get |
|---|---|
| **Overview** | Signal (RSRP/RSRQ/SINR/RSSI plus a 15 min chart), network, data connection, SIM, GNSS, module health, event log |
| **Radio** | Serving cell (eNB/sector, EARFCN to MHz, bandwidth, TAC), four live charts, neighbour table with the gap to the serving cell, LTE band editor with revert, scan mode and order, roaming, service domain, operator scan and manual selection, cell lock |
| **SIM / eSIM** | Card status, PIN/PUK retries, PIN unlock, lock and change, identity, **eUICC read-out** over AT (EID, SGP.22 versions, free memory, profile list), with leaked logical channels tracked and closed |
| **Data** | Connection through **NetworkManager + ModemManager** (create, edit and delete gsm profiles, connect/disconnect, WWAN radio, route metric), host throughput chart, module PDP contexts, and module-side ping, DNS and NTP |
| **GNSS** | OSM map tinted to the theme (fix, accuracy circle, heading, track), sky plot, per-satellite C/N0 bars, DOP, TTFF, engine control (on/off, cold start, auto-start, output port), NMEA console, GPX/NMEA recording |
| **Terminal** | AT passthrough sharing the controller's queue (no interleaving with polling), history, Tab completion from the command library, a live risk hint, editable quick commands, macros, URCs, optional background traffic, export |
| **Commands** | 115-entry catalogue (3GPP and Quectel), searchable by area, with risk level, EC25 verification status, notes and generated parameter forms |
| **Device** | Identity, temperatures and supply voltage with a chart, the USB interface map, URC port, radio power (ModemManager-aware), reboot |
| **Setup** | Checklist with one-click fixes through `pkexec`: uucp group, ModemManager, the port rule, conflicts, WWAN, data profile, AT session, GNSS |

## How it fits together

```
qmodem (QML UI) ── AppContext ──┬── ModemController ── AtEngine ── /dev/ttyUSB2 (AT, if02)
                                │                                 (exclusive; ModemManager told to ignore it)
                                ├── GnssController ── NmeaDecoder ── /dev/ttyUSB1 (NMEA, if01) or gpsd
                                ├── NetworkManagerClient (nmcli) ─┐
                                ├── ModemManagerClient (mmcli -J) ┴─ data call over cdc-wdm0 (QMI) + ttyUSB3
                                └── TerminalModel, CommandLibrary, Theme, NetStats, SystemStatus, Notifier
```

- **Hybrid design:** ModemManager and NetworkManager do the data call and IP/route/DNS setup
  (no root at runtime). qmodem drives them for connection management, and talks AT and NMEA
  directly on ports ModemManager is told to skip (`packaging/78-qmodem.rules`).
- **`libqmodem` (src/core)** has no GUI dependency. It's shared by the app, the `qmodemctl` CLI,
  the tests and the simulator.
- **The AT engine** runs one command at a time with a priority queue, per-command timeouts
  and a resync after a timeout. It routes URCs, handles commands that complete on a later URC
  (`AT+QPING`, `AT+QIDNSGIP`, `AT+QNTP`), and masks PINs in logs.
- **Parsers** are pure functions tested against real EC25-E captures (identifiers replaced).

## Build

Dependencies on a stock Omarchy install are already present: Qt 6 base, declarative,
shadertools and wayland, plus cmake and ninja.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/src/app/qmodem
```

Or install it as a package: `cd packaging && makepkg -si`.

## First run on the EC25

1. **Port access:** be in the `uucp` group (`sudo usermod -aG uucp $USER`, then log out and back in).
2. **ModemManager:** `sudo systemctl enable --now ModemManager`. NetworkManager needs it for gsm connections.
3. **Port rule:** install `78-qmodem.rules` so ModemManager leaves `ttyUSB1`/`ttyUSB2` to qmodem.
   It keeps `cdc-wdm0` + `ttyUSB3` for the data call:
   ```sh
   sudo packaging/qmodem-setup install-rule     # or the "Install rule" button on the Setup page
   ```
4. Create a gsm profile on the **Data** page (APN, IP type, metric) and connect.

qmodem starts **read-only**, which blocks every write. Turn it off in Settings to change the
modem. AT commands from the terminal and quick commands are then sent as typed. Write buttons
on the other pages ask first (Settings → "Confirm page actions"), and dangerous ones (reboot,
cell lock, PIN changes) always ask.

## Without hardware: the simulator

`qmodem-sim` emulates an EC25 on two pseudo terminals. It answers about 70 AT commands,
including eUICC APDUs with chunked GET RESPONSE, `QPING` URCs and operator scans, and
streams multi-constellation NMEA with a moving fix.

```sh
./build/tools/sim/qmodem-sim            # prints AT=/dev/pts/N NMEA=/dev/pts/M
./build/src/app/qmodem --no-system --at /dev/pts/N --nmea /dev/pts/M
tools/screenshots.sh build              # renders every page offscreen into screenshots/
```

## CLI

```sh
qmodemctl ports                          # discovered USB interfaces (JSON)
qmodemctl status                         # identity, registration, signal, serving cell…
qmodemctl at 'AT+QENG="servingcell"'
qmodemctl eid                            # eUICC EID + profiles
qmodemctl gnss
```

## Omarchy integration

- **Theme:** reads `~/.local/state/omarchy/current/theme/{colors,shell}.toml` (plus
  `~/.config/omarchy/shell.toml`), using the same control tokens as omarchy-shell, and switches
  live with `omarchy theme set`. You can pick another theme for qmodem only in Settings.
  Colour overrides go in `~/.config/qmodem/theme.toml`.
- **Font:** the shell's monospace (JetBrainsMono Nerd Font). Icons are Nerd Font glyphs.
- **Window rule and keybinding:** see `packaging/hyprland.lua.example`.
- **Notifications:** sent through the freedesktop API, so the Omarchy shell renders them.

## Keyboard

`Ctrl+1…0` pages · `Ctrl+R` refresh · `Ctrl+Shift+P` redaction mode (masks IMEI, IMSI, ICCID,
EID, cells, IPs and position, including the map) · `Ctrl+Q` quit. In the terminal: `↑`/`↓`
history, `Tab` completes, `Enter` sends.

## Files

| Path | Content |
|---|---|
| `~/.config/qmodem/qmodem.ini` | settings |
| `~/.config/qmodem/commands.json` | your own command library entries (merged by id) |
| `~/.local/state/qmodem/` | terminal history and logs, GNSS tracks, open-channel marker |
| `~/.cache/qmodem/tiles/` | map tile cache (200 MB) |

See `PLAN.md` for the design and `docs/AT-COMMANDS.md` for the command catalogue.
