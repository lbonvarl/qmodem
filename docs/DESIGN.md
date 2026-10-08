# qmodem: design and plan

A standalone graphical modem workbench for Quectel (and later other Qualcomm-based)
cellular modules on Linux. It takes its ideas from Quectel QNavigator and is built to
look and feel like part of Omarchy.

> Reference hardware: Quectel **EC25-E**, firmware `EC25EFAR08A07M4G`, USB `2c7c:0125`,
> on Omarchy (Hyprland plus the Quickshell-based `omarchy-shell`).

## Decisions (2026-10-02)

| Question | Decision |
|---|---|
| Engine and language | **C++20 with Qt 6 Quick/QML** (Controls Basic, restyled with Omarchy tokens). The M0 egui spike was skipped |
| Scope | **Standalone app** managing every area. **EC25 only** for now |
| Data connection | **Hybrid.** ModemManager + NetworkManager run the data call. qmodem manages gsm profiles and connect/disconnect through `nmcli`, and owns the AT (if02) and NMEA (if01) ports via `78-qmodem.rules` (`ID_MM_PORT_IGNORE`). It doesn't use the direct `AT$QCRMCALL` path, which would need a root helper |
| Map tiles | Public OSM tiles with a disk cache, attribution and a proper User-Agent. The tile URL is configurable |
| SMS / USSD | Deferred (commands stay in the library) |
| Command library | **JSON** (`data/commands.json`) instead of TOML: Qt parses it natively and users can extend it with `~/.config/qmodem/commands.json` |
| Tests | QtTest suites plus a PTY simulator (`qmodem-sim`), with an end-to-end session test that runs against it |

Implementation status: released as **v1.0.0** (2026-10-03, EC25 only). **v1.1.0** (2026-10-03)
replaced "EC25 only" with modem profiles and drivers and added the Sierra Wireless WP76xx (see
[MODEMS.md](MODEMS.md)). The user guide and developer guide describe the shipped behaviour. The sections below are the original design and still hold except where
this table says otherwise.

---

## 0. Goals and non-goals

### Goals
1. **One window for the whole modem**, grouped by area: Overview, Radio, SIM/eSIM, Data,
   GNSS, Messages, AT Terminal, Command Library, Device. Each area shows
   everything the module can report about it, live.
2. **QNavigator parity for the useful parts.** That means a categorised AT command list with
   parameter forms, a raw terminal, cell and network info, SIM tools, a GNSS map with
   satellites, and ping/DNS/NTP tests.
3. **A full GNSS view.** A slippy map with the live fix, an accuracy circle and a track, a
   polar sky plot, per-satellite signal bars, DOP, TTFF, an NMEA console and GPX export.
4. **Omarchy-native look.** It reads the active Omarchy theme (`colors.toml` and
   `shell.toml`) and updates live when `omarchy theme set` runs. It uses the same fonts,
   flat surfaces, 1 px alpha borders and keyboard-first navigation as the shell. It
   still works on non-Omarchy systems, using bundled themes.
5. **Light and reliable.** Zero or near-zero *new* runtime dependencies on a stock
   Omarchy install, low idle CPU, and it never leaves the modem in a dirty state (for
   example, leaked logical channels).
6. **Safe by default.** It starts read-only, and anything that writes NV, changes radio
   config or touches PINs or eSIM profiles needs an explicit confirmation.

### Non-goals (v1)
- **Replacing NetworkManager or ModemManager as the connection manager.**
  `relctx.cellular` and `jon.modem` already cover tray-style connect and disconnect on this
  machine. qmodem is the *engineering and diagnostics* tool. It interoperates with them and
  doesn't compete.
- **Firmware flashing.** That's QFlash/QFirehose territory. qmodem only shows the firmware
  version and links to the procedure.
- **DM/QXDM log capture and decoding.** It may come later as an optional QLog/SCAT bridge.
- **Voice call UI.** The EC25 supports voice, but it's out of scope. ATD, ATA and ATH remain
  available in the terminal.

---

## 1. Facts gathered on this machine

These come from live queries during the design session.

| Item | Finding | Design consequence |
|---|---|---|
| USB interfaces | `ttyUSB0` if00 = DM, `ttyUSB1` if01 = NMEA, `ttyUSB2` if02 = AT, `ttyUSB3` if03 = AT/PPP, `cdc-wdm0` if04 = QMI, netdev `wwp0s29u1u5i4` | Find ports through **sysfs `bInterfaceNumber`** plus a per-PID table, not hard-coded `ttyUSBn` names. |
| Permissions | ttyUSB* is `root:uucp 0660`. `cdc-wdm0` is `root:root 0600` | Check for `uucp` group membership on first run. Offer a udev rule (via pkexec) for QMI access. Never run the GUI as root. |
| ModemManager | Installed but inactive | Support both "MM running" and "MM stopped" modes (§3.3). |
| AT behaviour | `+QPING` returns `OK` first and then sends results as URCs. `AT+COPS=?` can block for minutes. `AT+QNWPREFCFG` gives `ERROR` on EC25 | The AT engine needs per-command timeouts, "OK then wait for URCs" completion, and a capability table per model. |
| Logical channels | `AT+CCHO` returned **2** because channel 1 had leaked from an earlier manual session | Track every channel the app opens, close them on exit or crash, and sweep stale channels on startup. |
| QMI | Several `qmicli` commands in a row hit `CID allocation failed … endpoint hangup` | Use `--device-open-proxy` (qmi-proxy), one command at a time, and release CIDs. Never spawn qmicli in parallel. |
| eUICC | ISD-R `A0000005591010FFFFFFFF8900000100` answers. GET EID over `AT+CGLA` plus GET RESPONSE (`61xx`) works | eSIM read-out is possible over plain AT. Profile management goes to `lpac` (optional). |
| Units | `CCLK` time zone is in quarter hours. `QCSQ` LTE SINR is raw (`108` ≈ 1.6 dB = v/5-20). `QENG` SINR uses a different scale from QMI's | Unit and scale conversion lives in **model-specific parsers**, each checked against QMI values. |
| Installed Qt | qt6-base, qt6-declarative, qt6-serialport, qt6-svg, qt6-positioning, qt6-shadertools, qt6-wayland and pyside6 are already present (Quickshell pulls most of them in). **Not** present: qt6-location, qt6-charts, qt6-graphs | A Qt Quick app adds **no new packages**. Avoid QtLocation and QtCharts and draw the map and charts ourselves. |
| Also installed | gtk4, libadwaita, gtk4-layer-shell, webkit2gtk-4.1, sdl3, glfw, gpsd, libqmi, libmbim, modemmanager, Rust 1.99, GCC 16, Python 3.14 | All engine candidates in §4 can be built here. |
| Omarchy theme | Active theme files live in `~/.local/state/omarchy/current/theme/` (`colors.toml`, `shell.toml`, …). `theme.name` sits next to it. Hooks run from `~/.config/omarchy/hooks/theme-set.d/` | §5 theming design. |
| Omarchy shell | Quickshell (QML). `Commons/Color.qml` and `Style.qml` parse `colors.toml` and `shell.toml` into tokens | We can mirror the *same token model* in QML for exact visual parity. |
| Prior art | Installed plugins: `jon.modem` (MM-based panel), `relctx.cellular` (NM/MM plus lpac eSIM plus qmicli diagnostics), `ldng.satellite-radar` (QML slippy-map `TileLayer.qml` and `TileMath.js`) | Reuse the ideas: tile maths, lpac for eSIM. Position qmodem as the deep tool. |

---

## 2. Functional scope by area

Every area has a **live view**, a **history** (ring buffer plus optional log to disk),
**actions** (gated by risk level) and a **"show AT"** toggle that reveals the exact
commands behind each value. That last one copies QNavigator's best teaching feature.

### 2.1 Overview (dashboard)
- A top strip that stays visible on every page: operator, RAT, band, signal bars with
  the RSRP value, registration state (home/roaming), data state and IP, GNSS fix
  (2D/3D, satellites used), module temperature and port/backend status.
- Cards: Module (model, firmware, IMEI), SIM (ICCID, IMSI, MCC/MNC of the home network, eUICC yes/no),
  Network (PLMN, cell, TAC, band/EARFCN), Data (APN, IP, traffic counters),
  GNSS (position, accuracy, TTFF) and Health (temperature, supply voltage, uptime).
- Event log: registration changes, cell handovers, PDP up/down, SIM events and fix
  gained or lost, all with timestamps.

### 2.2 Radio
- **Serving cell:** RAT, duplex, MCC/MNC, cell ID split into eNB ID (`CI >> 8`) and sector
  (`CI & 0xFF`), PCI, EARFCN converted to DL/UL frequency (3GPP 36.101 band table), band,
  DL/UL bandwidth, TAC, RSRP, RSRQ, RSSI, SINR, srxlev and TX power when reported.
- **Signal charts:** RSRP, RSRQ, SINR and RSSI over time (1 s to 10 s sampling, 1 h ring buffer,
  pause and zoom), with colour bands for quality thresholds taken from the theme (green, yellow, red).
- **Neighbour cells:** intra- and inter-frequency LTE and WCDMA tables, sortable, with
  a "stronger than serving" highlight. On the EC25 this already showed band-20
  neighbours about 12 dB stronger than the band-7 serving cell.
- **Carrier aggregation** (`AT+QCAINFO`) where the firmware supports it.
- **Network scan:** `AT+COPS=?` and `AT+QSCAN` where supported. These run on the
  *secondary* AT port so polling keeps going during a scan of several minutes.
- **Configuration** (write, confirmation needed): band mask editor (checkboxes decoded
  from `AT+QCFG="band"`), scan mode and order, roaming service, service domain, and
  cell/EARFCN lock (`AT+QNWLOCK`), always with an "undo to previous" snapshot.
- **Optional, opt-in:** OpenCellID or Mozilla-style lookup of cell positions to plot
  serving and neighbour sites on the GNSS map. This needs an API key and sends cell IDs
  to a third party, so it's off by default.

### 2.3 SIM / eSIM
- Card status, PIN1/PIN2/PUK retry counters (`AT+QPINC?`), lock state, ICCID, IMSI,
  MSISDN, SMSC, SPN, home PLMN, preferred PLMN list, SIM detection and hot-plug config.
- **PIN management** (W!): enable, disable or change PIN, always showing the
  remaining retries *before* sending. The app never stores a PIN and never sends PIN2
  automatically.
- **eUICC panel** (read-only over AT):
  - Detection: try `AT+CCHO` on the ISD-R AID.
  - EID through ES10c GetEID (`BF3E`), with `61xx` handled by GET RESPONSE.
  - EuiccInfo1 and 2 (`BF20`, `BF22`), and the profile list (ES10c GetProfilesInfo `BF2D`)
    showing ICCID, name, provider, class and state.
  - Logical channels are tracked and always closed (see §1).
- **eSIM profile operations** (enable, disable, delete, download with an activation code)
  are handed to **`lpac`** when it's installed (optional dependency), over its QMI/MBIM
  backend. They're shown with a strong warning, because switching profiles can drop the
  connection and the bootstrap profile.
- **Raw APDU console:** `AT+CSIM` and `AT+CGLA` with hex helpers and a status-word
  decoder (9000, 61xx, 6Cxx, 6A82, …).

### 2.4 Data
- PDP contexts (`AT+CGDCONT?`), activation state, addresses, dynamic parameters
  (`AT+CGCONTRDP`), DNS and QoS.
- **Connection owner awareness:** shows whether NetworkManager or ModemManager holds the
  bearer (D-Bus) and the host netdev (`wwp…`) state, with its IP, route and metric. It
  only *reads* NM/MM state, unless the user picks "manage with qmodem" in settings.
- **Diagnostics on the module** (no host route needed): ping (`AT+QPING`, URC-driven),
  DNS resolve (`AT+QIDNSGIP`), NTP (`AT+QNTP`) and an HTTP GET probe (`AT+QHTTP*`).
- **Host-side diagnostics** when the netdev is up: ping or HTTP through the `wwp*`
  interface (bound socket), latency chart and an optional throughput test.
- **Traffic counters:** `AT+QGDCNT?` (TX/RX bytes) and netdev statistics from
  `/sys/class/net/*/statistics`.

### 2.5 GNSS
- **Engine control:** on/off (`AT+QGPS`), constellations (`gnssconfig`), NMEA sentence
  masks, output port, auto-start, fix frequency, XTRA/assistance status and injection,
  and assistance-data delete for cold-start tests.
- **Live fix panel:** lat/lon (switchable between decimal and DMS), altitude MSL and
  geoid separation, speed, course, fix type and quality, satellites used and in view, HDOP,
  VDOP and PDOP, UTC time, fix age and **TTFF** (measured from engine start).
- **Map:** OSM slippy map with the current position, an accuracy circle (estimated from
  HDOP, labelled as an estimate), heading arrow, breadcrumb track and an auto-follow
  toggle. Map tiles are recoloured to the theme with a shader (§5.5).
- **Sky plot:** polar elevation/azimuth plot. Satellites are coloured by constellation
  (GPS, GLONASS, Galileo, BeiDou, QZSS) and filled when used in the fix (from GSA).
- **Signal bars:** C/N0 per satellite, grouped by constellation, threshold lines.
- **NMEA console** with filter by sentence, checksum validation, pause and copy.
- **Recording:** GPX track, raw NMEA log, CSV of fixes, and replay of a recorded NMEA file.
- **Sources** (auto-detected, in priority order): gpsd JSON (`localhost:2947`, `SKY`/`TPV`)
  if running, otherwise direct NMEA from the NMEA port, otherwise ModemManager's
  Location interface, otherwise polling `AT+QGPSLOC=2` on the AT port as a last resort.

### 2.6 Messages (SMS / USSD), milestone 6
- SMS list across storages (`AT+CPMS`, `AT+CMGL`), read, delete and send, in text mode
  first with PDU mode later for full Unicode. New-message URCs (`+CMTI`) arrive as Omarchy
  notifications.
- USSD (`AT+CUSD`) for balance codes, with a history.
- When ModemManager is running, use its Messaging D-Bus interface instead of AT, so
  we don't race MM for message storage.

### 2.7 AT Terminal (passthrough)
- A full-duplex console on the chosen AT port. Commands are shown in the accent colour,
  responses in the foreground colour, `OK` in green, `ERROR`/`+CME ERROR` in red with the
  **decoded error text**, and URCs in a separate stream (togglable, with timestamps).
- Line editor with history (persistent, per modem), Ctrl+R search, **autocomplete from
  the command library** with an inline syntax hint, multi-line paste as a batch, and a
  "send raw" mode (no CR, hex input, `Ctrl-Z` for SMS bodies).
- Macros: named command sequences in TOML (for example "EID read", "full status"),
  runnable from the command palette.
- A **risk guard** applies to typed commands too. A command marked `!` in the library
  (for example `AT+CFUN=1,1`, `AT&F`, `AT+QPRTPARA`, `AT+QCFG="nvrestore"`) needs a confirm.
- The session can be exported as plain text or JSONL with timestamps. Optional redaction
  replaces IMEI, IMSI, ICCID, EID and coordinates with placeholders.
- The terminal shares the same command queue as the poller, so manual commands never
  interleave with background polling (§3.2).

### 2.8 Command Library
- A searchable catalogue of standard 3GPP 27.007 and 27.005 commands and Quectel extensions,
  grouped by area (see `docs/AT-COMMANDS.md`). Each entry has its syntax, a description,
  parameters (type, range, enum labels), risk level, a typical timeout, the models it
  applies to and whether it has been verified on hardware.
- Selecting an entry opens a **parameter form**. It builds the command, shows the exact string,
  and lets you run it or send it to the terminal.
- The catalogue is a **data file** (`data/commands/*.toml`), so users and contributors can
  extend it without rebuilding.

### 2.9 Device
- Identity: manufacturer, model, firmware revision and sub-version (`AT+QGMR`, `AT+CSUB`),
  IMEI and SV.
- Health: temperature sensors (`AT+QTEMP`), supply voltage (`AT+CBC`), with a chart.
- USB composition and network mode (`AT+QCFG="usbnet"`: QMI, ECM, MBIM or RNDIS), URC port,
  sleep and power-saving settings, RI signalling.
- The module's file system (UFS: `AT+QFLST`, `AT+QFLDS`, `AT+QFUPL`, `AT+QFDEL`), used
  for XTRA injection.
- Actions (W!): radio off, on or flight mode (`AT+CFUN`), module reboot (`AT+CFUN=1,1`),
  power down, and factory reset (typed confirmation needed).
- Host side: port map, driver (`option`, `qmi_wwan`), permissions check with fix-it buttons,
  and ModemManager state with stop/start (pkexec, only when the user asks).

### 2.10 Settings
- Backend mode (Auto, Direct AT, ModemManager), port overrides, polling intervals per
  area, history length and on-disk logging.
- Theme: *Follow Omarchy* (default), or pick any installed Omarchy theme (stock or user)
  just for qmodem, or a bundled fallback.
- Map: tile source, offline cache size and attribution.
- Privacy: **redaction mode** (masks identifiers and location in the UI and exports, for
  screen sharing) and opt-in third-party lookups.
- Read-only mode (default **on** at first run).

---

## 3. Architecture

```
┌──────────────────────────────── qmodem (GUI) ─────────────────────────────────┐
│  QML UI (pages, components)   ◄── ThemeProvider (colors.toml / shell.toml)    │
│        ▲  properties / signals                                                │
│        │                                                                      │
│  ViewModels (one per area) ── History ring buffers ── EventLog                │
└────────▲──────────────────────────────────────────────────────────────────────┘
         │ Qt signals (same process)                ┌── qmodemctl (CLI, JSON) ──┐
┌────────┴──────────────── libqmodem (QtCore only) ─┴───────────────────────────┐
│  ModemSession                                                                 │
│   ├─ DeviceDiscovery (sysfs/udev: VID/PID, bInterfaceNumber → role)           │
│   ├─ ModelProfile (EC25, EG25, EM05, RM5xx …: capabilities + parser set)      │
│   ├─ AtEngine (per port) ── CommandQueue ── ResponseParser ── UrcDispatcher   │
│   ├─ Pollers (radio 2s, health 30s, sim on-change, data 5s …)                 │
│   ├─ Backends:  DirectAt | ModemManager (D-Bus) | Qmi (qmicli proxy, opt.)    │
│   ├─ Gnss: NmeaParser ← {gpsd JSON | NMEA tty | MM Location | QGPSLOC poll}   │
│   ├─ Uicc: LogicalChannelManager, ApduHelper, Es10 (EID, info, profile list)  │
│   ├─ RiskGuard (command classification, read-only mode)                       │
│   └─ Recorder (JSONL session log, GPX, NMEA, CSV)                             │
└───────────────────────────────────────────────────────────────────────────────┘
```

- **`libqmodem`** depends only on QtCore, QtNetwork, QtSerialPort and QtDBus, with no GUI.
  It's unit-testable and reused by:
- **`qmodemctl`**, a CLI that prints JSON (`qmodemctl status`, `qmodemctl at 'AT+CSQ'`,
  `qmodemctl gnss --watch`, `qmodemctl eid`). It enables scripting, a future Omarchy
  bar widget and the test harness. The GUI and CLI coordinate through a session lock, so
  only one owns the AT port, and the CLI can attach to a running GUI over a local
  socket (`$XDG_RUNTIME_DIR/qmodem.sock`).

### 3.1 Device discovery
- Enumerate `/sys/bus/usb/devices/*` with `idVendor == 2c7c` (Quectel). Other Qualcomm
  vendors such as Sierra and Telit come later, through profiles.
- Map `bInterfaceNumber` to a role using a **per-PID table** (EC25 `0125`: 00 DM, 01 NMEA,
  02 AT, 03 AT/modem, 04 QMI). Unknown PIDs fall back to probing each tty with `AT\r`
  (with a short timeout) and checking for NMEA text.
- Watch hotplug (udev netlink via QSocketNotifier, or simply inotify on `/dev`). Handle
  module reboots gracefully: the ports vanish and come back, and the session resumes.

### 3.2 AT engine (the critical component)
- **Single in-flight command per port.** It's a FIFO queue with priorities: interactive
  (terminal or user action) goes before polling.
- **Completion rules per command:** final result codes `OK`, `ERROR`, `+CME ERROR: n`,
  `+CMS ERROR: n`, `NO CARRIER`, `CONNECT`, the `>` prompt (SMS), plus a *completion
  predicate* for URC-completed commands (for example `+QPING` waits for the summary URC,
  `+QIACT` for a delayed response).
- **Per-command timeouts** from the library (default 2 s, `COPS=?` 180 s, `QPING` count×timeout+margin).
  If a command times out, send a bare `AT` to resync the line before the next command.
- **Init sequence:** `ATE0` (no echo), `AT+CMEE=2` (verbose errors), and
  `AT+QURCCFG="urcport","usbat"` *only if the user allows it*. Otherwise URCs are read
  where the modem sends them (the default here is `usbmodem` = ttyUSB3, so listen there too).
- **URC dispatcher:** unsolicited lines (`+CREG`, `+CEREG`, `+CMTI`, `+QIURC`, `+QPING`,
  `RDY`, `POWERED DOWN`, …) are routed to subscribers whether or not a command is in flight.
- **Two AT ports:** ttyUSB2 is primary. ttyUSB3 is secondary for long commands (scans) and
  URC listening. If the modem port is used for PPP, it's left alone.
- **Port ownership check:** before opening, look at `/proc/*/fd` for other holders such as
  ModemManager, gpsd, minicom or picocom, and report *who* holds the port.

### 3.3 Backends and coexistence with ModemManager
| Situation | Behaviour |
|---|---|
| MM stopped | **Direct AT** owns the AT ports. QMI is optional through `qmicli --device-open-proxy`. |
| MM running (default on many systems) | Read through **MM D-Bus**: Modem, Modem3gpp, Signal (call `Setup(rate)` to enable the extended signal), Location (gps-nmea), Messaging, Sim. MM may probe or hold the AT ports, so raw AT goes through `Modem.Command()`, which **only works when MM runs with `--debug`**. Otherwise the terminal is disabled with an explanation, and an offer to stop MM (pkexec) for the session. |
| relctx.cellular / NetworkManager owns the bearer | Data page is read-only. qmodem never tears down a bearer it didn't create. |

### 3.4 Parsers and model profiles
- Each response type has a pure function `parse(text) → struct`, for example
  `QengServingLte`, `QengNeighbour`, `CopsList`, `QcfgBand`, `NmeaGsv`, `Es10ProfileInfo`.
- A **ModelProfile** declares supported commands, field layouts and unit scales (for example
  SINR scaling for `QCSQ` vs `QENG`, the EARFCN band table and band-mask bit meanings), and
  version quirks keyed on the firmware revision regex.
- Decoders: CME/CMS error tables, ISO 7816 status words, band bitmasks, EARFCN to frequency,
  PLMN to operator name (bundled MCC/MNC list), CCLK quarter-hour time zones, CSQ to dBm.

### 3.5 Data and history
- In-memory ring buffers per metric, sized from settings. An optional JSONL session log
  goes to `~/.local/state/qmodem/sessions/`. There's no database in v1. SQLite is
  available if needed later (for example for drive-test logs).
- Config is `~/.config/qmodem/config.toml`, macros are `~/.config/qmodem/macros.toml`, and the tile cache is
  `~/.cache/qmodem/tiles/`.

---

## 4. Graphical engine evaluation

### 4.1 Criteria (weighted)
1. **Runtime dependencies on stock Omarchy** (×3): what has to be installed beyond what's already there.
2. **Visual fidelity with the Omarchy shell** (×3): can it look like the same family (flat surfaces,
   tokenised colours, alpha borders, Nerd Font glyphs, crisp text)?
3. **Theming control and live reload** (×2).
4. **Custom drawing** (×2): map tiles, a sky plot and real-time charts at 60 fps with no idle burn.
5. **Text-heavy UI** (×2): terminal or log view with 10k+ lines, line editing, selection and copy, IME.
6. **System integration** (×2): serial, D-Bus, sockets, process spawning, file watching.
7. **Maturity and API stability** (×2).
8. **Footprint** (×1): RSS, startup time, idle CPU.
9. **Development speed** (×1).

### 4.2 Candidates

| Engine | New runtime deps on Omarchy | Fidelity / theming | Map, charts, sky plot | Text / terminal | Integration | Maturity | Footprint (expected, to be measured) | Notes |
|---|---|---|---|---|---|---|---|---|
| **A. Qt 6 Quick (QML) + C++20** | **None** (qtbase, declarative, serialport, svg, wayland already pulled in by Quickshell) | **Excellent.** Same toolkit and token model as omarchy-shell. Can mirror `Color.qml`/`Style.qml` | Own tile layer (the satellite-radar plugin proves it in about 130 lines of QML/JS). `Shape`/`Canvas` for plots. Shaders for tile tint | Good (`TextEdit`, virtualised `ListView`) | **Excellent** (QSerialPort, QtDBus, QTcpSocket, QProcess, QFileSystemWatcher) | High (LTS cadence) | ~40–70 MB RSS, fast start with compiled QML | Best overall fit. CMake build. |
| B. Qt 6 Quick + Python (PySide6) | None (pyside6 already installed) | Excellent (same QML as A) | Same as A | Same as A | Good (pyserial needed, or QtSerialPort via PySide) | High | ~100–150 MB, slower start | Fastest to prototype. Heavier and less robust as a long-running tool. Good for the spike. |
| C. GTK 4 (no libadwaita) + Rust or C | None for core. **libshumate** for maps (or a custom map) | Good via generated CSS. *libadwaita* would impose the GNOME look, so avoid it | Custom `GtkDrawingArea`/GSK. libshumate for maps | Very good (GtkTextView, VTE possible) | Good (gio serial is manual; zbus/gio D-Bus) | High | ~50–80 MB | A solid alternative, but it needs a second visual language next to the QML shell. |
| D. egui/eframe (Rust) | None (wayland, xkbcommon, GL present). Single static binary | Good. Full `Visuals` control, flat style is easy | `walkers` crate (OSM map), `egui_plot`, painter for the sky plot | OK (immediate-mode text editing is weaker, IME basic) | Good (serialport, zbus crates) | Medium (0.x API churn) | ~30–60 MB, near-zero idle when reactive | **Runner-up.** Best if you want "one Rust binary, no Qt". Large *build-time* crate graph. |
| E. Slint (Rust/C++) | None (bundled renderer) | Good (declarative, global theme struct) | No map or chart widgets. Custom drawing is limited (Path) | OK | Good via the host language | Medium-high | Small (~20–40 MB) | Check the licence (GPLv3 or royalty-free with attribution). The map and sky plot are the weak point. |
| F. iced (Rust) | None | Good (palette and custom styles) | Canvas is good. Map is third-party | OK | Good | Medium (breaking releases) | ~40–60 MB | Elm architecture is pleasant, but the churn is a risk for a long-lived tool. |
| G. Dear ImGui + SDL3 (C++) | None (sdl3 present) | Fair. Looks like a dev tool unless heavily styled | Full custom (ImPlot for charts, custom map) | Fair (no real text widget, selection is awkward) | Manual | High | Tiny (~15–30 MB) | Very light, but a poor fit for forms and terminal comfort. Redraw handling needs care. |
| H. Tauri / WebKitGTK | webkit2gtk-4.1 present, but Tauri runtime plus Rust | Excellent (CSS) | Trivial (Leaflet, uPlot) | Excellent (xterm.js) | Via Rust commands | Medium | **~150–300 MB**, WebKit process tree | Heavy, two stacks, and webview quirks on Wayland and NVIDIA. Rejected for "light". |
| I. TUI (ratatui) | None | Inherits the terminal theme for free (very Omarchy, like impala and bluetui) | Braille map and sky plot only | Excellent | Good | High | Minimal | Not the GUI the brief asks for. **A good optional companion** (`qmodem-tui`) on top of `libqmodem`/`qmodemctl` later. |

### 4.3 Verdict
- **Primary: A, Qt 6 Quick/QML with a C++20 core.**
  It adds no new packages on Omarchy and uses the *same toolkit and theme token model* as
  omarchy-shell, so qmodem can match the shell's look exactly. QtSerialPort, QtDBus and
  QtNetwork cover every integration need. A custom tile layer and custom charts avoid
  heavy Qt add-ons (QtLocation, QtCharts and QtGraphs aren't installed, and we won't
  require them).
  Bonus: QML components (signal glyph, sky plot) could later be reused in an Omarchy
  shell bar plugin.
- **Runner-up: D, egui (Rust)**, if a single static binary with no Qt matters more than
  exact visual parity with the shell.
- **Decision gate (M0 spike, about 2 days):** build the *same* mini screen (theme loader plus a
  live RSRP chart plus a sky plot from a recorded NMEA file plus a 10k-line log) in A and D.
  Measure RSS, idle CPU, startup time, text quality at 1× and 1.5× scaling, and how much
  code each needs. Lock the engine choice with those numbers. Prototype A in PySide6 (B)
  first if that's faster. The QML carries over unchanged.

---

## 5. Omarchy look, theming and UX

### 5.1 Theme sources (in priority order)
1. `~/.local/state/omarchy/current/theme/colors.toml`: the palette (`accent`, `background`,
   `dark_background`, `darker_background`, `lighter_background`, `foreground` and its variants,
   `selection`, `muted`, ANSI colours and brights, `mode = "dark" | "light"`).
2. `~/.local/state/omarchy/current/theme/shell.toml`: surface and control tokens (`[bar]`,
   `[controls]` normal, hover-cursor, focus and selected fill, border alpha and width, `[font]`, …).
3. `~/.config/omarchy/shell.toml`: user overrides. User keys win, matching `Color.qml`.
4. `~/.config/qmodem/theme.toml`: qmodem-specific overrides, for example chart colours.
5. A bundled fallback (a copy of a few stock palettes) when not on Omarchy.

The TOML is parsed in C++ (a small TOML subset reader: tables, strings, numbers, booleans,
the same subset the shell uses). No TOML library is needed.

### 5.2 Live reload
- `QFileSystemWatcher` on `~/.local/state/omarchy/current/` and `theme.name`. The
  theme directory is *replaced* on `theme set`, so we watch the parent and re-arm.
  Changes are debounced by 150 ms.
- Optional belt-and-braces: `qmodem --install-hook` drops a script into
  `~/.config/omarchy/hooks/theme-set.d/` that calls `qmodemctl reload-theme` over the local
  socket. This is never installed silently.
- Colour transitions are animated over about 200 ms, so the change feels like the shell's theme switch.

### 5.3 Token mapping (QML `Theme` singleton)
| qmodem role | Source |
|---|---|
| window background | `background` |
| card surface | `dark_background`, or `lighter_background` for light mode |
| card border | `controls.normal-border` at `normal-border-alpha`, width `normal-border-width` |
| hover / focus / selected | `controls.hover-cursor-*`, `focus-*`, `selected-*` fill and border alpha |
| primary text / dim text | `foreground` / `dark_foreground` |
| accent (active nav, command echo, map marker) | `accent` |
| good / warn / bad (signal quality, OK/ERROR) | `green` / `yellow` / `red` |
| constellation colours | GPS `blue`, GLONASS `red`, Galileo `green`, BeiDou `yellow`, QZSS `magenta`, other `cyan` |
| chart grid | `muted` at 30 % |
| fonts | `[font]` from shell.toml, else `omarchy font current`, else fontconfig `monospace` (JetBrainsMono Nerd Font here) |

### 5.4 Visual language
- Flat cards with 1 px alpha borders and **square corners** (or the radius from shell.toml),
  no drop shadows, and a monospace typographic scale that follows the shell's `base-size`.
- Nerd Font glyphs for icons (signal, SIM, satellite, terminal, chip). No icon theme needed.
- Dense but readable: label/value grids with tabular figures, units dimmed.
- Hyprland handles window chrome, so there are no client-side decorations. We document
  a suggested window rule (float, centred, about 1280×800) and don't edit the user's
  Hyprland config.

### 5.5 Map styling
- Raster OSM tiles go through a small fragment shader: luminance to a theme-coloured ramp
  (`darker_background` to `foreground`, roads tinted with `accent` at low strength). Dark and
  light themes then get a matching map with no per-theme tile server. The shader can be
  switched off for "true colour".
- We follow the OSM tile usage policy: a descriptive User-Agent, honour cache headers, a disk
  cache, no bulk prefetch and visible "© OpenStreetMap contributors" attribution. The tile URL
  is configurable for a self-hosted or commercial source, and offline MBTiles are a later option.

### 5.6 Layout wireframe

```
┌─────────────────────────────────────────────────────────────────────────────┐
│ 󰣺 SFR Kigen · LTE B7 · ▂▄▆_ -110 dBm · roaming · 󰩟 10.43.x.x · 󰆤 3D 9 · 30°C│
├──────────┬──────────────────────────────────────────────────────────────────┤
│ 󰕮 Overview│  ┌ Serving cell ───────────────┐  ┌ Signal (1h) ───────────────┐│
│ 󰒢 Radio   │  │ PCI 114   EARFCN 2825 (B7)  │  │ RSRP ╲__╱‾╲__  -110        ││
│ 󰒋 SIM     │  │ eNB 107187  sector 1        │  │ SINR _/‾╲___     1.6       ││
│ 󰈀 Data    │  │ TAC 0x1A2B  BW 15/15 MHz    │  └────────────────────────────┘│
│ 󰆤 GNSS    │  └─────────────────────────────┘  ┌ Neighbours ────────────────┐│
│ 󰍡 Messages│                                   │ 6300 PCI 417  -97  ▲ +13dB ││
│  Terminal│                                   │ 1501 PCI 114 -101          ││
│ 󰋗 Commands│                                   └────────────────────────────┘│
│ 󰻠 Device  │                                                                  │
├──────────┴──────────────────────────────────────────────────────────────────┤
│ ttyUSB2 ● direct · read-only · poll 2s                      :  palette  ? keys│
└─────────────────────────────────────────────────────────────────────────────┘
```

### 5.7 Keyboard-first
- `1`–`9` switch pages, `:` or `Ctrl+K` opens the command palette (pages, actions, macros,
  library entries), `/` filters the current table, `Ctrl+L` clears the terminal, `p` pauses
  charts, `f` toggles map follow, `r` toggles redaction mode, and `?` shows the shortcut sheet.
- Everything is reachable without a mouse, and focus rings use the `focus-*` tokens.

---

## 6. Safety, permissions and privacy

- **Risk levels** for every command in the library: `R` read, `W` write (reversible), `!`
  dangerous (NV, reboot, factory reset, PIN, eSIM profile, cell lock). Read-only mode blocks
  `W` and `!`. `!` always needs a confirm, and factory reset needs typed confirmation.
- **Snapshots before writes:** before changing band, scan mode or lock settings, read and
  store the current values so "revert" is one click.
- **PIN safety:** show the retries left before any PIN or PUK action, refuse to send when
  only 1 retry remains unless confirmed twice, and never store or log PINs (they're
  masked in session logs).
- **Clean exit:** close the logical channels we opened, stop the GNSS engine only if *we*
  started it, and restore the URC port if we changed it. A crash marker makes the next
  start sweep `AT+CCHC` for stale channels.
- **Permissions:** no root GUI. A first-run checklist covers the `uucp` group (port access),
  an optional udev rule for `cdc-wdm*` (QMI, installed via pkexec with the rule shown first)
  and the ModemManager state. Each item has a fix-it button that shows the exact command.
- **Privacy:** redaction mode masks IMEI, IMSI, ICCID, EID, MSISDN and coordinates (rounded
  to about 1 km or hidden) in the UI, exports and screenshots. Third-party lookups
  (cell location) are opt-in. Test fixtures committed to the repo are redacted.

---

## 7. Repository layout

```
qmodem/
├── CMakeLists.txt
├── PLAN.md
├── docs/
│   ├── AT-COMMANDS.md          # human-readable command catalogue (draft)
│   ├── ARCHITECTURE.md         # from §3, kept current
│   └── THEMING.md              # token mapping, overrides
├── data/
│   ├── commands/*.toml         # command library (source of truth for docs + UI)
│   ├── models/*.toml           # model profiles (ports, capabilities, quirks)
│   ├── mccmnc.csv              # operator names
│   └── themes/*.toml           # bundled fallback palettes
├── src/
│   ├── core/                   # libqmodem (QtCore/Network/SerialPort/DBus)
│   │   ├── discovery/  at/  parsers/  backends/  gnss/  uicc/  util/
│   ├── cli/                    # qmodemctl
│   └── app/                    # GUI: main.cpp, viewmodels/, theme/
├── qml/
│   ├── Theme.qml  Style.qml    # singletons mirroring omarchy-shell tokens
│   ├── components/             # Card, KeyValueGrid, SignalGlyph, LineChart, SkyPlot, SnrBars, SlippyMap, Terminal …
│   └── pages/                  # Overview, Radio, Sim, Data, Gnss, Messages, Terminal, Library, Device, Settings
├── shaders/                    # map tint
├── tests/
│   ├── fixtures/               # recorded (redacted) AT/NMEA/QMI transcripts
│   ├── parsers/                # QtTest unit tests
│   └── sim/                    # fake-modem PTY simulator
├── packaging/
│   ├── PKGBUILD
│   ├── qmodem.desktop
│   └── hyprland-window-rule.example
└── tools/                      # dev scripts (record session, redact fixtures)
```

---

## 8. Testing strategy

- **Parser unit tests** run on recorded transcripts. This session already produced real EC25
  outputs (ATI, QENG serving and neighbour, QCSQ, COPS, CGDCONT, QCFG band, QPING URCs,
  QGPSLOC, NMEA GGA/RMC/GSV, CCHO/CGLA EID exchange, qmicli outputs) to seed the
  fixtures, with identifiers redacted.
- **Fake modem simulator** (`tests/sim`): opens a PTY pair, answers from a scripted
  YAML/TOML scenario (static replies, state machines for PIN and CFUN, URC injection,
  latency, timeouts, garbage lines), and replays NMEA files at real speed. The GUI can then
  be developed and demoed without hardware, and CI can run end-to-end tests.
- **AT engine property tests:** interleaved URCs during commands, partial reads, CR/LF
  variants, timeouts with resync, and queue priority.
- **Hardware smoke test** (`qmodemctl selftest`): runs a read-only command set and reports
  which commands and fields are supported. Its output feeds model profiles and the
  "verified" flags in the library.
- **UI checks:** a screenshot test per page in 2 dark and 1 light theme, plus a theme switch
  while running (no restart, no leftover colours).

---

## 9. Milestones

| # | Milestone | Content | Done when |
|---|---|---|---|
| M0 | **Engine spike** (about 2 days) | A vs D mini screen (§4.3), theme loader, measurements | Engine locked, numbers recorded in `docs/ENGINE.md` |
| M1 | **Core** | Discovery, AT engine plus queue plus URCs, ModelProfile EC25, parsers for overview and radio, fake-modem sim, `qmodemctl status/at` | `qmodemctl status --json` matches the hardware, parser tests green, the sim runs CI |
| M2 | **Shell and Overview / Radio** | App frame, nav, status strip, Theme singleton with live reload, Overview, Radio (charts, neighbours, decoders), Device (read) | Theme switch is live. One hour of polling with no leaks or stalls, and idle CPU under 1 % |
| M3 | **GNSS** | NMEA parser, gpsd/tty/MM/QGPSLOC sources, map with tint shader and cache, sky plot, SNR bars, TTFF, GPX/NMEA recording | Fix, sky plot and track match `cgps`. Tile policy is respected |
| M4 | **Terminal and Library** | Terminal (history, autocomplete, macros, risk guard, export, redaction), command catalogue TOML plus parameter forms | All of `docs/AT-COMMANDS.md` is in TOML. Dangerous commands are gated |
| M5 | **SIM / eSIM and Data** | SIM status and PIN tools, UICC channel manager, EID, profile list (ES10c), lpac bridge (opt.), data contexts, module and host diagnostics, MM/NM awareness | EID and profile list read with zero leaked channels. Ping/DNS/NTP work |
| M6 | **Messages and polish** | SMS/USSD (AT and MM backends), notifications, redaction mode everywhere, settings, first-run checklist | Usable daily, docs complete |
| M7 | **Packaging and extras** | PKGBUILD/AUR, desktop file, window-rule example, optional theme hook, optional `qmodem-tui` or bar widget on `qmodemctl` | `makepkg -si` install on a clean Omarchy works |

---

## 10. Packaging and integration

- **Arch package** `qmodem`: depends on `qt6-base qt6-declarative qt6-serialport qt6-svg`
  (all already present on Omarchy). Optional dependencies: `gpsd` (shared GNSS source), `libqmi` (QMI
  diagnostics), `modemmanager` (MM backend), `lpac` (eSIM profile operations).
- A `.desktop` entry, so it shows up in the Omarchy menu and launcher. The suggested keybinding and window
  rule are documented, not installed.
- Notifications go through the freedesktop D-Bus API (the Omarchy shell displays them).
- `qmodemctl` lets the existing `jon.modem` or `relctx.cellular` plugins (or a new tiny bar
  widget) show qmodem data, and "open qmodem on this page" deep links (`qmodem --page gnss`).

---

## 11. Risks and open questions

| Risk | Mitigation |
|---|---|
| AT formats differ per model and firmware | ModelProfile plus fixtures plus `selftest`. Show unknown fields raw instead of failing |
| Contention with ModemManager, gpsd or the user's own minicom | Ownership detection that names the holder. MM backend. gpsd as a GNSS source rather than fighting it for the port |
| URC port is `usbmodem` (ttyUSB3) by default, so URCs are missed on ttyUSB2 | Listen on both AT ports. Offer (never force) a change to `usbat` |
| Long commands (`COPS=?`) block polling | Run them on the secondary port. Show a progress spinner and allow cancel (`AT` abort where supported) |
| OSM tile policy and offline use | Disk cache, attribution, configurable source, MBTiles later |
| eSIM operations can strand the device without connectivity | Only through lpac, with strong warnings and a "keep the bootstrap profile" check. Read-only by default |

> **2.0 (2026-10-08):** eSIM profile management moved into qmodem. The Kigen SDK's `lpa` runs as
> a subprocess and reaches the eUICC through a qmodem APDU bridge (the SDK's TCP transport)
> instead of lpac over QMI. The SDK is not linked, so it can evolve on its own and stays out of
> the repository. See [ESIM.md](ESIM.md).
| Qt version churn | Use the stable Qt Quick API only. Don't depend on QtLocation, QtCharts or QtGraphs |

**Open questions for you:**
1. Core language: **C++20 with Qt** (recommended), or Rust (egui, or cxx-qt with QML)?
2. Is Messages (SMS/USSD) needed in v1, or can it slip after GNSS, SIM and Data?
3. Map tiles: the public OSM tiles with a cache are fine for personal use. Do you want a commercial or
   self-hosted source configured from the start (for example for team use at Kigen)?
4. Should qmodem be able to *manage* the data connection, or always defer to NetworkManager
   and relctx.cellular?
5. Beyond Quectel EC25: which other modules should get first-class profiles (EG25-G,
   EM05, RM500Q/RM520N for 5G NR fields)?
