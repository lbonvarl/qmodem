# qmodem developer guide

How the code is organised, how to extend it, and how to test and release it.
The original design and its decisions are in [DESIGN.md](DESIGN.md).

## Source tree

```
qmodem/
├── CMakeLists.txt            top level: Qt 6.5+, C++20, subdirectories, install rules
├── data/
│   ├── commands.json         command library, embedded as :/qmodem/commands.json
│   ├── modems/*.json         modem profiles (EC25, WP76xx, nRF9151, Cinterion, generic), embedded as :/qmodem/modems
│   ├── icons/                app icon: SVG sources (freedesktop, 16–32 px, macOS grid) and the rendered hicolor PNGs
│   └── themes/*.toml         fallback palettes when no Omarchy theme is found
├── src/core/                 libqmodem: QtCore/Network/DBus only, no GUI
│   ├── at/                   AtEngine, AtParse (field tokenizer), ErrorCodes (CME/CMS/SW)
│   ├── controller/           ModemController (session, polling, actions), GnssController
│   ├── device/               Discovery (sysfs → profile → port roles), SerialPorts (port picker list)
│   ├── modems/               ModemProfile (registry), ModemDriver (+ ModemState, Common3gpp),
│   │                         QuectelEc25Driver, SierraWp76Driver, NordicNrf91Driver, GenericDriver
│   ├── ec25/                 Ec25Parsers (3GPP + Quectel, pure functions), Ec25Tables (EARFCN, bands, codes)
│   ├── sierra/               SierraParsers (!GSTATUS, !LTEINFO, !BAND, !SELRAT, !GPS*, …)
│   ├── nordic/               NordicParsers (%XMONITOR, %NCELLMEAS, bands, power, SLM/SM GNSS)
│   ├── cinterion/            ELS61-E R2 band, RAT, serving/neighbor cell, IP and health parsers
│   ├── gnss/                 NmeaDecoder
│   ├── library/              CommandLibrary (JSON, risk classification, build, completion)
│   ├── serial/               SerialPort (raw termios + QSocketNotifier; Win32 overlapped I/O on Windows), Cmux,
│   │                         Pty (PTY pairs), PipePort (Windows: named pipe server in place of a PTY master)
│   ├── system/               ModemManagerClient (mmcli -J), NetworkManagerClient (nmcli),
│   │                         SystemStatus (+ pkexec helper), NetStats, Notifier, Process
│   ├── terminal/             TerminalModel (AT console model)
│   ├── uicc/                 BER-TLV, ES10 APDUs and decoders, APDU/class-byte helpers, EuiccLink
│   ├── esim/                 ApduBridge (Kigen SDK TCP transport), Ndxml + LpaRunner (lpa/ipa), EsimService
│   └── util/                 Settings, Series (time series), TomlLite
├── src/app/                  the GUI
│   ├── main.cpp              options, QML engine
│   ├── QmlTypes.h            the Qmodem.Core QML module: App, Theme, charts and the core types
│   ├── AppContext            builds and wires the backend; QML singleton "App"
│   ├── Theme                 Omarchy colors.toml/shell.toml → tokens; QML singleton "Theme"
│   ├── LineChart, SkyPlot    QQuickPaintedItem charts
│   ├── TileNetwork           NAM factory: User-Agent + disk cache for map tiles
│   ├── shaders/maptint.frag  map tile recolouring (compiled with qt_add_shaders)
│   └── qml/                  Main, Fmt/Icons/Ui singletons, components/, pages/
├── src/cli/                  qmodemctl
├── tools/sim/                qmodem-sim (PTY simulator, named pipes on Windows, --model ec25|eg91|wp76|nrf9151*|els61, --euicc sgp22|sgp32), wp76.at, els61.at and eg91.at (recorded answers)
├── tools/screenshots.sh      renders pages offscreen against the simulator
├── tools/icons/render.sh     renders the app icon's PNGs and packaging/macos/qmodem.icns from data/icons/*.svg
├── tests/                    QtTest suites
├── packaging/                PKGBUILD, desktop file, udev rule, qmodem-setup, Hyprland example, macos/ (bundle, icon), windows/ (zip, icon)
└── docs/                     user guide, developer guide, design, AT command catalogue, man pages
```

## Architecture

```
QML pages ──► App (AppContext) ──┬─► ModemController ──► AtEngine ──► SerialPort ──► /dev/ttyUSB2
                                 │        │ poll groups, actions, eUICC, events, Series
                                 │        └─► ModemDriver (from the ModemProfile) ──► ModemState
                                 ├─► GnssController ──► NmeaDecoder ◄── SerialPort /dev/ttyUSB1 | gpsd :2947
                                 ├─► TerminalModel ──► ModemController::sendRaw (same queue)
                                 ├─► EsimService ──► lpa --tcp ──► ApduBridge ──► ModemController (EuiccLink, same queue)
                                 ├─► NetworkManagerClient ──► nmcli ──► NetworkManager ──► ModemManager (cdc-wdm0)
                                 ├─► ModemManagerClient ──► mmcli -J (state, ports, conflicts)
                                 ├─► SystemStatus ──► pkexec qmodem-setup
                                 └─► CommandLibrary, Settings, NetStats, Notifier
```

### AtEngine (`src/core/at`)

The [TLA+ model](../formal/README.md) checks queue ordering, completion and recovery with TLC.

- **One command at a time.** A priority queue (Interactive > Action > Poll) with stable
  ordering. A 15 ms gap separates commands.
- **Completion:** final result codes (`OK`, `ERROR`, `+CME/+CMS ERROR`, `NO CARRIER`, `CONNECT`).
  A request can also set `urcPrefix` + `urcDone`: it then completes when the predicate accepts
  the URC lines collected before/after `OK` (completion waits for `OK`) (`+QPING`, `+QIURC "dnsgip"`, `+QNTP`).
- **URC routing:** a line is a URC when its prefix is a known URC prefix *and* differs from the
  prefix of the command in flight (`AT+CEREG?` owns `+CEREG`). Echo of the command is ignored.
- **Timeouts:** per request. After a timeout the next command is preceded by a bare `AT` to
  resync the line.
- **Input validation** rejects embedded CR, LF and NUL before queueing. The classifier
  and the CMUX guard share the same quote-aware command splitter.
- **Sensitive requests** (`AtRequest::sensitive`) mask the command in `lineSent` and
  the result. Matching echoes stay out of `lineReceived` and URCs. Use the classifier's
  `sensitiveInput` for terminal history and display. A sensitive response alone, such as
  the IMSI returned by `AT+CIMI`, does not make the command text secret.
- **Activity** (`Idle`/`Sending`/`Receiving`) drives the status-strip dot. Receiving is held
  150 ms after the last byte.

### Modem profiles and drivers (`src/core/modems`)

Supporting several modems rests on two pieces (user side: [MODEMS.md](MODEMS.md)):

- **`ModemProfile`** is data: USB ids, an ATI `modelPattern`, interface number per port role,
  the command sets for the library, default quick commands and driver `settings`.
  `ModemProfiles::all()` merges `:/qmodem/modems/*.json` with `~/.config/qmodem/modems/*.json`
  by id (`settings` key by key). `ModemProfiles::resolve(vid, pid, atiText, forcedId)` picks
  the profile: forced, USB id (ATI breaks ties), ATI model, then the generic fallback.
- **`ModemDriver`** is code: one subclass per command set, created by
  `createModemDriver(profile)` from the profile's `driver` key.
  - `initCommands()`: sent after `ATE0`/`AT+CMEE=2` (Sierra: `AT!ENTERCND`).
  - `steps(group)`: the `DriverStep`s (`command`, `apply(result, state)`, `timeoutMs`, optional `urcPrefix`/`urcDone`) of each
    poll group: `identity`, `sim`, `config`, `fast`, `medium`, `packet`, `slow`, `gnss`.
  - `capabilities(state)`: what the UI may offer (`bandEditor: "mask" | "binary" | "presets"`,
    `ratModes`, `cellLock`, `modulePing`, `gnss: "quectel" | "sierra"`, `rebootCommand`, …).
    It may depend on the state: the WP76 lists its own RAT modes.
  - `actionCommands(action, args, state)`: the commands for a named action, or none when
    unsupported. A leading `?` tolerates an `ERROR`/`+CME ERROR` answer (for example "GNSS
    already running").
  - `euiccMethod()`: `ccho` (`AT+CCHO`/`AT+CGLA`) or `csim` (`AT+CSIM` + MANAGE CHANNEL).
- **`Common3gpp`** holds the steps every modem shares (ATI, CPIN, CIMI, CLCK, CREG/CGREG/CEREG,
  COPS, CSQ, CCLK, PDP contexts) for drivers to compose with their own.

#### State model

Drivers write into **`ModemState`**, plain maps with modem-independent keys. QML only reads
these keys, so a page works with every driver that fills them.

| Map | Main keys |
|---|---|
| `identity` | `manufacturer`, `model`, `revision`, `firmware`, `imei`, `atiText`; EC25 `subEdition`; WP76 `fsn`, `sku`, `hwRevision`, `carrierPri`, `carrierConfig` |
| `sim` | `state`, `ready`, `iccid`, `imsi`, `eid`, `pin1`/`puk1`/`pin2`/`puk2`, `pinLocked`, `msisdn`, `smsc`, `spn` |
| `network` | `eps`/`ps`/`cs` (`stat`, `lac`, `ci`, `act`…), `registered`, `roaming`, `cops`, `operator`, `cfun`; EC25 `nwinfo`, `spn` |
| `serving` | `rat`, `earfcn`, `band`, `pci`, `ci`/`ciHex`, `enbId`, `tac`, `dlMHz`, `dlBwMHz`, `rsrp`, `rsrq`, `sinr`, `rssi`, `srxlev`; WP76 `emmState`, `rrcState`, `psState`, `txPower` |
| `signal` | `sysmode`, `rsrp`, `rsrq`, `sinr`, `rssi`; WP76 `rsrpRxD`, `rssiRxD`. The controller adds the qualities and `percent`. |
| `neighbours` | `[{rat, kind: intra/inter/wcdma, earfcn/uarfcn, band, pci/psc, rsrp/rscp, rsrq/ecno, srxlev}]` |
| `radioConfig` | `ratMode`, `ratModeText`, `band` (`lteMask`, `gwMask`, `lteBands`, `gwBands`, WP76 `presetIndex`, `presetName`, Cinterion 2G/3G/4G masks); WP76 `ratModes`, `bandPresets`, `supportedLteBands`; EC25 `nwscanseq`, `roamservice`, `servicedomain`, `lock`, `urcport`, `usbnet` |
| `packet` | `_cgdcont`/`_cgact`/`_cgpaddr`/`_cgcontrdp` (raw), merged by the controller into `contexts`; EC25 `counters`, `qicsgp`, `rmnet` |
| `health` | `temps` (`[{name, celsius}]`), `millivolts`, `clock`; EC25 `networkTime`; WP76 `tempState`, `voltState`; Cinterion `tempState` and `temps` (after the `AT^SCTM=0,1` init command). The controller adds `maxTemp`. |
| `gnssEngine` | `on`, `known`; EC25 `outport`, `nmeasrc`, `gnssconfig`, `autogps`; WP76 `sessionStatus`, `lastFix`, `autostart`, `nmeaEnabled`, `xtraEnabled` |
| `uicc` | `euicc`, `eid`, `profiles`, `info1`, `info2`, `addresses`, `notifications`, `channel`, `error` |

`signalSampled` and `tempSampled` mark a fresh measurement so charts get a point even when the
value didn't change.

### ModemController (`src/core/controller`)

- **Session:**
  - discovery (USB id → profile → ports), or `--at`/`--nmea` overrides
  - opening the port (exclusive by default), then `ATE0`, `AT+CMEE=2` and `ATI`
  - resolving the profile, creating the driver, sending its init commands
  - `ready`, or `hold` while ModemManager still owns the port
  - reconnection after a port is lost
- **Poll groups:** the driver's `fast`, `medium` and `slow` groups on timers; the one-shot
  `identity`, `sim`, `config`, `packet` and `gnss` groups at start and on `refresh(area)`.
  A group isn't queued twice. An explicit refresh of a group in flight runs it once more when
  it completes, so a value written by an action is read back.
- **Commit:** every step applies to `m_s` (a `ModemState`). `commit(before)` compares it with the
  copy taken before the step: it emits only the change signals that apply, logs events (SIM
  state, registration, technology, CFUN, cell change, GNSS on/off, PDP contexts) and derives the
  computed keys.
- **State** is exposed as properties (`identity`, `sim`, `network`, `serving`, `neighbours`,
  `signal`, `radioConfig`, `packet`, `health`, `gnssEngine`, `uicc`, `diagnostics`, `events`),
  plus `profile` (the profile, `resolvedBy`, `driverName`, `euiccMethod`) and `capabilities`,
  and `Series` objects for charts.
- **Actions** go through `driverAction()` (driver commands) or `runAction()` (3GPP commands).
  Both check read-only mode and readiness, run the commands in sequence, emit
  `actionFinished(name, ok, message)` and refresh the affected areas. An action the driver
  doesn't support fails with "Not supported by the <modem>".
- **eUICC:**
  - opens a logical channel on the ISD-R: `AT+CCHO`, or MANAGE CHANNEL + SELECT through
    `AT+CSIM` with the channel number in the class byte
  - STORE DATA APDUs (`AT+CGLA` or `AT+CSIM`); `61xx`/`6Cxx` answers followed with GET RESPONSE
  - only the channel the card returned is used and closed; every channel is tracked,
    persisted with its profile id in `open-channels`, and closed on exit or the next start on the
    same modem

### Hybrid data path

- **NetworkManager** owns the connection. `NetworkManagerClient` shells out to `nmcli` (terse
  output, escaped `:`) and refreshes in a chain: general → devices → device details → gsm
  profiles → per-profile details. It emits `refreshed()` at the end of a cycle.
- **ModemManager** owns the QMI port (and on the EC25 `ttyUSB3`). `78-qmodem.rules` sets
  `ID_MM_PORT_IGNORE` on the AT and NMEA interfaces of EC25 01/02, WP76 02/03, Nordic 01/04,
  and Cinterion 02. For Cinterion, ModemManager keeps the primary AT interface and both ECM
  interfaces; qmodem opens only the secondary AT channel. `tst_system` checks the rule against
  the profiles' ports and confirms that `qmodem-setup` embeds the same text.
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
  - `App` (backend) and `Theme` are the `Qmodem.Core` module's singletons. `main()` creates
    them and `QmlTypes::setInstances` hands them to QML.
  - `Fmt` (formatting), `Icons` (Nerd Font glyphs) and `Ui` (confirm, toast and navigation bus)
    are QML singletons of the `Qmodem` module
- **Qmodem.Core is declared at build time** (`src/app/QmlTypes.h`, built as the `qmodemui`
  library), so qmllint and qmlcachegen know every C++ type QML reaches. The classes carry no QML
  macros: `QML_FOREIGN` declarations register them. A new backend object exposed as a property
  of `App` (or of anything below it) needs a `QML_ANONYMOUS` declaration there, or QML using it
  is no longer checked.
- **Lint:** `cmake --build build --target qmodem_qmllint` must print no warnings; CI fails on
  any. Delegates use `pragma ComponentBehavior: Bound` and `required property` for `index` and
  `modelData`; nested items reach them through the delegate's id.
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
- **`vendor`:** the command set (`3gpp`, `quectel`, `sierra`, `qualcomm`, `nordic`, `nordic-slm`). Derived from the
  prefix when absent (`AT!` Sierra, `AT$QC` Qualcomm, `AT+Q` Quectel, `AT%` Nordic, `AT#` Nordic serial firmware, otherwise 3GPP). The
  Commands page shows the sets in the modem's profile `library`.
- **`support`:** per modem profile id, `verified`, `documented` (hardware validation pending), or `unsupported`
  (`{ "quectel-ec25": "verified", "sierra-wp76": "verified" }`). The v1.0 field `ec25` still loads.
- **Other fields:** `timeoutMs`, `sensitive`, `notes`, `firmware` (`slm`, `sm`, `serial` for Nordic dialect filtering).

Macros take an optional `"modems": [ "<profile id>" ]`; the Terminal page shows the macros
of the connected modem.

`tst_library` checks that the file loads and classifies a set of commands.

### Add a value to a page

1. Write a pure parser (`QStringList lines → QVariantMap`) in the vendor's parsers
   (`Ec25Parsers` for 3GPP and Quectel, `SierraParsers`), with a test using a captured response
   with identifiers replaced.
2. Add a `DriverStep` to the right group in the driver's `steps()` that writes the result
   under a state-model key. Reuse an existing key when the meaning is the same, so other
   modems' pages show it too.
3. Bind it in QML: `Field { label: qsTr("…"); value: App.modem.<map>.<key> }`. Add
   `visible: App.modem.<map>.<key> !== undefined` when only some modems provide it.
4. Teach `qmodem-sim` the command (or record it in `tools/sim/wp76.at`) so the UI and the
   session tests exercise it.

### Add a modem action

1. Name the action and its arguments, and return its commands from each driver's
   `actionCommands()` that supports it (validate the arguments there too).
2. Add a `Q_INVOKABLE` to `ModemController` that validates the arguments and calls
   `driverAction(name, action, args, refreshAreas, timeoutMs)`.
3. When only some modems support it, add a capability and gate the control in QML on
   `App.modem.capabilities.<key>`. Wrap the call in
   `Ui.guarded(title, message, risk, () => App.modem.yourAction(...))`.

### Add a modem

A modem that reuses an existing command set only needs a profile (see
[MODEMS.md](MODEMS.md#add-a-modem-that-reuses-a-driver)). A new command set needs a driver:

1. **Capture** its answers. Recording each command's verbatim response (tabs and trailing
   spaces included) in a transcript like `tools/sim/wp76.at` gives fixtures for the parser and
   driver tests and the simulator at once.
2. **Profile:** `data/modems/<id>.json` with USB ids, `modelPattern`, `ports`, `library`
   and `quickCommands`.
3. **Parsers:** `src/core/<vendor>/<Vendor>Parsers` for the proprietary answers. Reuse
   `Ec25Parsers` for 3GPP ones (`creg`, `cops`, `cgdcont`, `cgpaddr`, …).
4. **Driver:** subclass `ModemDriver`, compose `Common3gpp` steps with your own, fill the state
   model keys, declare `capabilities()` and `actionCommands()`. Register it in
   `createModemDriver()`.
5. **Library:** add the vendor's commands to `data/commands.json` with `support` marks, and
   macros with `"modems"`.
6. **udev rule:** add the AT and NMEA interfaces to `packaging/78-qmodem.rules` *and* the copy
   in `packaging/qmodem-setup` (`tst_system` checks both).
7. **Tests:** parser and driver-state tests against the transcript (see `tst_sierra`), a
   simulator model and a session test (see `TstSession::wp76Session`), a discovery test on a
   fake sysfs tree.

## Testing

```sh
cmake -S . -B build -G Ninja && cmake --build build
ctest --test-dir build --output-on-failure
```

| Suite | Covers |
|---|---|
| `tst_parsers` | Every EC25 parser against real captures, plus radio tables and error codes |
| `tst_nmea` | Checksums, coordinates, GGA/RMC/GSA/GSV (NMEA 4.10 signal ids), GnssController track, TTFF, GPX |
| `tst_euicc` | BER-TLV, APDU builders, EID, ICCID BCD, profile list, EuiccInfo2; SGP.32: eIM configuration, connectivity parameters, eUICC package results, IoT fields, the profile download trigger and its result |
| `tst_toml` | Theme file parsing |
| `tst_paths` | State directory: `XDG_STATE_HOME` on every platform, relative paths, Qt test mode, Qt < 6.7 |
| `tst_library` | Library loading, risk classification (chained commands, typed placeholders, unknown actions, raw APDUs by content), build, completion, user overrides |
| `tst_redact` | Redaction of identifiers, cells, TACs and IPs in terminal lines and events |
| `tst_theme` | Theme loading; settings changes do not reload the theme |
| `tst_pty` | Portable PTY allocation, raw binary round trips, descriptor flags and slave reconnects |
| `tst_cmux` | CMUX framing, channel negotiation, AT/GNSS/PPP, flow control and recovery on PTYs |
| `tst_atengine` | The engine on a PTY: echo, CME errors, URC routing, URC completion, timeout and resync, priorities, activity states, PIN masking |
| `tst_system` | nmcli terse parsing, profile arguments, mmcli JSON, sysfs discovery (EC25, WP76, Cinterion, unknown device) on fake trees, udev rule vs profiles and helper |
| `tst_sierra` | Sierra parsers and the WP76 driver's normalized state against `tools/sim/wp76.at`, action commands, profile resolution, user overrides, AT+CSIM APDU helpers |
| `tst_session` | End to end against `qmodem-sim` (EC25 and WP76): session, recognition, state, read-only guard, eUICC (CCHO and CSIM), ping, writes, unsupported actions, terminal, per-modem quick commands and v1.0 migration, GNSS |
| `tst_nordic` | Nordic parsers, high bands, AT Client / legacy SLM / Serial Modem sessions, radio failure recovery, GNSS PVT, connectivity statistics, eUICC and CLI status; the fast poll in RRC idle (%CONEVAL), +CEREG with PSM fields, quitting during a band change, `qmodemctl` CMUX recovery, `--write` and fail-fast |
| `tst_eg91` | EG91 profile selection, GNSS-by-variant rule, and the EC25 driver replayed against answers recorded on an EG91-E (WCDMA readings) |
| `tst_esim` | APDU/class-byte/ES10 helpers, the bridge against a fake link (channels, read-only filter for SGP.22 and SGP.32, peer check, package progress, recovery after a card reset, link answers after the bridge is gone), the NDXML reader and decoders (`lpa` and `ipa` outputs), LpaRunner with stand-in tools, EsimService (`lpa` and `ipa` jobs), end to end on qmodem-sim (CCHO, CSIM, ELS61, SGP.32 read-out), and the real `lpa` and `ipa` when installed (cases that connect to the bridge run on Linux and Windows only, except those that stand in for its peer check) |
| `tst_cinterion` | ELS61-E profile, serving/neighbor-cell formats, band masks, RAT actions, IP diagnostics and health parsers |
| `tst_screenshots` | Screenshot driver success and failure handling with stand-in simulator/app processes, including stale and missing images |
| `tst_winmbn` | Windows only: the mobile broadband service as ModemManager and NetworkManager (profile XML both ways, states, signal scale, a live query) |
| `tst_windiscovery` | Windows only: COM ports, USB ids, interfaces and roles from hand-built device-tree node chains (Thingy:91 X, EC25, FTDI, a motherboard port), and this machine's tree |
| `tst_serialport` | Windows only: the Win32 SerialPort backend against a named pipe server (exchange, binary and 1 MiB transfers, peer gone, busy port, stalled reader, close inside `dataReceived`), and PipePort (clients coming and going, busy, output dropped while nobody is connected, the 64 KiB queue) |

Tests don't touch your settings: session suites use isolated temporary XDG and QSettings paths.

**macOS:** Linux remains the platform for system integration; macOS runs qmodem on CDC-ACM
modems ([macOS guide](MACOS.md)). The platform differences are few:
- `device/Discovery` reads the I/O Registry on macOS (`/dev/cu.*`, USB ids, interface numbers,
  mapping a CDC data interface back to its communication interface); an explicit sysfs root,
  as in `tst_system`, still reads sysfs.
- `main.cpp` turns system integration off outside Linux, as `--no-system` does, and Setup hides
  the Linux checks (`Qt.platform.os`).
- `Theme` picks Menlo when there is no fontconfig, and registers the bundled Font Awesome 4.7
  (`data/fonts/`) as a fallback for the Nerd Font icon code points (Qt 6.8+).
- `serial/Pty`: `posix_openpt` with atomic close-on-exec on Linux, `openpty` and `fcntl` on macOS
  (libSystem); both raw and non-blocking.
- `util/Paths` honours `XDG_STATE_HOME` on every platform, so the session suites stay isolated.
- The APDU bridge authenticates TCP peers through Linux `/proc` (Windows: its TCP table) and
  fails closed on macOS: `tst_esim` skips its 12 cases that connect a client through it there
  (the others stand in for the check).

```sh
brew install qt ninja
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build
ctest --test-dir build --output-on-failure
QT_QUICK_BACKEND=software PAGES="overview esim" tools/screenshots.sh build
packaging/macos/make-app.sh build dist   # qmodem.app (with qmodemctl, qmodem-sim) and its zip
```

**Windows** (MSVC and Qt 6.8, see [WINDOWS-PORT.md](WINDOWS-PORT.md)): in the MSVC environment
(`vcvars64.bat`) with Qt's `bin` on `PATH`,
`python packaging/windows/make-zip.py build dist` writes `dist/qmodem` and
`dist/qmodem-X.Y.Z-windows-x64.zip`, with the Qt DLLs, the QML modules the pages use and the
MSVC runtime next to the executables. `python packaging/windows/smoke-test.py <zip> dist/smoke`
then runs the unpacked zip with Qt off `PATH`: the CLI, the bundled simulator and eight pages.

Generated QML lives in `build/qml/Qmodem` (`QT_QML_OUTPUT_DIRECTORY`), the import root for
qmllint and qmlls: a `Qmodem/` directory next to the `qmodem` executable collides on
case-insensitive macOS disks. A build directory from before this layout may keep a stale
`build/src/app/Qmodem/`; delete it or use a fresh build directory.

**Sanitizers (GCC or Clang):**

```sh
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_COMPILER=clang++ -DQMODEM_ENABLE_SANITIZERS=ON
cmake --build build-asan --parallel 2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
  ctest --test-dir build-asan --output-on-failure
```

**Without hardware:** `qmodem-sim [--model wp76] [--euicc sgp32]` prints its PTYs (on Windows,
its named pipes: `AT=\\.\pipe\qmodem-<pid>-1`). Run
`qmodem --no-system --at … --nmea …`, or `tools/screenshots.sh build` to render every page into
`screenshots/`. Use `MODEL=wp76`, `MODEL=nrf9151`, `MODEL=nrf9151-sm`, `MODEL=nrf9151-at`,
`MODEL=els61` or `MODEL=eg91`, `EUICC=sgp32`, `PAGES="radio gnss"`, `SIZE=1440x2400`,
`DELAY=ms` and `OUT=dir` to narrow it down, and
`XDG_CONFIG_HOME=/tmp/x tools/screenshots.sh` for a clean settings file. Screenshots use GPU
rendering when available (the map tint needs it). CI forces the software renderer. Offscreen GPU
rendering does not start on every machine (it aborts on a MacBook Pro A1708 with Intel graphics,
1.5.2 included): use `QT_QUICK_BACKEND=software` there, and take the map pages (`gnss`,
`MODEL=nrf9151 PAGES=gnss`) on screen instead (`QT_QPA_PLATFORM=wayland` and the same
`--screenshot` options, with the window floated at 1440x940; scale the capture down by the
display's scale factor), or on a machine where offscreen GPU rendering works.
The script fails if the simulator does not start, the GUI exits unsuccessfully, or a capture
is missing/empty. It removes stale images before capturing and keeps per-page and simulator
logs alongside the images for CI diagnostics.

**On hardware:** `qmodemctl status`, `eid`, `gnss` and `data` are quick read-only smoke tests.
Run them with the GUI closed.

## Native Windows builds

Build with MSVC, Qt, CMake and Ninja. The [Windows guide](WINDOWS.md#building-from-source)
lists the commands. Windows uses overlapped Win32 I/O for AT and NMEA, SetupAPI and device
notifications for discovery, named pipes for the simulator, and the Mobile Broadband service
for host data. CMUX carries AT and GNSS on Windows. The PPP pseudo-terminal needs Unix.

## CI

`.github/workflows/ci.yml` runs on manual dispatch. The Windows and Release workflows are also manual. The Linux and macOS matrix includes:
- **Rolling Linux/Qt (Arch):** a GCC release build and a Clang debug build with ASan/UBSan;
  both run all tests, with leak detection enabled on the sanitizer job. The release build also
  runs qmllint on every QML file and fails on any warning.
- **Minimum Qt:** a Linux build, all tests and UI screenshot smoke tests against Qt 6.5.3.
- **macOS:** Qt 6.8.3 for `arm64;x86_64`, macOS 12 target, on a case-insensitive filesystem:
  all tests, installed-app and simulator screenshot smoke tests. `packaging/macos/make-app.sh`
  then builds `qmodem.app`; with the Qt installation hidden, the bundle's own simulator and GUI
  render the nRF9151 pages, and a missing QML module in their logs fails the job. The zip is
  uploaded as the `qmodem-macos` artifact.
  - `packaging/macos/prune-bundle.py` (run by `make-app.sh`) keeps the QML modules the pages
    import, their plugins, and the frameworks those link against; macdeployqt alone ships every
    Qt Quick Controls style. A page that imports a new Qt module gets it without a change here.
    A module Qt imports by itself goes in the script's `IMPLIED_MODULES`: `QtQuick.Controls`
    is there because the attached `ToolTip` imports it. Without it the app runs, logs
    "QQmlComponent: Component is not ready" and draws no tooltip.
- **Release screenshots:** EC25 including eSIM, WP76, all three Nordic firmware modes,
  Cinterion ELS61, EG91 and the SGP.32 eSIM page. Both Linux and macOS run the installed
  executable from outside the build tree, catching embedded-QML packaging regressions.

CTest JUnit results, failure logs and screenshot diagnostics are uploaded even on failure.
Jobs have time limits; newer commits cancel obsolete runs on the same ref.

**Pinned and rolling jobs.** The Qt 6.5 and macOS jobs pin their Qt version: they fail only when
qmodem changes (or the runner image does). The two Arch jobs take whatever Arch ships that day
(`archlinux:latest`, `pacman -Syu`), on purpose: they warn early when a new Qt or compiler, the
one Arch users get next, breaks qmodem. A red Arch job with no relevant change in the commit
points at an Arch update; compare the Qt version in its log with the last green run.

**Actions** are pinned to commit SHAs with the version in a comment. Dependabot
(`.github/dependabot.yml`) proposes updates once a month in a single pull request.

## Releasing

1. Update `CHANGELOG.md` (a `## [X.Y.Z] — date` section; a paragraph under the heading
   becomes the release's first line), the `project(VERSION …)` in
   `CMakeLists.txt`, `pkgver`/`pkgrel` in `packaging/PKGBUILD`, the version in the man pages
   (`docs/man/*.1`) and the download names in `README.md`, `docs/MACOS.md` and `docs/WINDOWS.md`.
2. Refresh `docs/screenshots/` (`tools/screenshots.sh build` with a clean config) if the UI
   changed. The map's theme tint needs GPU rendering: render on a machine with a GPU.
3. Run the build, QML lint and CTest locally. On Windows, run the portable ZIP smoke test,
   test the connected modem and run [TLC](../formal/README.md).
4. Merge the validated commit into `main`, then create and push the annotated tag.
5. For a local Windows release, upload the tested `qmodem-X.Y.Z-windows-x64.zip` to the
   GitHub release. To build assets through GitHub Actions, dispatch the Release workflow
   on the tag. It builds the Arch and macOS assets and drafts a release for review.

## Privacy rule for fixtures

Responses captured from real hardware are welcome as test fixtures. Replace the IMEI, IMSI,
ICCID, EID, MSISDN, serial numbers (FSN), coordinates and the cell identity (cell id, TAC, and
the PLMN if you like) with test values first: a cell id with its TAC and PLMN locates the cell
site. Check before committing:

```sh
git grep -n -E '<your IMEI>|<your ICCID>|<your EID>'
```
