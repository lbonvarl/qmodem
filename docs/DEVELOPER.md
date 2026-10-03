# qmodem developer guide

How the code is organised, how to extend it, and how to test and release it.
The original design and its decisions are in [DESIGN.md](DESIGN.md).

## Source tree

```
qmodem/
├── CMakeLists.txt            top level: Qt 6.5+, C++20, subdirectories, install rules
├── data/
│   ├── commands.json         command library (115 entries, 5 macros), embedded as :/qmodem/commands.json
│   └── themes/*.toml         fallback palettes when no Omarchy theme is found
├── src/core/                 libqmodem: QtCore/Network/DBus only, no GUI
│   ├── at/                   AtEngine, AtParse (field tokenizer), ErrorCodes (CME/CMS/SW)
│   ├── controller/           ModemController (session, polling, actions), GnssController
│   ├── device/               Discovery (sysfs → port roles)
│   ├── ec25/                 Ec25Parsers (pure functions), Ec25Tables (EARFCN, bands, codes)
│   ├── gnss/                 NmeaDecoder
│   ├── library/              CommandLibrary (JSON, risk classification, build, completion)
│   ├── serial/               SerialPort (raw termios + QSocketNotifier)
│   ├── system/               ModemManagerClient (mmcli -J), NetworkManagerClient (nmcli),
│   │                         SystemStatus (+ pkexec helper), NetStats, Notifier, Process
│   ├── terminal/             TerminalModel (AT console model)
│   ├── uicc/                 BER-TLV, ES10 APDUs, EID / profile / EuiccInfo2 decoding
│   └── util/                 Settings, Series (time series), TomlLite
├── src/app/                  the GUI
│   ├── main.cpp              options, singletons, QML engine
│   ├── AppContext            builds and wires the backend; QML singleton "App"
│   ├── Theme                 Omarchy colors.toml/shell.toml → tokens; QML singleton "Theme"
│   ├── LineChart, SkyPlot    QQuickPaintedItem charts
│   ├── TileNetwork           NAM factory: User-Agent + disk cache for map tiles
│   ├── shaders/maptint.frag  map tile recolouring (compiled with qt_add_shaders)
│   └── qml/                  Main, Fmt/Icons/Ui singletons, components/, pages/
├── src/cli/                  qmodemctl
├── tools/sim/                qmodem-sim (PTY EC25 simulator)
├── tools/screenshots.sh      renders pages offscreen against the simulator
├── tests/                    QtTest suites
├── packaging/                PKGBUILD, desktop file, udev rule, qmodem-setup, Hyprland example
└── docs/                     user guide, developer guide, design, AT command catalogue, man pages
```

## Architecture

```
QML pages ──► App (AppContext) ──┬─► ModemController ──► AtEngine ──► SerialPort ──► /dev/ttyUSB2
                                 │        │ poll groups, actions, eUICC, events, Series
                                 ├─► GnssController ──► NmeaDecoder ◄── SerialPort /dev/ttyUSB1 | gpsd :2947
                                 ├─► TerminalModel ──► ModemController::sendRaw (same queue)
                                 ├─► NetworkManagerClient ──► nmcli ──► NetworkManager ──► ModemManager (cdc-wdm0)
                                 ├─► ModemManagerClient ──► mmcli -J (state, ports, conflicts)
                                 ├─► SystemStatus ──► pkexec qmodem-setup
                                 └─► CommandLibrary, Settings, NetStats, Notifier
```

### AtEngine (`src/core/at`)

- **One command at a time.** A priority queue (Interactive > Action > Poll) with stable
  ordering. A 15 ms gap separates commands.
- **Completion:** final result codes (`OK`, `ERROR`, `+CME/+CMS ERROR`, `NO CARRIER`, `CONNECT`).
  A request can also set `urcPrefix` + `urcDone`: it then completes when the predicate accepts
  the URC lines collected after `OK` (`+QPING`, `+QIURC "dnsgip"`, `+QNTP`).
- **URC routing:** a line is a URC when its prefix is a known URC prefix *and* differs from the
  prefix of the command in flight (`AT+CEREG?` owns `+CEREG`). Echo of the command is ignored.
- **Timeouts:** per request. After a timeout the next command is preceded by a bare `AT` to
  resync the line.
- **Sensitive requests** (`AtRequest::sensitive`) are masked in `lineSent` and in the result.
- **Activity** (`Idle`/`Sending`/`Receiving`) drives the status-strip dot. Receiving is held
  150 ms after the last byte.

### ModemController (`src/core/controller`)

- **Session:**
  - discovery, or `--at`/`--nmea` overrides
  - opening the port (exclusive by default) and `ATE0`, `AT+CMEE=2`
  - `ready`, or `hold` while ModemManager still owns the port
  - reconnection after a port is lost
- **Poll groups:**
  - `fast` (QCSQ, serving cell)
  - `medium` (registration, operator, network info, neighbours, packet data)
  - `slow` (temperatures, voltage, clock, SIM, CFUN, GNSS state)
  - one-shot `identity`, `sim`, `config` and `gnss` groups at start and on `refresh(area)`

  A group isn't re-queued while it's still in flight.
- **State** is exposed as `QVariantMap`/`QVariantList` properties (`identity`, `sim`, `network`,
  `serving`, `neighbours`, `signal`, `radioConfig`, `packet`, `health`, `gnssEngine`, `uicc`,
  `diagnostics`, `events`) plus `Series` objects for charts.
- **Actions** go through `runAction()`. It checks read-only mode and readiness, runs commands
  in sequence, emits `actionFinished(name, ok, message)` and refreshes the affected areas.
- **eUICC:**
  - `AT+CCHO` on the ISD-R, then STORE DATA APDUs with `AT+CGLA`
  - `61xx`/`6Cxx` answers followed with GET RESPONSE
  - every channel tracked, persisted in `open-channels` and closed on exit or the next start

### Hybrid data path

- **NetworkManager** owns the connection. `NetworkManagerClient` shells out to `nmcli` (terse
  output, escaped `:`) and refreshes in a chain: general → devices → device details → gsm
  profiles → per-profile details. It emits `refreshed()` at the end of a cycle.
- **ModemManager** owns `cdc-wdm0` and `ttyUSB3`. `78-qmodem.rules` sets `ID_MM_PORT_IGNORE` on
  interfaces 01 and 02, so qmodem can own them.
- **Conflict check:** `AppContext::updateIntegration()` compares ModemManager's port list with
  qmodem's ports and puts the controller on hold if they overlap.

### Theme (`src/app/Theme.*`)

- **Sources:**
  - colours from `colors.toml`
  - from `shell.toml`: `[controls]` alphas and border width, `[font] base-size`, `[spacing] scale`
  - user overrides from `~/.config/omarchy/shell.toml` and `~/.config/qmodem/theme.toml`
- **Live reload:** a `QFileSystemWatcher` on the Omarchy state directory, re-armed after every
  reload because `omarchy theme set` replaces the directory.
- **QML:** reads `Theme.<token>` and uses `Theme.alpha()`, `Theme.mix()`, `Theme.quality(q)`
  and `Theme.constellation(system)`.

### QML

- **Singletons:**
  - `App` (backend) and `Theme` are registered at runtime under `Qmodem.Core`
  - `Fmt` (formatting), `Icons` (Nerd Font glyphs) and `Ui` (confirm, toast and navigation bus)
    are QML singletons of the `Qmodem` module
- **Components:** reusable building blocks such as `Card`, `Field`, `DataTable`, `QButton`,
  `QToggle`, `QField`, `QCombo`, `SlippyMap` and `TerminalView`.
- **Module location:** the module is embedded at `:/qt/qml/Qmodem`. Files in `components/` and
  `pages/` are flattened with `QT_RESOURCE_ALIAS`, so every type is visible module-wide.
- **Layout rules that avoid binding loops:**
  - Never derive a child's preferred width from the parent's width inside a layout. `DataTable`
    and `Field` size their cells from their own width.
  - Coerce optional values to bool (`!!x`) before assigning them to `visible` or `enabled`.

## Extending

### Add a command to the library

Edit `data/commands.json` (or `~/.config/qmodem/commands.json` locally):

```json
{ "id": "qcfg.risignaltype", "area": "power", "template": "AT+QCFG=\"risignaltype\",\"{type}\"",
  "summary": "RI signal output", "risk": "W",
  "params": [ { "name": "type", "type": "enum", "default": "respective",
                "options": [ { "value": "respective", "label": "Respective" }, { "value": "physical", "label": "Physical" } ] } ] }
```

- **`risk`:** `R`, `W` or `!`. It drives read-only blocking and the risk hint.
- **`match`:** an optional regex for classifying typed commands. Without it, the template
  becomes the pattern, with `{param}` matching anything.
- **`urc`:** for commands that finish on a later result. Also add a completion predicate in
  `ModemController::sendRaw` if the default (first URC line) isn't enough.
- **Other fields:** `timeoutMs`, `sensitive`, `notes`, and `ec25` (`verified`, `unsupported`,
  or absent).

`tst_library` checks that the file loads and classifies a set of commands.

### Add a value to a page

1. Write a pure parser in `Ec25Parsers` (`QStringList lines → QVariantMap`) with a test in
   `tst_parsers` using a captured response, with identifiers replaced.
2. Add a `Step` to the right poll group in `ModemController` (`fastSteps()`, `mediumSteps()`, …)
   that stores the result in a state map and emits its signal.
3. Bind it in QML: `Field { label: qsTr("…"); value: App.modem.<map>.<key> }`.
4. Teach `qmodem-sim` the command so the UI and the session test exercise it.

### Add a modem action

Add a `Q_INVOKABLE` to `ModemController` that validates its arguments and calls
`runAction(name, commands, refreshAreas, timeoutMs)`. In QML, wrap the call in
`Ui.guarded(title, message, risk, () => App.modem.yourAction(...))`.

## Testing

```sh
cmake -S . -B build -G Ninja && cmake --build build
ctest --test-dir build --output-on-failure
```

| Suite | Covers |
|---|---|
| `tst_parsers` | Every EC25 parser against real captures, plus radio tables and error codes |
| `tst_nmea` | Checksums, coordinates, GGA/RMC/GSA/GSV (NMEA 4.10 signal ids), GnssController track, TTFF, GPX |
| `tst_euicc` | BER-TLV, APDU builders, EID, ICCID BCD, profile list, EuiccInfo2 |
| `tst_toml` | Theme file parsing |
| `tst_library` | Library loading, risk classification, build, completion, user overrides |
| `tst_atengine` | The engine on a PTY: echo, CME errors, URC routing, URC completion, timeout and resync, priorities, activity states, PIN masking |
| `tst_system` | nmcli terse parsing, profile arguments, mmcli JSON, sysfs discovery on a fake tree |
| `tst_session` | End to end against `qmodem-sim`: session, state, read-only guard, eUICC, ping, writes, terminal, quick commands, GNSS |

Tests don't touch your settings: `tst_session` runs QStandardPaths in test mode.

**Without hardware:** `qmodem-sim` prints its PTYs. Run `qmodem --no-system --at … --nmea …`, or
`tools/screenshots.sh build` to render every page into `screenshots/`. Use
`PAGES="radio gnss"` and `DELAY=ms` to narrow it down, and
`XDG_CONFIG_HOME=/tmp/x tools/screenshots.sh` for a clean settings file. Screenshots use GPU
rendering when available (the map tint needs it). CI forces the software renderer.

**On hardware:** `qmodemctl status`, `eid`, `gnss` and `data` are quick read-only smoke tests.
Run them with the GUI closed.

## CI

`.github/workflows/ci.yml` runs in an Arch container on every push:
1. builds the project
2. runs `ctest`
3. installs into a staging directory and runs the *installed* binary from outside the build
   tree, which catches QML module packaging problems
4. renders four pages against the simulator and uploads them as an artifact

## Releasing

1. Update `CHANGELOG.md`, the `project(VERSION …)` in `CMakeLists.txt`, and `pkgver`/`pkgrel` in
   `packaging/PKGBUILD`.
2. Refresh `docs/screenshots/` (`tools/screenshots.sh build` with a clean config) if the UI changed.
3. Commit, push and wait for CI to pass.
4. Tag and publish:
   ```sh
   git tag -a vX.Y.Z -m "qmodem X.Y.Z" && git push origin vX.Y.Z
   (cd packaging && makepkg -fC)
   gh release create vX.Y.Z packaging/qmodem-X.Y.Z-1-x86_64.pkg.tar.zst --notes-file <notes>
   ```

## Privacy rule for fixtures

Responses captured from real hardware are welcome as test fixtures. Replace the IMEI, IMSI,
ICCID, EID, MSISDN and coordinates with test values first. Check before committing:

```sh
git grep -n -E '<your IMEI>|<your ICCID>|<your EID>'
```
