# Changelog

All notable changes to qmodem. Versions follow [semantic versioning](https://semver.org).

## [2.3.1] — 2026-12-20

On Windows, the Data page now follows the selected USB modem when multiple
mobile broadband adapters are present. Use `qmodemctl --port COMn data` to
select the modem from the CLI.

- Report a disabled mobile broadband radio before attempting a connection.
- Clear stale terminal completions when recalling history or prefilling a command,
  and let Tab move focus when there is no completion.
- Licensed under the GNU GPL, version 3 or later; the packages include the license.

## [2.3.0] — 2026-12-19

Adds the native MSVC Windows port and a portable Windows x64 ZIP with the GUI, CLI and modem simulator.

- Win32 serial I/O, USB modem discovery and COM port hotplug notifications.
- Windows Mobile Broadband controls for radio, connection status and APN profiles.
- Named-pipe simulation, AT and GNSS over CMUX, and support for the Windows Kigen SDK.

## [2.2.6] — 2026-12-16

AT command validation and credential masking are stricter. QML lint is clean, and
Kigen IPA 0.7.2 EID reads work with the newer response format.

### Fixed

- Reject embedded carriage returns, line feeds and NUL characters before an AT request
  reaches the serial port. Check every command in a chain for CMUX changes. A question
  mark at the end of an assignment no longer classifies it as a query.
- Keep sensitive arguments out of terminal history, output, modem echoes and CLI
  diagnostics, including chained commands and unquoted PINs. Remove affected entries
  when loading existing terminal history.
- Decode EIDs from IPA 0.7.2 data records and preserve compatibility with older
  response messages.
- Bind QML map delegates to their component and avoid shadowing the built-in
  `state` property in the Commands badge.

### Added

- A native Windows x64 build with COM-port discovery and serial AT and NMEA support.
  See the [Windows guide](docs/WINDOWS.md) for platform scope.
- A [TLA+ model](formal/README.md) for the AT scheduler that checks ordering,
  cancellation, unsolicited responses and timeout recovery with TLC.

## [2.2.5] — 2026-11-16

A packaging release: the macOS download is a third smaller. Nothing changes in the app.

### Changed
- macOS: `qmodem.app` carries only the parts of Qt it loads. Against 2.2.4, the app shrinks
  from 157 MB to 98 MB and its zip from 58 MB to 36 MB. macdeployqt copied all eight Qt Quick
  Controls styles and what they bring (Dialogs, Particles, QtWidgets, SQL drivers); qmodem uses
  the Basic style. `packaging/macos/prune-bundle.py` removes the rest and fails the build if
  anything left links against something removed.
- CI: the bundle smoke test fails when the bundled app reports a missing QML module. The app
  itself keeps running without the control, so the test passed before.

## [2.2.4] — 2026-11-15

A quality release: QML checked at build time, and releases built by CI.

### Fixed
- The status strip's AT activity dot and the banner each declared a `state` property, which
  hid Qt's own `Item.state`; they are renamed. Found by qmllint, with a few other spots Qt calls
  undefined behaviour (an item sized inside a layout, `pressed` read on a plain item).
- `tools/screenshots.sh` runs from any directory (it failed from `tools/` with "qmodem-sim
  failed to publish PTYs"), and says "Build first" when the build directory has no executables.

### Changed
- The `Qmodem.Core` QML module (`App`, `Theme`, the charts and the types under `App`) is declared
  at build time instead of registered at run time, so qmllint checks every binding and
  qmlcachegen compiles them. CI fails on any qmllint warning.
- CI: GitHub Actions on Node.js 24 (checkout v7, upload-artifact v7, install-qt-action v4.5),
  pinned to commit SHAs and kept current by Dependabot.
- Releases: a `v*` tag runs the whole CI, builds the Arch Linux x86_64 and ARM packages and the
  macOS bundle, and drafts the GitHub release with all three
  ([Releasing](docs/DEVELOPER.md#releasing)).

## [2.2.3] — 2026-11-15

### Added
- Port picker: click the port at the bottom of the sidebar to list the USB serial ports,
  grouped by device, with each port's modem profile and role (AT, NMEA, DM). **Connect**
  uses a chosen port. **Disconnect** closes the AT and NMEA ports and keeps them closed so
  another tool can use them without quitting qmodem. **Auto** returns to finding the modem
  automatically. The list follows plug and unplug. See the
  [user guide](docs/USER-GUIDE.md#choosing-the-port-connecting-and-disconnecting).
- `qmodemctl ports` lists the USB serial ports on Linux too (`usbSerialPorts`), with their
  profile and role.

### Fixed
- GNSS: when connecting to gpsd on `localhost:2947` hangs, qmodem falls back to the NMEA port
  after 1.5 seconds instead of waiting with no GNSS source.
- The GNSS session tests no longer depend on what runs on port 2947 of the test machine: they
  read the simulator's NMEA port with gpsd turned off. They failed on GitHub's macOS runner, so
  2.2.2 had no passing CI run on macOS; anything accepting connections on that port reproduces
  the failure on Linux.

### Changed
- GNSS page: the Engine card is at the top left, with the map beside it, so starting and
  stopping the engine no longer needs scrolling. In a one-column window it is above the map.

## [2.2.2] — 2026-11-04

### Fixed
- eSIM: `lpa` and `ipa` are found when qmodem is started from Finder or the Dock, which only
  have a minimal `PATH`. qmodem now also looks in `/usr/local/bin`, `/opt/homebrew/bin`,
  `/opt/kigen-sdk/bin`, `~/.local/bin` and next to the app.

### Added
- Nordic: the Thingy:91 X Serial Modem build sends modem traces to the board's trace port,
  so nRF Connect's Cellular Monitor fills its dashboard and Wireshark decodes the trace.
  `tools/nordic/build.sh` builds it with Nordic's `nrf91-modem-trace-uart` snippet, and the
  [Nordic guide](docs/NORDIC.md) describes setting up the SDK, on macOS too.

## [2.2.1] — 2026-10-20

A review release. A code review of the whole project and a Thingy:91 X on macOS found holes in
the read-only guard and redaction, an eSIM bridge crash, and Nordic readings missing in RRC
idle. macOS is now checked on hardware ([macOS](docs/MACOS.md)).

### Added
- An app icon: the q of qmodem with full cellular signal in its bowl. It ships as freedesktop
  hicolor icons (16 to 512 px and scalable; the desktop entry uses `Icon=qmodem`), as the
  `qmodem.app` icon, and as the window icon. Small sizes have their own drawing.
  `tools/icons/render.sh` renders them from the SVG sources in `data/icons`.

### Changed
- `qmodemctl at` sends a command that changes the modem (risk **W** or **!**) only with
  `--write`, as `esim` and `bridge` already did.
- `AT+CSIM` and `AT+CGLA` are rated by their APDU: reads, channel management and ES10 read
  requests (EID, profile list, EuiccInfo…) are reads; anything else, such as enabling or
  deleting a profile, is **!**. `AT+CGLA` was a read whatever it carried.

### Fixed
- **Read-only mode:**
  - A command line is as risky as its riskiest command: `AT+QADC=0;+CFUN=1,1` passed as a
    read.
  - A template placeholder matches one parameter of its type: `AT+QICSGP=1,1,"apn",…`, which
    sets the APN and credentials, matched the read form.
  - Unknown commands are writes unless they query or test (`?`, `=?`): `ATD…`, `ATH`, `ATZ0`,
    `AT&W0`, `AT^SMSO` and `AT#XMODEMRESET` passed.
  - Test commands (`=?`) are reads.
  - New library entries: `AT+QICSGP` (set), `ATD`, `ATH`, `ATA`, `AT^SMSO`, `AT#XMODEMRESET`,
    `AT^SCFG` (read), `%CONEVAL`, `%SHORTSWVER`, `AT+CEER`, `AT+CLAC`, `AT+GMI/GMM/GMR/GSN`;
    `AT+CPINR="…"` and `AT+CGPADDR=<cid>` read. `#XSLEEP` offers 1 or 2.
- **Redaction:**
  - A Quectel ICCID with a trailing F, cell ids, TACs and IP addresses in the terminal, and
    the cell id in the cell-change event are masked.
  - On the eSIM page, the job titles, the Recent table, the delete confirmation and the
    decoded JSON are masked, and copying the EID is off.
- **eSIM:**
  - The bridge no longer touches freed memory when the tool is cancelled while a channel
    opens or reopens.
  - Activation and confirmation codes no longer appear in the job result or in
    `qmodemctl esim`'s JSON. The confirmation code is typed without echo.
  - A nickname starting with `-` is refused, and the inputs no longer accept a trailing line
    break.
  - In read-only mode, a STORE DATA block that does not continue an ES10 read request is
    refused.
  - A logical channel whose close got no answer stays tracked, so it is closed later.
  - `6Cxx` resends the command with the right Le.
  - The class byte keeps the secure-messaging bits, and CSIM addresses channels 4 to 19.
  - When the bridge refuses the tool (on macOS, for instance), the reason is shown.
- `qmodem.ini` and the files in the state directory (terminal history, exports, tracks,
  channels) are readable by you only (0600, directories 0700), as the user guide said.
- The GUI quits on SIGINT, SIGTERM and SIGHUP as on closing its window. A `kill` or a logout
  left a Nordic modem in CMUX mode and the eUICC channels open.
- Quitting during a band or RAT change waits for it or its recovery: the radio stayed at
  `CFUN=4`.
- **`qmodemctl`:**
  - It attaches to the CMUX link a killed session left on a Nordic modem, and returns the
    modem to plain AT. Plain AT timed out, and `status` ran for minutes.
  - `status` and `gnss` stop when the modem answers neither ATI nor AT+CGMM.
  - `data` reports at once without `nmcli` (macOS), instead of after 120 s.
  - `gnss` has the transport key on every modem.
- **Nordic, found on a Thingy:91 X (mfw 2.0.4, Serial Modem 1.0.1):**
  - In RRC idle `%XMONITOR` and `+CESQ` have no measurements, so the pages showed no signal.
    `%CONEVAL` now gives RSRP/RSRQ/SNR, PCI/EARFCN, the CE level and the RRC state.
  - The RRC state reaches the Radio page.
  - An empty network name no longer hides the operator.
  - PIN/PUK retries are asked per code, since the firmware rejects the bare `AT+CPINR`. They
    are asked again on the slow poll while unknown, because `+CPINR` sometimes fails on a
    ready card.
  - Errors keep their code (`AT+CMEE=1`, as `AT+CMEE=2` is refused).
  - The six-field `%XBANDLOCK?` answer is read; the band editor got nothing.
  - The SIM is read again when its notification arrives during a read: after **Enable SIM**
    it could stay "not ready" until the slow poll.
  - `%NCELLMEAS`:
    - Timing advance 65535 means unknown.
    - RSRP and RSRQ use their extended ranges.
    - No neighbour search while GNSS runs.
  - No empty parts in the eDRX text.
- `+CEREG` with PSM fields (n=4/5) took a PSM timer for the cell id.
- The Radio page shows a 3-digit MNC with its leading zero and never "undefined".
- The Device page hides Revision when the modem has none.
- The theme was reloaded on every settings change, page switches included.
- Qt 6.12 no longer warns about the icon font fallback.
- CMUX: a failed write ends the negotiation, and a late failure cannot close a reopened port.

## [2.2.0] — 2026-10-20

macOS: qmodem runs on macOS 12+ (Apple silicon and Intel) with USB CDC-ACM modems such as the
nRF9151 on Thingy:91 X. The release has a universal `qmodem.app`. It is built and tested in CI
against the simulator, not yet on hardware ([macOS](docs/MACOS.md)).

### Added
- macOS USB discovery through the I/O Registry: a modem with a profile is found on its
  `/dev/cu.*` ports, the CDC data interface mapped back to the profile's interface number.
  `qmodemctl ports` lists every USB serial port with its USB ids and interfaces.
- `qmodem.app` for macOS 12+ (`arm64` and `x86_64`), with `qmodemctl` and `qmodem-sim`, built
  by `packaging/macos/make-app.sh`. It is signed ad hoc, not notarized.
- The bundled Font Awesome 4.7 (SIL OFL 1.1) draws the icons when no Nerd Font is installed
  (Qt 6.8+). Without fontconfig, the text uses Menlo instead of the proportional UI font.

### Changed
- Outside Linux, ModemManager, NetworkManager, udev and polkit integration is off, as with
  `--no-system`, and Setup shows only the modem and session checks.
- The state directory honours `XDG_STATE_HOME` on every platform (Qt ignores it on macOS), so
  the session tests stay isolated there; Qt's test mode keeps its own location.
- Shared raw PTY allocation for CMUX, the simulator and the transport tests: `posix_openpt`
  with atomic close-on-exec on Linux (libutil is no longer linked), `openpty` on macOS.
- Generated QML moves to `build/qml/Qmodem`, the import root for qmllint and qmlls: a
  `Qmodem/` directory next to the `qmodem` executable collides on case-insensitive disks.
- CI: macOS (Qt 6.8.3 universal, packaged and smoke-tested with Qt hidden), minimum Qt 6.5 and
  Clang ASan/UBSan jobs, JUnit and failure artifacts, and screenshots of the eSIM pages
  (SGP.22/SGP.32), EG91, Cinterion and the three Nordic firmware modes. Only pull-request runs
  cancel superseded ones.
- `tst_esim` runs on macOS, skipping the 12 cases that connect to the APDU bridge.
- The screenshot driver fails on simulator, application or capture errors instead of
  accepting stale images; saving a screenshot that fails exits nonzero. It can run the
  binaries inside `qmodem.app` (`QMODEM_BIN`, `QMODEM_SIM_BIN`).
- Refreshed development instructions and hardware-validation notes.

### Fixed
- The screenshot driver works with macOS's `/bin/bash` 3.2, whose `source` read an empty
  pipe for the simulator's port list.
- The Sierra single-band test explicitly constructs a QVariant, avoiding Qt 6.12's
  single-integer QList size-constructor ambiguity.
- State-directory lookup supports Qt 6.5/6.6, before Qt added GenericStateLocation.
- The eSIM service's inline busy check no longer needs a complete bridge type on Qt 6.5.
- Pages load on Qt 6.5 without the Qt 6.6-only uniform grid cell property.
- An empty `XDG_STATE_HOME` no longer points Omarchy theme lookup at `/omarchy`.

## [2.1.0] — 2026-10-13

SGP.32: IoT eUICCs managed by an eIM, through the Kigen SDK's `ipa`, which reaches the eUICC
through qmodem's APDU bridge like `lpa`.

### Added
- **IoT eUICC (SGP.32) on the eSIM page.** qmodem's own read-out tells an IoT eUICC from a
  consumer one (it answers GetEimConfigurationData) and reads its eIMs, connectivity
  parameters, the eUICC package results still waiting for the eIM, and the SGP.32 fields of
  EuiccInfo2 (IPA mode, SGP.32 version) and of the profiles (emergency, fallback). The page
  then adds:
  - **eIM:** the configured eIMs (ID, type, protocols, direct or indirect download, key
    fingerprint, counter, certificate issuer), the connectivity parameters and the pending
    package results. **Poll the eIM** runs `ipa poll`: the eUICC packages it has for this
    eUICC (download, enable, disable, delete, eIM changes) run, and their results and the
    notifications go back to it, with the modem's TAC and an optional rPLMN. **Add the first
    eIM** (key or certificate in hex or PEM), run an **eIM package** from JSON or a file
    (`ipa process`), **Read with ipa**, and **exports**: the EIS (eUICC Information Set),
    the eUICC and EUM certificates and the eIM's keys, in `~/.local/state/qmodem/esim/`.
  - **Fallback and emergency:** enable or disable the emergency profile, switch to the
    fallback profile and back, roll back after an eIM package.
  - **Add a profile** through `ipa`: a direct download (ES9+) from an activation code, the
    default SM-DP+ or the SM-DS, as an ESipa profile download trigger run by `ipa process`;
    `lpa` stays available.
  - The SGP.32 memory reset (seven options, including the eIM configuration) and IPAe
    activation.
  - **Send** delivers the pending notifications with `lpa`, one at a time, to the server each
    one names; a poll of the eIM delivers them through the eIM.
- **The bridge carries on after a card reset.** When the modem refuses an APDU on an open
  channel at once, as after the REFRESH of a profile switch, the bridge opens the ISD-R again
  (for about 25 s while the SIM restarts) and resends the APDU when it starts a new command.
  `ipa poll` therefore delivers the result of an enable to the eIM after the switch. The
  `ERROR` the EC25 gives after about 6 s when the card is slow is not taken for a reset: that
  command reached the card.
- **`qmodemctl esim --tool ipa`** decodes `getEid`, `listProfiles`, `info` (with the eIM
  configuration, connectivity parameters, addresses and certificates), `list`, `poll`,
  `process`, `eis`, `addInitialEim`, and the SGP.32 result code of `emergency`, `fallback`,
  `rollback`, `reset` and `activate`. Read-only runs give `--no-notifications` only to the
  `ipa` commands that take it (`info` and `list` refused it). `qmodemctl eid` adds `sgp32`,
  `eims`, `connectivity` and `packageResults`.
- `qmodem-sim --euicc sgp32`: an IoT eUICC with an eIM, a fallback profile, a pending eUICC
  package result and the SGP.32 result codes of the local operations; the real `ipa` runs
  against it. `tools/screenshots.sh` takes `EUICC` and `SIZE`.

  An eUICC package that changes profiles, and so the recovery after the card reset, still needs
  packages queued for this eUICC at the eIM.

### Changed
- The eSIM page names the kind of eUICC (consumer SGP.22, IoT SGP.32) and the `ipa` version;
  the profile class shows the emergency and fallback attributes.
- `EuiccLink::transmitApdu` says whether the modem refused the command (it never reached the
  card), so the bridge only resends those.

### Fixed
- The memory reset options of the eSIM page could not be ticked, so **Reset eUICC memory**
  stayed disabled (2.0.0).
- The event log got the whole `lpa` command line of an operation, activation and
  confirmation codes included (2.0.0); codes are now masked.

## [2.0.0] — 2026-10-08

eSIM profile management: a dedicated eSIM page that runs the Kigen SDK's `lpa` through qmodem,
which keeps the AT port. qmodem does not build or link the SDK; the `kigen-sdk` package provides
the tools (optional: reading the eUICC works without it).

### Added
- **eSIM page** (`Ctrl+4`): the eUICC (EID, SGP.22/profile/firmware versions, free memory,
  certificate issuers, default SM-DP+ and root SM-DS), the profiles with enable, disable,
  rename and delete, a download from an activation code (`LPA:1$…`, with confirmation code),
  from the default SM-DP+ or through SM-DS discovery, the pending notifications with Send,
  the default SM-DP+ address, LPAe activation and the eUICC memory reset. Operations run
  `lpa` through the bridge with their stage (from the ES10 requests), the install progress
  of a profile package, the APDU count and Cancel; the download confirmation and the
  confirmation code are asked in a dialog. Every change is refused in read-only mode, asks
  for a confirmation (a dangerous one for enable, disable, delete, discovery and reset), and
  is followed by a new read of the card once the modem has the SIM back. Card state comes
  from qmodem's own eUICC read-out, so the page reads the card without `kigen-sdk`. qmodem serves the Kigen SDK's TCP eUICC transport (`lpa --tcp`, the
  protocol of `simlink`) on 127.0.0.1 and carries the APDUs over its own AT queue, so the SDK
  tools work while qmodem keeps the AT port. The bridge only lends logical channels: MANAGE
  CHANNEL is answered with a virtual channel, the SELECT that follows opens a real one
  (`AT+CCHO`, or MANAGE CHANNEL through `AT+CSIM`), and a client can close only channels it
  opened (the SDK closes channel 1 on every connect). The basic channel and SIM Toolkit
  commands stay with the modem. In read-only mode only ES10 requests that read the eUICC pass
  (EID, profiles, EuiccInfo, addresses, notification lists, RAT, IPA/eIM data). Connections
  must come from this user, and from the expected process when one is given. Modem errors,
  which the protocol cannot carry, become status word `6F00`.
- **`qmodemctl bridge`** serves the eUICC to the SDK tools until interrupted (port 23552, the
  SDK's default; `--write`, `--trace`).
- **eUICC read-out** adds EuiccInfo1 (the certificate issuers: GSMA CI or the SGP.26 test CI),
  the configured addresses (default SM-DP+, root SM-DS) and the pending notifications
  (ListNotification), in `uicc.info1`, `uicc.addresses` and `uicc.notifications` (and
  `qmodemctl eid`).

  A test download could not be made: the Kigen SM-DP+ is not reachable from the test network,
  and this eUICC trusts only the live GSMA CI, so it correctly refuses kigen-sdk's mock
  SM-DP+ (SGP.26 test CI).
- **`qmodemctl esim <lpa command>`** runs a Kigen SDK tool command through the bridge and prints
  the result as JSON, decoded for `getEid`, `listProfiles`, `config`, `info`, `rat` and
  `discover`. Read-only unless `--write`; prompts are asked on the terminal; `--tool ipa`.
- `LpaRunner` runs the tools with `KDM_OUTPUT_FORMAT=xml` and relays their prompts (download
  confirmation on standard error, the confirmation code as a bare text line), with cancel and a
  watchdog. Its reader copes with what the tools print: an element written over several lines,
  unescaped bodies, and a prompt without a newline.
- Cinterion: the bare `9000` answer to the last STORE DATA block is followed by GET RESPONSE
  for single APDUs too (driver setting `storeDataKeepsResponse`).
- `qmodem-sim` answers STORE DATA with channel bits and Le, and GET RESPONSE in any class, as
  the Kigen SDK sends them.

### Changed
- The SIM page keeps the card status, identity and PIN; the eUICC moved to the eSIM page
  (a summary stays, with a link).
- Page shortcuts: eSIM is `Ctrl+4`, the pages after it move one place (Data `Ctrl+5` …
  Device `Ctrl+9`), Setup is `Ctrl+0` and Settings `Ctrl+,`. The last page is remembered by
  name; the 1.x setting is migrated.

### Fixed
- Radio: the hidden GSM and UMTS band fields no longer log "Cannot call method 'join' of
  undefined" on modems without those band lists (since 1.4.0).

### Known issues
- **Rare crash when the GNSS map first loads tiles.** About once in 40 loads of the GNSS
  page on one test machine, OpenSSL 3.6.4 (Arch `openssl 3.6.4-1`) segfaulted while Qt read
  the system CA certificates for the first HTTPS tile request (`OSSL_DECODER_CTX_new_for_pkey`,
  a garbage pointer in the decoder lookup). The tile code is unchanged since 0.1, so 1.x is
  affected the same way. An AddressSanitizer build of qmodem showed no memory errors. A
  similar crash in the same decoder path of the same package is reported upstream
  ([openssl/openssl#33002](https://github.com/openssl/openssl/issues/33002)). Restart
  qmodem if it happens; an OpenSSL update is expected to fix it.

### Known SDK limitations (0.7.0)
- The XML output removes every space from ASN.1 values (`kdm_asn1_encode_xml` without pretty
  print), so `listProfiles` shows "SimNetIoT" for "SimNet IoT". qmodem reads names with its own
  ES10 decoder.

## [1.5.2] — 2026-10-06

### Fixed
- **EG91-E: GNSS hidden again.** 1.5.1 turned GNSS back on, but an EG91-E with a GNSS antenna
  connected and the engine running for 90 seconds, and outdoors in the GUI, reported no
  satellites: its NMEA port streams only empty `$GPVTG`/`$GPRMC`/`$GPGSA`/`$GPGGA` sentences,
  never `$GPGSV`. The datasheet (V2.8) lists no GNSS, GNSS antenna or GNSS driver for the -E
  (the -EX, -AUX and -JP have them), and the shared firmware answers `AT+QGPS` regardless. The
  profile setting `noGnssRevision` (`^EG91E(?!X)`) is bundled again, so the GNSS page, the
  Overview card and the NMEA port are off on the -E and stay on for the other variants. Set
  `"noGnssRevision": ""` in a profile override to turn the rule off for a unit that has a
  receiver. See [docs/EG91.md](docs/EG91.md).

## [1.5.1] — 2026-10-06

### Fixed
- **EG91-E: GNSS is available again.** 1.5.0 hid the GNSS page and kept the NMEA port closed
  on the -E, following the datasheet table, which lists no GNSS for that variant; the module
  in use has it. The bundled profile no longer sets `noGnssRevision` (the setting stays, for a
  variant without a receiver), and the quick commands include `AT+QGPS?` and `AT+QGPSLOC=2`
  again. A position fix on the EG91 has not been verified yet.
- `qmodem-sim --model eg91` runs the GNSS engine and the NMEA port like the EC25.

## [1.5.0] — 2026-10-06

Quectel EG91 support. Validated on an EG91-E, firmware `EG91EFBR06A06M4G`; the module was on
WCDMA and then LTE B3 during the session, so both are live-tested.
See [docs/EG91.md](docs/EG91.md).

### Added
- **Quectel EG91** (USB `2c7c:0191`) with its own profile on the EC25 driver: same port layout
  (NMEA if01, AT if02), the EG91-E LTE bands (B1/3/7/8/20/28), quick commands and library
  support marks from what the module answered. The udev rule and `qmodem-setup` cover it;
  **Setup → Update rule** installs it.
- **No GNSS on the EG91-E.** The firmware answers `AT+QGPS` but the datasheet lists no
  receiver, so the GNSS controls are hidden on that variant. The profile setting
  `noGnssRevision` (a regular expression on the `ATI` revision, `^EG91E(?!X)` bundled) decides
  per variant; the EG91-EX/-NA/-JP… keep GNSS.
- **3G and 2G on the Overview and Radio pages.** On WCDMA the signal card, status strip,
  history charts and serving cell show RSCP, Ec/Io, PSC, UARFCN, LAC and RAC instead of dashes
  or LTE labels, and Registration follows the packet domain in use.
- `qmodem-sim --model eg91` replays answers recorded on the module; `tst_eg91` runs the driver
  against the same recording. The module shows up as "Android" in the USB strings, so the
  Setup page names it from its profile.

### Fixed
- **WCDMA signal readings:** `AT+QCSQ` on WCDMA was parsed as RSSI/Ec/Io with the RSCP taken
  for Ec/Io, and the EG91 reports the RSSI without its sign. RSSI, RSCP and Ec/Io are now read
  correctly.
- **WCDMA neighbour cells** measured while camped on WCDMA use a different line layout from the
  LTE-camped one and were read as garbage (PSC −75, RSCP 0.3 dBm). Both layouts are handled;
  the "not measured" value −32768 is dropped.
- The Radio page's serving cell showed "eNB undefined, sector undefined" for a 3G cell.

## [1.4.4] — 2026-10-06

### Fixed
- **Data connection failed after swapping modems** ("No suitable device found for this
  connection … mismatching interface name"). qmodem created profiles bound to the NetworkManager
  device name of the modem attached at that moment (`cdc-wdm0` on the EC25, `ttyACM0` on the
  ELS61), so a profile made with one modem was refused with another. New profiles now match any
  modem (`ifname "*"`). The connect row shows a warning when the selected profile is bound to
  another device, with **Use with any modem** to clear the binding. Connect itself is unchanged
  since 1.1.1; this was the profile, not a regression.

## [1.4.3] — 2026-10-05

Cinterion ELS61-E R2: module-side ping and DNS did not work, and the Diagnostics card did not
fit its column. Verified on the module, firmware 02.000.

### Fixed
- **Ping and DNS** failed with `invalid index`: they ran on internet profile 1, and a fresh
  module has no profile at all. qmodem now reads `AT^SICS?`, runs on the configured profile,
  and says so when there is none instead of sending the command.
- **Ping to an IP address** failed even with a profile (`resolve host name failure`): the module
  looks up a quoted address as a host name. The address is no longer quoted.
- **Data page → Cinterion internet profiles → Module profile:** *Set up profile* defines the
  profile (`AT^SICS=0,conType,GPRS0` + the APN, pre-filled from your NetworkManager profile
  because the network-assigned default bearer name does not work), *Change APN* and *Remove*
  (`conType,none`). Writes ask for confirmation and respect read-only mode. The profile is
  volatile; the module refuses changes for a few seconds after a ping.
- A failed ping showed "4 sent, 0 received, 4 lost · min undefined / avg undefined /
  max undefined" and hid the error. It now shows the error, and min/avg/max only when measured.
- **Diagnostics layout:** the long result line could not wrap and pushed the card content past
  its border. Results wrap inside the card.
- The AT field parser kept the space before a quoted value after a comma (`"Ping", 1, 0,
  "8.8.8.8"` read as " 8.8.8.8").

### Library and tests
- `AT^SICS?`, `AT^SICS=…conType`, `AT^SICS=…apn`, `AT^SISX=Ping` and `HostByName` entries use
  profile 0 and are marked verified; ping documents the unquoted address.
- `qmodem-sim --model els61` models the profiles like the module (unconfigured at start,
  `invalid index`, quoted-IP failure, connection lifetime). Tests cover the whole flow, the
  recorded answers, and the real-module spacing.

## [1.4.2] — 2026-10-05

### Cinterion ELS61-E R2
- **Macros** on the Terminal page, missing in 1.4.1 (the macro card was empty): Full status,
  Serving and neighbour cells, Radio configuration, SIM status and Data contexts. Every
  command in them was run on the module; there is no GNSS macro (no receiver) and no
  `AT+CPINR` (the firmware rejects it).
- Library: `AT^SPIC` entry (PIN/PUK attempts), `AT+CPINR` marked unsupported on the ELS61,
  the commands used by the macros marked verified, and `AT+CGCONTRDP` without a CID is
  recognised (it was treated as an unknown command).

### Tests
- Every modem profile must have macros; macros may only contain known read-only commands;
  the ELS61 macros are checked for GNSS/`AT+CPINR` and run end to end against the simulator.

## [1.4.1] — 2026-10-05

Maintenance release: review of the 1.2–1.4 modem additions, first live validation of the
Cinterion ELS61-E R2 in qmodem, and a consistent UI across modems.

### Cinterion ELS61-E R2 (validated on hardware, firmware 02.000)
- **eUICC read-out returned nothing.** The module answers STORE DATA with a bare `9000` and
  keeps the response for GET RESPONSE instead of reporting `61xx`; qmodem now fetches it. EID,
  profiles and EuiccInfo2 read on the attached card. Left-over `AT+CCHO` sessions (ids such as
  257) are closed after a crash; only MANAGE CHANNEL numbers are limited to 19.
- **Not recognised behind a port override:** the profile expected `ELS61-E-R2`, the real `ATI`
  answer is `ELS61-E R2`.
- PIN/PUK counters from `AT^SPIC` (`AT+CPINR` is not supported); module temperature after
  `AT^SCTM=0,1` at connection; USB service set read from the single-field `^SSRVSET` answer.
- Serving and neighbour cells carry downlink/uplink frequency and band; LTE neighbours on the
  serving EARFCN are "intra"; 3G uses the shared `WCDMA` / `ecno` keys.
- `qmodem-sim --model els61` replays answers recorded on the module (identifiers replaced),
  including the eUICC quirk; parser, driver and end-to-end session tests use it.

### UI consistency
- Modems without GNSS (ELS61): no GNSS status, footer entry or Overview card; the GNSS page
  explains instead of showing an empty map. SINR is hidden where the modem reports none.
- The Setup note card is titled for the connected modem (it read "Thingy:91 X firmware" for
  every modem); port-rule wording is no longer Thingy-specific.
- Cards added in 1.2–1.4 have icons like the others; PSM, eDRX and CID 0 activation ask for
  confirmation and respect read-only mode like every other write.
- Nordic eDRX shows a decoded line instead of the raw `+CEDRXRDP` answer; the footer no
  longer reads "GNSS GNSS …"; Overview shows the firmware when there is no revision and the
  band as "LTE B3" / "LTE-M B20" on every modem.
- Device page lists only the ports the modem has; "ECM (module Linux)" only for the WP76.
- Traffic follows NetworkManager's active interface while connected.

### Fixed (Nordic, CMUX, AT engine)
- An unresponsive modem (ATI and AT+CGMM time out) was reported "ready" and polled; it is
  now "unresponsive" and discovery retries. A failed CMUX link recovery closes the port.
- A modem that stops answering with its port open (reset into plain AT under CMUX, firmware
  hang) is reconnected after five timeouts in a row.
- After a CMUX failure the port stays on plain AT until an explicit Reconnect, instead of
  cycling through failed handshakes.
- Nordic: one chart point per signal poll (was three); `+CEDRXS?` read form parsed; ping
  completes once every reply arrived even without an "average" line; GNSS position
  notifications no longer overwrite the NMEA fix every second.
- CMUX: "no PPP channel" no longer aliases the control channel; the PPP pseudo-terminal is
  not read while the modem pauses the channel (the buffer limit tore the link down);
  closing during CMUX verification is not reported as a lost port; the engine destructor no
  longer calls back into its owner or spins an event loop.

## [1.4.0] — 2026-10-05

### Added
- Cinterion ELS61-E R2 / Zoom 4625 (`1e2d:005b`) profile and driver: SIM/eUICC APDU
  transport, GSM/UMTS/LTE serving and neighbor cells, RAT and LTE-band controls, PDP and
  embedded bearer state, module-side ping/DNS, supply voltage, and thermal status.
- Reserve USB interface 02 for qmodem while leaving the primary AT interface and ECM data
  interfaces available to ModemManager and NetworkManager.
- Add Cinterion AT command entries and a device guide covering CMUX, USB ownership, data
  paths, firmware scope and validation limits.

### Verified
- Automated tests cover the Cinterion USB profile/discovery, normalized radio and health
  parsers, band/RAT actions, SIM parsing and command-library filtering.
- The attached modem's USB identity was observed and ModemManager reported ELS61-E R2,
  firmware 02.000. Direct qmodem polling remains to be tested in the UI because
  ModemManager owned the AT ports during integration.

### Limits
- GNSS is not offered: the ELS61-E R2 hardware/AT documentation does not specify a GNSS
  receiver. CMUX is documented but not activated by qmodem because separate USB AT and ECM
  interfaces are already available.

## [1.3.1] — 2026-10-05

### Fixed
- Nordic eUICC reading now opens a logical channel with `AT+CSIM` MANAGE CHANNEL.
  The Thingy:91 X Serial Modem interface returns `ERROR` for `AT+CCHO`, even though
  the same card's ISD-R and EID are accessible through `AT+CSIM`.

### Added
- Supply a Serial Modem 1.0.1 patch and configuration to forward genuine NMEA
  sentences, including satellite messages, through the existing AT/CMUX channel.
  The upstream GNSS build only exposed position notifications after a fix.
- Forward genuine pre-fix NMEA and satellite data over CMUX while AT commands remain
  active. qmodem routes the firmware's NMEA output on the existing channel.

### Verified
- The Nordic eUICC fix reads the EID and two profiles from the same card through the
  Thingy:91 X Serial Modem interface.
- The NMEA firmware patch delivered 80 checksum-valid sentences in a 16-second
  hardware capture while AT commands remained active.

## [1.3.0] — 2026-10-04

### Added
- Native Nordic CMUX host transport: automatic firmware probing and channel setup,
  127-byte AT/GNSS framing, control and flow-control handling, retries, CRC checks,
  crash recovery, and return to plain AT on shutdown/reconnect.
- Separate PPP virtual serial port on CMUX data channel, exposed on the Data page;
  live transport status, a settings opt-out, and `qmodemctl --cmux`.

### Fixed
- Nordic cold boot now reports the SIM as powered off, offers SIM activation without
  LTE attachment, follows UICC initialization notifications and refreshes SIM identity
  after radio changes. Failed initialization clears stale card data.
- GNSS reports ACQUIRING while the receiver runs without a position fix, including
  Nordic firmware that sends PVT only after acquisition. Nordic functionality labels
  now describe GNSS and SIM activation modes. Suspended Nordic GNSS sessions are
  reported as off and resumed without issuing a duplicate start command.

### Tests
- Nordic cold boot, read-only SIM activation, GNSS acquisition without PVT, UICC
  activation without LTE attachment, GNSS resume/cold start after disabling the service,
  and SIM refresh after power-off/full functionality.
- CMUX wire vectors, fragmentation, corrupted frames, binary PPP routing, flow control,
  opening retries, rejected channels, retained-link recovery and graceful shutdown.
  Nordic Serial Modem simulator sessions now exercise automatic CMUX transport.

## [1.2.0] — 2026-10-04

### Added
- Nordic nRF9151 / Thingy:91 X profile and driver: CDC ACM discovery, cellular/SIM/eUICC
  status, LTE-M/NB-IoT preferences, runtime bands with board limits and failure recovery,
  PSM/eDRX, contexts, connectivity statistics, temperature and voltage.
- Legacy SLM and Serial Modem capability probes, GNSS on the shared AT port (both command
  dialects), TTFF/map/GPX, ping/DNS, 89 Nordic library entries, simulator variants and firmware
  setup guidance. USB discovery and native read-only telemetry checked on the connected
  Thingy:91 X; writes and application extensions tested with simulators.
- Reproducible Thingy:91 X Serial Modem 1.0.1 GNSS/CMUX/PPP configuration and USB update
  instructions. Board updated to modem firmware 2.0.4; CMUX AT transport and GNSS
  start/status/stop validated on hardware, with no position fix in the brief test.

### Fixed
- AT parsing of Nordic `%`/`#` prefixes, CRLF termination for legacy SLM, ATI/ATE0 fallback,
  and asynchronous results arriving before OK with the same prefix as the command.
- Queue cancellation callbacks could invalidate the pending queue during shutdown.
- Session tests shared Qt's test settings path when running in parallel.

### Tests
- Nordic parser/driver/session/CLI coverage, radio restoration after failed writes, shared-port
  GNSS routing and reentrant queue cancellation; EC25/WP76 regressions retained.

## [1.1.1] — 2026-10-03

### Fixed
- **WP76xx GNSS:** no NMEA data. The Sierra NMEA port (`ttyUSB1`) stays silent until
  `$GPS_START` is written to it, even with a GNSS session running. qmodem now sends the
  profile's `nmeaStart` line when it opens the NMEA port and when it starts the engine; the
  WP76 profile sets `$GPS_START`. Validated on the WP7607 with ModemManager on QMI only.
- NMEA lines with leading control bytes (the NUL that Sierra's module-side NMEA pipe puts
  before every sentence) are no longer dropped, on live ports and in replays.

### Tests
- The WP76 simulator's NMEA port is silent until `$GPS_START`, like the module, and the WP76
  session test reads GNSS through it.

## [1.1.0] — 2026-10-03

Several modems, with recognition and per-modem customisation. Adds the Sierra Wireless WP76xx,
validated on a WP7607 (`SWI9X07Y_02.37.06.05`, Legato 21.05) on a mangOH board.

**Upgrading:** open **Setup** and use **Update rule** (or
`sudo /usr/lib/qmodem/qmodem-setup install-rule`) so ModemManager also leaves the WP76's AT and
NMEA ports to qmodem. A rule installed by hand with 1.0 lives in `/etc` and hides the packaged
one; the helper removes it. With the rule, ModemManager drives the WP76 over QMI only. If its
data connection stops working, run `qmodem-setup remove-rule` and report it.

### Modem profiles and drivers
- **Modem profiles** (`data/modems/*.json`): USB ids, an ATI model pattern, the interface number
  of each port, the command sets, default quick commands and driver settings. Files in
  `~/.config/qmodem/modems/` override a bundled profile key by key or add a modem that reuses a
  driver. See `docs/MODEMS.md`.
- **Recognition:** a forced profile (Device page or `--profile`), then the USB id (ATI breaks
  ties), then the ATI model (port overrides, simulator), then a generic 3GPP fallback. Discovery
  maps interfaces to ports from the profile.
- **Drivers** fill a normalized state model, so pages work across modems: `quectel-ec25` (the
  1.0 behaviour), `sierra-wp76` and `generic`. Each declares its capabilities and the commands
  of each action; unsupported actions are refused with a message instead of being sent.

### Sierra Wireless WP76xx
- `AT!ENTERCND` at connection (password from the profile setting `cndPassword`).
- Serving cell and signal from `AT!GSTATUS?` (RSRP per antenna, Tx power, EMM/RRC/PS state) and
  `AT!LTEINFO?` (LTE intra/inter-frequency and WCDMA neighbours), RAT selection with the modes the
  module lists (`AT!SELRAT`), band presets (`AT!BAND`) with revert, temperature and voltage with
  their states, carrier PRI, SKU, hardware revision, USB composition, the ECM link to the
  module's Linux.
- SIM: PIN/PUK retries (`AT+CPINR`) and the EID straight from `AT+CCID`.
- **eUICC over `AT+CSIM`** (the WP76 has no `AT+CCHO`/`AT+CGLA`): MANAGE CHANNEL, SELECT of the
  ISD-R, channel number in the class byte, and only the channel the card returned is closed.
- GNSS: session control (`AT!GPSTRACK`, `AT!GPSEND`, cold start with `AT!GPSCLRASSIST`), session
  and last fix status, NMEA and XTRA settings, auto start.

### Interface
- Pages follow the modem's capabilities: band mask editor or preset picker, access technology
  from the modem's modes, Quectel-only controls (scan order, roaming, service domain, cell lock,
  URC port, module ping/DNS/NTP, counters) hidden on other modems, a GNSS engine card per driver.
- **Device → Modem profile:** profile, how the modem was recognised, driver, source, eUICC
  method; force a profile or reload the profile files.
- **Commands:** entries carry a command set (`vendor`) and a status per modem (`support`). The
  library shows the connected modem's sets, with a switch to show all. 30 new entries (Sierra
  `!` commands, `AT+CPINR`, `AT+CCID`, `AT+CSCA?`) and Sierra and generic macros.
- **Quick commands per modem**, starting from the profile's defaults. The 1.0 list is migrated
  to the EC25.
- Setup checks that the installed udev rule lists the connected modem (**Update rule**).

### System
- `78-qmodem.rules` also hands the WP76's NMEA (if02) and AT (if03) ports to qmodem.
  ModemManager runs the WP76 over QMI. `qmodem-setup install-rule` removes an outdated copy in
  `/etc` that would shadow a newer packaged rule.
- `qmodemctl profiles`, `--profile`, and a driver-based `status` for every modem.
- `qmodem-sim --model wp76`: a WP7607 replayed from recorded answers (`tools/sim/wp76.at`), with
  live signal, band/RAT changes, GNSS session and eUICC channels.

### Fixed
- An explicit refresh while the same poll group was in flight was dropped, so a value written by
  an action (bands, RAT mode) could show the old value until the next restart. The group now
  runs once more.
- `+CEREG` with the RAC field (`"tac","rac","ci"`) and unquoted `+CGPADDR` addresses are parsed;
  zero addresses are no longer listed.
- Change signals are emitted only when a value changes; event logging (registration, cell,
  technology, SIM, PDP contexts) works for every modem.

### Tests
- `tst_sierra` (parsers, driver state from the transcript, actions, profile resolution, user
  overrides, CSIM helpers), a WP76 end-to-end session, per-modem quick commands and their
  migration, WP76 and unknown-device discovery, the udev rule against the profiles and the
  helper. Real cell identifiers in fixtures replaced by test values.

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

[2.2.0]: https://github.com/lbonvarl/qmodem/releases/tag/v2.2.0
[2.1.0]: https://github.com/lbonvarl/qmodem/releases/tag/v2.1.0
[2.0.0]: https://github.com/lbonvarl/qmodem/releases/tag/v2.0.0
[1.5.2]: https://github.com/lbonvarl/qmodem/releases/tag/v1.5.2
[1.5.1]: https://github.com/lbonvarl/qmodem/releases/tag/v1.5.1
[1.5.0]: https://github.com/lbonvarl/qmodem/releases/tag/v1.5.0
[1.4.4]: https://github.com/lbonvarl/qmodem/releases/tag/v1.4.4
[1.4.3]: https://github.com/lbonvarl/qmodem/releases/tag/v1.4.3
[1.4.2]: https://github.com/lbonvarl/qmodem/releases/tag/v1.4.2
[1.4.1]: https://github.com/lbonvarl/qmodem/releases/tag/v1.4.1
[1.4.0]: https://github.com/lbonvarl/qmodem/releases/tag/v1.4.0
[1.3.1]: https://github.com/lbonvarl/qmodem/releases/tag/v1.3.1
[1.2.0]: https://github.com/lbonvarl/qmodem/releases/tag/v1.2.0
[1.1.1]: https://github.com/lbonvarl/qmodem/releases/tag/v1.1.1
[1.1.0]: https://github.com/lbonvarl/qmodem/releases/tag/v1.1.0
[1.0.0]: https://github.com/lbonvarl/qmodem/releases/tag/v1.0.0
