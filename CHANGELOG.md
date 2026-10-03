# Changelog

All notable changes to qmodem. Versions follow [semantic versioning](https://semver.org).

## [1.0.0] — 2026-10-03

First release: a standalone workbench for the Quectel EC25 in C++/Qt 6, styled after Omarchy.
Validated on an EC25-E (`EC25EFAR08A07M4G`) with ModemManager 1.24 and NetworkManager.

### Modem and data
- **Hybrid connection model.** ModemManager and NetworkManager run the data call. qmodem
  manages gsm profiles (create, edit, delete, connect, disconnect, WWAN radio, route metric)
  and talks AT and NMEA directly on ports ModemManager is told to ignore (`78-qmodem.rules`).
- **AT engine:**
  - one command at a time, with a priority queue (interactive before polling) and per-command
    timeouts with line resync
  - URC routing, and commands that complete on a later result (`QPING`, `QIDNSGIP`, `QNTP`)
  - PIN masking, and an exclusive port lock
- **Parsers and decoding** for the EC25's identity, SIM, registration, operator, signal, serving
  and neighbour cells, band masks, cell lock, PDP contexts, counters, health, clock and GNSS
  responses. EARFCN is converted to frequency, along with eNB/sector, bandwidth and CME/CMS/SW
  error texts.
- **eUICC read-out over AT:** EID, EuiccInfo2 and the profile list through the ISD-R, with
  chunked GET RESPONSE. Logical channels are tracked and closed, including after a crash.
- **GNSS:** an NMEA 0183/4.10 decoder (multi-constellation, signal ids), with gpsd used when it
  owns the port, plus TTFF, track, GPX and NMEA recording, and NMEA replay.

### Interface
- Ten pages: Overview, Radio, SIM/eSIM, Data, GNSS, Terminal, Commands, Device, Setup, Settings.
- **Omarchy look.** The active theme's `colors.toml` and `shell.toml` (the shell's control
  tokens, font size and spacing) with live switching, per-app theme choice and colour
  overrides. Nerd Font icons.
- **Status strip** with a fixed AT activity dot (idle, sending, receiving) and READ-ONLY and
  REDACTED badges.
- **Radio:** live RSRP/RSRQ/SINR/RSSI charts, a neighbour table with the gap to the serving
  cell, the LTE band editor with revert, scan mode and order, roaming, service domain, operator
  scan and selection, and cell lock.
- **GNSS:** an OSM map tinted to the theme by a shader (accuracy circle, heading, track,
  follow), a sky plot, C/N0 bars, engine control (cold start, auto-start, output port) and an
  NMEA console.
- **Terminal:**
  - history, completion from the library and a live risk hint
  - URC, background polling and timestamp toggles in the header
  - export
  - editable, saved quick-command chips, shared with the Commands page; sensitive entries are
    masked and marked
- **Commands:** the terminal on the left, a searchable 115-entry catalogue (3GPP and Quectel,
  each with its risk and EC25 verification status), and details with a parameter form. Run,
  edit in the terminal, add to quick commands, copy.
- **Setup checklist** with fixes through `pkexec qmodem-setup`: uucp group, ModemManager, port
  rule, conflicts, WWAN, profile, AT session, GNSS.
- **Safety and privacy:**
  - read-only mode by default
  - AT commands run without confirmation once writes are enabled
  - page write actions confirm (optional), and dangerous ones always do
  - redaction mode for identifiers, IPs, cells and position
- Desktop notifications for registration loss, SIM changes and module restarts.

### Tools
- `qmodemctl`: `ports`, `status`, `at`, `eid`, `gnss`, `data`, `connect`, `disconnect`,
  `profile-add`, `profile-delete` (JSON output).
- `qmodem-sim`: an EC25 simulator on two PTYs (AT with eUICC APDUs and URC results, and moving
  multi-constellation NMEA).
- `tools/screenshots.sh`: offscreen renders of every page against the simulator.

### Quality
- Eight QtTest suites, including an end-to-end session against the simulator. Parsers are
  tested against real EC25 captures with identifiers replaced.
- CI in an Arch container: build, tests, an installed-binary smoke test and screenshots.
- Arch package (PKGBUILD), desktop entry, man pages, a user guide and a developer guide.

[1.0.0]: https://github.com/lbonvarl/qmodem/releases/tag/v1.0.0
