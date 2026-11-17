# Windows 11 port: plan

Status: a plan, written 2026-11-16 from reading the code. All seven phases are done on the
`windows-port` branch, tested locally; CI and the release asset are left
([Phase 7 status](#phase-7-status)). The user guide is [WINDOWS.md](WINDOWS.md). See also
[Phase 1 status](#phase-1-status), [Phase 2](#phase-2-status), [Phase 3](#phase-3-status),
[Phase 4](#phase-4-status), [Phase 5](#phase-5-status), [Phase 6](#phase-6-status) and
[Host data on Windows](#host-data-on-windows). Sizes marked "estimate" are not measured on
Windows.

## Decision

- **Framework:** stay on Qt 6 / QML. The core (16,000 lines) is written on Qt types and the UI
  is 6,200 lines of QML, so any other framework is a rewrite and a second app to maintain
  ([comparison](#other-frameworks)).
- **Target:** Windows 11, x64 only. Windows 11 on ARM runs x64 programs under emulation.
- **Download:** 12 to 20 MB (estimate), see [size budget](#packaging-and-size-budget). The
  Kigen tools are not bundled, as on Linux.
- **First version:** the macOS feature set plus eSIM profile changes, which macOS lacks. The
  Linux-only parts (notifications, Omarchy themes) stay out. The host data connection was
  added after phase 6, through Windows' own mobile broadband service.
- **Decided on 2026-11-16:** eSIM is in scope (the Kigen SDK has a Windows build with `lpa.exe`
  and `ipa.exe`); no code signing; the Thingy:91 X is the first modem to validate; development
  is on the `windows-port` branch.

## What the code needs

The macOS port already separated the Linux-only parts, so the POSIX-only code is small and
concentrated:

| Area | Today | Windows work |
|---|---|---|
| Serial port (`serial/SerialPort`, 118 lines) | termios, `QSocketNotifier` | Win32 backend: `CreateFileW` on `\\.\COMn`, overlapped I/O, best-effort `SetCommState`, loss on unplug |
| Discovery (`device/Discovery`, 386 lines) | sysfs on Linux, I/O Registry on macOS | SetupAPI: COM ports with USB ids, serial number and interface number (`MI_xx`), mapped to profiles as today |
| Port list hot-plug (`device/SerialPorts`) | Watches `/dev` | Device-change notification, or a poll |
| Simulator and tests (`serial/Pty`, `tools/sim`, 5 test suites) | PTYs | Named pipes, opened by the same Win32 backend; a "virtual port pair" helper for the tests (done in phase 4: `serial/PipePort`) |
| CMUX PPP port (`serial/Cmux`) | A PTY for `pppd` | Not available; the AT and GNSS channels are unaffected (done in phase 2: no PPP channel is opened) |
| Signals (`util/Signals`) | `sigaction`, `socketpair` | Console control handler |
| `qmodemctl` hidden input | termios | `SetConsoleMode` |
| Setup checks (`system/SystemStatus`) | `uucp` group, polkit helper | Not needed; hidden as on macOS |
| Host data (`system/ModemManagerClient`, `NetworkManagerClient`) | D-Bus | Hidden as on macOS (since done through Windows' mobile broadband service, see [Host data on Windows](#host-data-on-windows)) |
| eSIM bridge peer check (`esim/ApduBridge`) | Linux `/proc` | The TCP table API (`GetExtendedTcpTable`) gives the client's process id; `lpa.exe` and `ipa.exe` are looked up like `lpa` and `ipa` |
| Paths, file permissions (`util/Paths`) | XDG, `0600` | `QStandardPaths` (state: `%LOCALAPPDATA%\State` with Qt 6.8); the user profile's ACLs replace the mode bits |
| Fonts (`Theme`) | fontconfig, Menlo on macOS | Cascadia Mono, then Consolas |
| Shaders, charts, map, QML | Qt | No change expected (Direct3D 11 through Qt) |

## Phases

Each phase ends with something that can be checked.

1. **It compiles.** A Windows job in CI (MSVC, Qt 6.8.3) and a build on the test PC. POSIX
   files move behind a platform split with Windows stubs. *Done when:* `qmodemctl --version`
   runs and the tests that need no port pass (parsers, library, TOML, redaction, eUICC helpers).
   The CI half needs no Windows machine.
2. **Serial port.** The Win32 backend. "Exclusive AT port" is hidden: a COM port is always
   exclusive on Windows. *Done when:* `qmodemctl --port COMn at AT+CGMM` answers on a real modem.
3. **Discovery and port picker.** *Done when:* `qmodemctl ports` lists the Thingy:91 X's ports
   with their roles, the GUI finds the modem unaided, and the picker follows plug and unplug.
4. **Simulator and tests.** The largest phase. *Done when:* `qmodem-sim` serves named pipes,
   the GUI runs against it, and the whole test suite passes on Windows in CI.
5. **Platform pieces and eSIM.** Signals, hidden input, paths, fonts, the bridge's peer check
   and the lookup of `lpa.exe` and `ipa.exe`. *Done when:* settings, terminal history, GPX
   tracks and the tile cache land under the user profile and survive a restart, and
   `qmodemctl esim` reads the EID through the Kigen SDK's Windows `lpa.exe`.
6. **Packaging.** `windeployqt`, pruning, zip, optional installer, a bundle smoke test with Qt
   hidden, and the Release workflow's fourth asset. *Done when:* the zip from CI runs on a
   Windows 11 machine without Qt or Visual Studio installed.
7. **Hardware pass and docs.** The checklist of `docs/MACOS.md` on Windows, per modem, and a
   `docs/WINDOWS.md`. *Done when:* the Thingy:91 X passes; the others are recorded as tested or
   not.

Phases 2 to 4 are most of the work.

## Phase 1 status

Done on 2026-11-16, on `windows-port`. The project configures, compiles and links with MSVC
and Qt 6.8.3 with no compiler warning at `/W4`, on a GitHub runner and on the test PC.
`.github/workflows/windows.yml` runs on pushes to `windows-port` only (and by hand): it builds,
runs `qmodemctl --version` and the 13 suites that need no port, and renders the settings page
offscreen (`windows-tests` artifact).

**Stubs.** Each sits behind `Q_OS_WIN` in the file it replaces, and fails or does nothing:

| File | On Windows now | Replaced in |
|---|---|---|
| `serial/SerialPort.cpp` | `open()` fails: "serial ports are not supported on Windows yet" | Phase 2 (done) |
| `serial/Cmux.cpp` | No PTY: a layout with a PPP channel (two channels or more, the Nordic one) fails to connect, "The CMUX PPP serial port is not supported on Windows yet". It should leave the PPP channel out instead, as the table above plans | Phase 2 (done) |
| `system/SystemStatus.cpp` | User from `USERNAME`, never in `uucp`; `canAccess()` is always false | Phase 2 (`canAccess`, done) |
| `device/Discovery.cpp` | Not stubbed: it reads `/sys/bus/usb/devices`, which does not exist, so it finds nothing | Phase 3 (done) |
| `serial/Pty.cpp` | `openRawPty()` fails with `ENOSYS` | Phase 4 (done: stays a stub, `serial/PipePort` takes its place) |
| `util/Signals.cpp` | `quitOnSignals()` does nothing: Ctrl+C ends the process without the shutdown | Phase 5 (done) |
| `cli/main.cpp` (`EchoOff`) | Does nothing: a confirmation code typed at the prompt is echoed | Phase 5 (done) |
| `esim/ApduBridge.cpp` (`checkPeer`) | Fails closed, as on macOS: "the peer check is not supported on Windows yet" | Phase 5 (done) |

**Left out of the Windows build until phase 4** (in the build since, except `tst_pty`; see
[Phase 4 status](#phase-4-status)) (`if(NOT WIN32)` in `CMakeLists.txt` and
`tests/CMakeLists.txt`): `tools/sim`, `tst_pty`, `tst_atengine`, `tst_cmux`, `tst_session`,
`tst_nordic` and `tst_screenshots`. **Skipped cases:** 23 in `tst_esim` (12 need the bridge's
peer check, 6 `qmodem-sim`, 5 the POSIX shell stand-ins for `lpa`), 6 in `tst_system` (the fake
sysfs trees) and `TstPaths::privateFiles` (POSIX modes).

What phase 1 found that the plan did not say:

- **Executables land in the build directory's root on Windows** (`build/qmodem.exe`, not
  `build/src/app/qmodem`): `qt_standard_project_setup` sets `CMAKE_RUNTIME_OUTPUT_DIRECTORY`
  there, since Windows has no RPATH. `tools/screenshots.sh` and `QMODEM_SIM_PATH` users must
  follow in phase 4.
- **The fake sysfs trees cannot exist on Windows:** interface directories are named
  `1-1.5:1.2`, and `:` is not allowed in a Windows file name. The SetupAPI discovery of phase 3
  needs its own way to feed tests.
- **State location:** Qt 6.8 puts `GenericStateLocation` in `%LOCALAPPDATA%\State`, and its
  test mode appends `/qttest` there (`.qttest` elsewhere).
- **Line endings:** `.gitattributes` keeps LF on Windows checkouts. The tests compare fixtures,
  the recorded transcripts and the udev rule byte for byte, and Git for Windows converts to
  CRLF by default.
- **Compiler:** `windows-latest` now has Visual Studio 18 (2026) Enterprise with MSVC 14.51
  and CMake 4.4; Qt's `msvc2022_64` build links with it. the test PC has Build Tools 2022
  17.14. MSVC needs `/utf-8`; C4702 (unreachable code) is turned off because the code
  generator reports it inside Qt's inline headers, where `/external:W0` does not reach.
- **Offscreen rendering** (screenshots, CI) draws every letter as a box unless
  `QT_QPA_FONTDIR` points at `C:\Windows\Fonts`: the offscreen platform reads a font
  directory, not Windows' font database. The windowed app should not need it (not checked).
- **the test PC** answers SSH now; it has Qt 6.8.3 `msvc2022_64` (qtbase, qtdeclarative,
  qtsvg, qtshadertools), Python 3.13 and Git for Windows, and builds the branch as CI does.

## Phase 2 status

Done on 2026-11-17, on `windows-port`, on the test PC with the Thingy:91 X
(`mfw_nrf91x1_2.0.4`, COM7 = interface 1, the AT port).

**What was done:**

- **`serial/SerialPort.cpp`:** a Win32 backend replaces the stub, behind the same header.
  - `COMn` opens as `\\.\COMn`; a path that starts with `\\` (a named pipe) opens as it is.
    The handle has no sharing and `FILE_FLAG_OVERLAPPED`.
  - One `ReadFile` is always in flight, and a `QWinEventNotifier` on its event wakes the owning
    thread. Bytes arrive through the event loop as with the POSIX `QSocketNotifier`, with no
    thread of its own. A failed read emits `lost()`. `close()` cancels the read and waits for it.
  - `write()` blocks until everything is written, as on POSIX. It gives up after one second
    without progress ("write timed out").
  - Comm settings are best effort and can fail without failing the open, so a named pipe opens
    too: 115200 8N1, no flow control, DTR and RTS raised, and `COMMTIMEOUTS` that return a read
    as soon as one byte is there.
- **`serial/Cmux.cpp`:** no PPP channel on Windows. The layout opens only the AT channel (GNSS
  shares it), and the modem's SABM for the PPP channel gets DM.
- **`system/SystemStatus.cpp`:** `canAccess()` is true when the device exists
  (`QueryDosDeviceW`). Any user may open a COM port, and opening one to find out would take it
  from its holder. Nothing calls `canAccess()` today.
- **Settings page:** "Exclusive AT port" is hidden on Windows, and the CMUX hint no longer
  mentions a PPP port there.
- **`tst_serialport`** (Windows only, in CI): the backend against a named pipe server. It
  covers the exchange, every byte value, 1 MiB inbound, the peer going away, a second opener, a
  stalled reader and `close()` inside `dataReceived`.

**Checked:**

- `qmodemctl --port COM7 at AT+CGMM` answers `nRF9151-LACA`. `AT+CGMI`, `AT+CGMR`, `AT+CFUN?`
  and `AT+CEREG?` answer too, and 20 open/query/close cycles in a row all succeeded (about
  120 ms each).
- With COM7 held by another process, `qmodemctl` fails with "port busy: another program has it
  open (Access is denied. (error 5))", which `ModemController` shows as port-busy.
- The GUI's session with the port given by hand (`qmodem --at COM7 --profile nordic-nrf9151`,
  offscreen) recognises the Thingy:91 X and polls it: identity, firmware, IMEI, temperature,
  supply voltage, and the radio and SIM states. CMUX was turned off in the settings for this
  run, because `AT#XCMUX` changes the modem's state. A 3-minute session stayed connected and
  polling throughout.
- All 14 suites pass on the test PC and in `windows.yml`, with no compiler warning.

**What the plan had wrong or did not say:**

- **A COM port held by another program fails with `ERROR_ACCESS_DENIED`**, which does not
  say "busy". The backend reports it as "port busy" so the controller's port-busy state still
  works.
- **Named pipes need no special case.** The plan's "virtual port pair" for phase 4 is a named
  pipe server: the backend opens the client end like a COM port, and the comm calls fail
  harmlessly.
- **This PC's `gh` token cannot change workflow files** (it lacks the `workflow` scope). The
  comment in `windows.yml` that says "phase 1" was left as it is: change it from the Mac.
- **qmllint on Windows** reports 224 warnings with this Qt installation, none from phase 2:
  unresolved QtGui and QtQuick types (`QColor`, `QQuickPaintedItem`). `windows.yml` does not
  lint, and the Linux job remains the lint gate.
- **`--screenshot` prints `QEventDispatcherWin32::wakeUp: Failed to post a message`** as the
  GUI exits, with or without a port. It looks harmless (exit code 0).
- The Settings page still shows Linux paths (`~/.config`, `~/.cache`), "Follow Omarchy" and a
  "monospace" font. Those are phase 5 items.

**What is left:**

- **CMUX on Windows was not tried on hardware in phase 2:** it switches the modem's link, and
  the brief asked for read-only use. It was tried in phase 3, with the user's agreement (see
  below). `tst_cmux` needs PTYs today and moves to named pipes in phase 4.
- **Port loss on unplug was not checked on hardware in phase 2.** It was checked in phase 3
  (see below). The error code Windows' USB serial driver returns is still not recorded:
  `lossReason()` maps the likely codes to "device closed" and shows any other with its number.

## Phase 3 status

Done on 2026-11-17, on `windows-port`, on the test PC. Tested locally only, with no push:
the GitHub Actions minutes are running low.

**What was done:**

- **`device/Discovery.cpp`:** the default root reads Windows' device tree, where Linux reads
  sysfs and macOS the I/O Registry. An explicit root still reads sysfs.
  - **Enumerating:** the COM ports of the Ports and Modem classes (SetupAPI, each port's
    `PortName`), each with its device nodes up through its parents (configuration manager:
    instance id, bus-reported description, location, driver).
  - **Mapping**, a pure function over those records: the nearest
    `USB\VID_xxxx&PID_xxxx\<instance>` node gives the USB ids, the product string and the
    location. Its instance is the serial number when Windows used it as one (upper-cased) and a
    generated id with `&` otherwise. The nearest `&MI_xx` gives the interface: Windows numbers
    interfaces as the profiles do (Linux's numbering), so no correction is needed, unlike macOS.
    A port with no USB device above it is left out.
  - `findByPort()` takes `COM7`, `com7` or `\\.\COM7`.
- **`device/SerialPorts.cpp`:** `CM_Register_Notification` on every device interface class
  starts the same 400 ms debounce as `/dev` does on Linux. It needs no window, so the core
  library keeps working without a GUI.
- **`tst_windiscovery`** (Windows only) feeds hand-built node chains: the Thingy:91 X's, taken
  from a real one with its serial replaced, an EC25 under Quectel's driver, an FTDI adapter and
  a motherboard port. It also reads this machine's tree as a smoke test.

**Checked:**

- `qmodemctl ports` lists COM7 (`at`, interface 1) and COM8 (`dm`, interface 4) of the
  Thingy:91 X, with its profile, product ("Thingy:91 X UART"), serial, driver (`usbser`) and
  location. COM1, on the motherboard, is left out. `qmodemctl at AT+CGMM` finds COM7 with no
  `--port`.
- The GUI with no `--at` finds the Thingy:91 X on COM7 and attaches over CMUX ("AT COM7 ·
  ready · CMUX"): the AT channel only, as phase 2 made it. Registration, serving cell, signal,
  SIM and GNSS fill in over the multiplexed channel. After the GUI exits, plain AT answers
  again.
- **Plug and unplug, checked at the PC by the user:** the Thingy:91 X's ports leave the picker
  when the cable is pulled and come back when it is plugged in again. The session loses the
  port and reconnects.
- All 15 suites pass on the test PC, with no compiler warning.

**What the plan had wrong or did not say:**

- **Windows does not keep the USB manufacturer string.** `DEVPKEY_Device_Manufacturer` is the
  driver's ("Microsoft" for `usbser`). Reading the device's own string would mean asking the hub
  for string descriptors (`IOCTL_USB_GET_DESCRIPTOR_FROM_NODE_CONNECTION`). The field is empty,
  and the picker shows the product string, as it does when the manufacturer is missing.
- **The serial number is upper-cased** in the instance id, which is where it is read from.
- **The Thingy:91 X reports the same string ("Thingy:91 X UART")** as its product and its
  interfaces' description.

**What is left:**

- **The text of the loss reason on unplug is not recorded:** it shows in the "AT port lost (…)"
  event.
- **`windows.yml` is disabled** (`gh workflow disable Windows`, 2026-11-17) while the GitHub
  Actions minutes are low, so it has not run on phase 3. Turn it back on with
  `gh workflow enable Windows`.

## Phase 4 status

Done on 2026-11-17, on `windows-port`, on the test PC. Tested locally only: `windows.yml` is
disabled, so CI has not run it.

**What was done:**

- **`serial/PipePort`** (Windows only): the server end of a virtual serial port, a named pipe
  `\\.\pipe\qmodem-<pid>-<n>` that `SerialPort` opens as it opens a COM port. It is where Linux
  and macOS use a PTY's master side.
  - It serves one client at a time; a second opener is told "busy".
  - When the client leaves, it listens again.
  - Output written while no client is connected is dropped, as opening a PTY flushes it.
  - At most 64 KiB is kept queued, as `qmodem-sim` keeps for a PTY.
  - It takes callbacks rather than signals, so neither `tools/sim` nor the tests need moc for it.
- **`qmodem-sim`** builds on Windows and serves its AT and NMEA ports on two pipes. It prints
  `AT=\\.\pipe\…` as on POSIX, with stdout in binary mode so readers splitting on `\n` get no
  `\r`. Its protocol code is unchanged.
- **Test suites now in the Windows build:**
  - `tst_atengine`, `tst_cmux` and the silent port in `tst_nordic` play the modem on a
    `PipePort`.
  - `tst_session`, `tst_nordic` and `tst_esim` start `qmodem-sim`.
  - `tst_session` freezes the simulator by suspending its threads, where POSIX sends `SIGSTOP`.
  - On Windows `tst_cmux` and `tst_nordic` check that no PPP channel is opened and that the
    modem's SABM for it gets DM.
  - `tst_serialport` gains two `PipePort` cases.
- **`tools/screenshots.sh`** runs under Git's bash. On Windows it takes the executables from the
  build directory's root, accepts a pipe path as the AT port and points `QT_QPA_FONTDIR` at
  `C:\Windows\Fonts`. `tst_screenshots` runs with Git's bash, never WSL's.

**Checked:**

- All 20 suites pass on the test PC, with no compiler warning. The simulator and virtual-port
  suites also passed two runs in a row.
- `qmodemctl --port \\.\pipe\qmodem-<pid>-1 at ATI` answers from the simulator, twice in a row
  (the pipe listens again between clients).
- The GUI against the simulator: `MODEL=ec25 PAGES="overview gnss" tools/screenshots.sh build`
  renders both pages. On the GNSS page, AT and NMEA arrive on their own pipes, with a 3D fix,
  the map and the sky view.

**What the plan had wrong or did not say:**

- **A pipe server needs a turn of its event loop to see a client leave** and listen again. A
  test that closes and reopens the same path at once, with the server in the same thread, must
  let it run first (`Peer::waitListening` in `tst_cmux`). Likewise a server's output is
  dropped until it has seen the client arrive (`FakeModem::connected` in `tst_atengine`). A
  PTY has neither gap.
- **`tst_esim`'s service cases needed a shell, not only the simulator:** they write POSIX
  shell stand-ins for `lpa`, and on Windows their `PATH` edit (`:`-separated) also hid Qt's
  DLLs from the simulator. They skip with the other stand-in cases.
- **On Windows `tools/screenshots.sh` uses the real settings file**
  (`%APPDATA%\qmodem\qmodem.ini`): QSettings ignores `XDG_CONFIG_HOME` there, so the
  documented clean-settings run is not available yet (phase 5, paths).
- A truncating `char(0x81)` cast in `tools/sim` warned under MSVC (C4310). It is now a
  character literal with the same value.

**Still skipped on Windows:**

- `tst_pty`: it tests PTYs themselves.
- 21 cases in `tst_esim`: 12 need the bridge's peer check (they run since phase 5), and 9 need
  the POSIX shell stand-ins for `lpa` and `ipa`.
- 6 cases in `tst_system`: the fake sysfs trees.
- `TstPaths::privateFiles` and `tst_session`'s file modes: POSIX modes, where Windows has ACLs.

**What is left:**

- `windows.yml` is disabled. Its Test step will need Git's bash, which the `windows-latest`
  image has, and Qt's `bin` directory on `PATH` for `qmodem-sim`, which `install-qt-action`
  sets. Neither is checked in CI yet.
- The stand-in `lpa`/`ipa` tools could become `.cmd` scripts or a small helper executable to
  run the 9 shell cases on Windows.

## Phase 5 status

Done on 2026-11-17, on `windows-port`, on the test PC. Tested locally only: `windows.yml` is
disabled.

**What was done:**

- **Ctrl+C (`util/Signals`):** a console control handler quits the event loop, as `SIGINT`
  does, so shutdown runs: eUICC channels are closed and a CMUX link returns to plain AT. It
  handles Ctrl+C, Ctrl+Break and closing the console. For a closed console it waits up to 4.5 s
  for the shutdown, because Windows ends the process when the handler returns.
- **Hidden input (`qmodemctl`):** `SetConsoleMode` without `ENABLE_ECHO_INPUT` while a
  confirmation code is typed, when standard input is a console.
- **Paths:** Qt already put everything under the user profile:

  | What | Where |
  |---|---|
  | Settings | `%APPDATA%\qmodem\qmodem.ini` |
  | State: history, tracks, eUICC channels, logs | `%LOCALAPPDATA%\State\qmodem` |
  | Tile cache | `%LOCALAPPDATA%\cache\qmodem\tiles` |
  | User profiles, commands, `theme.toml` | `%LOCALAPPDATA%\qmodem` |

  - The Settings page showed Linux paths: it now shows the real ones, written
    `%LOCALAPPDATA%\…` on Windows (`AppContext::displayPath`). On Windows it also drops the
    Omarchy sentence, and the theme combo's default reads "Default".
  - Both programs follow `XDG_CONFIG_HOME` for the settings file on Windows, as QSettings does
    elsewhere (`Paths::followConfigHome`), so screenshots and tools can run with clean
    settings.
- **Fonts:** without fontconfig, Windows tries JetBrainsMono Nerd Font, Cascadia Mono, then
  Consolas, and no longer runs `fc-match`.
- **eSIM:**
  - The bridge's peer check finds the process at the client's end of the connection in the
    TCP table (`GetExtendedTcpTable`). It requires the same user (the SIDs of the two
    processes' tokens) and, when one is set, the expected process.
  - `lpa.exe` and `ipa.exe` are found on `PATH`, next to qmodem, or in the folder `KIGEN_SDK`
    names. The "not installed" messages say so on Windows.
  - The NDXML decoder reads the SGP.32 EID from `ipa` 0.7.2, which prints it as `<data>`
    where 0.7.0 used the response message. It is not a Windows difference: any SDK 0.7.2 does
    this.
- **Tests:** `tst_esim`'s 12 bridge cases run on Windows. `tst_session` records a GNSS track
  and checks its GPX and NMEA files in the state directory, on every platform.

**Checked:**

- **On the Thingy:91 X:** `qmodemctl esim getEid` (with `KIGEN_SDK` set) read the EID through
  `lpa.exe` and the bridge. The modem answered plain AT afterwards.
- **Against the simulator:** `realLpa`, `realIpa` and `serviceRealLpa` pass with the Windows
  SDK on `PATH`, with the real `lpa.exe` and `ipa.exe` going through the bridge. Without the
  SDK they skip as before.
- **Ctrl+Break** (`build/check_ctrl_c.py`, not in the repository): `qmodemctl --cmux bridge`
  exits 0 within half a second, and the CMUX link is closed. A killed `qmodemctl`, the control
  run, leaves it up.
- **Under the user profile:** the settings file, terminal history and tile cache, written by
  earlier sessions, are back after restarts. `tst_session` writes GPX tracks to the state
  directory.
- **The Settings page** with `XDG_CONFIG_HOME` pointing at an empty folder: clean settings
  (read-only on), font Consolas, and the Windows paths.
- All 20 suites pass, with no compiler warning.

**Not checked:** the hidden confirmation code, which needs typing at a console, and closing the
console window while `qmodemctl` runs.

**Shared changes the other platforms see:**

- The Settings page takes the tile cache and `theme.toml` paths from the code. On Linux the
  text is the same as before; on macOS it now shows the real `~/Library/…` paths instead of the
  Linux ones.
- `Ndxml::decode` accepts the `ipa` 0.7.2 EID.
- The new GPX check in `tst_session`.

**Still skipped on Windows:** 9 `tst_esim` cases (the POSIX shell stand-ins), the 6 fake-sysfs
cases of `tst_system`, `TstPaths::privateFiles` and `tst_pty`.

## Phase 6 status

Done locally on 2026-11-17, on `windows-port`, on the test PC. CI and the Release workflow are
left: this PC's `gh` token cannot change workflow files, and `windows.yml` is disabled.

**What was done:**

- **`packaging/windows/make-zip.py <build> <out>`** (Python, no extra module), run in the MSVC
  environment with Qt's `bin` on `PATH` or `QT_ROOT_DIR` set. It writes `<out>/qmodem` and
  `<out>/qmodem-X.Y.Z-windows-x64.zip`:
  - `windeployqt` deploys `qmodem.exe`, `qmodemctl.exe` and `qmodem-sim.exe`, without
    translations, the software OpenGL renderer, the system D3D and DXC shader compilers, FFmpeg
    or the compiler runtime.
  - It adds the offscreen platform plugin, for `--screenshot`.
  - It copies the MSVC runtime DLLs the binaries import (`msvcp140*`, `vcruntime140*`) from
    Visual Studio's redist folder, next to the executables, so nothing has to be installed.
    With `--compiler-runtime`, windeployqt would add the 25 MB `vc_redist.x64.exe` instead.
  - It applies the QML rule of `packaging/macos/prune-bundle.py`, loaded from that file so the
    rule stays in one place. It adds the modules Qt imports by itself (`IMPLIED_MODULES`):
    windeployqt left out `QtQuick.Controls`, whose attached ToolTip the pages use. It removes
    `qmltooling`, the QML debugger plugins.
  - It drops Qt DLLs that nothing imports, reading the PE import tables. Every import left must
    be in the folder or in `System32`, and the MSVC runtime must be in the folder: a runner
    with Visual Studio has it in `System32`.
- **`packaging/windows/smoke-test.py <zip> <out>`:**
  - It unpacks the zip into a fresh folder and runs it with `PATH` reduced to Windows' own
    folders and Qt's variables removed: `qmodemctl --version`, the bundled `qmodem-sim`
    (nRF9151), `qmodemctl` against it, and the GUI rendering eight pages offscreen into `<out>`.
  - A bad exit, a missing capture, or a QML module or library that does not load fails it.
- **`qmodem.exe`** has an icon in Explorer (`packaging/windows/qmodem.ico`, written from the
  hicolor PNGs by `make-ico.py`, through `qmodem.rc`).
- **The console window:** the GUI stays a console program, so a terminal and `--screenshot`
  runs get its logs. Started from Explorer, it lets go of the console window it was given
  (`FreeConsole` when it is the console's only process).

**Measured:** 51 MB as windeployqt leaves it, 49 MB after pruning, **19.8 MB zipped**. The
plan's estimate was 12 to 20 MB; the Intel half of the macOS app is 48 MB and 19 MB. The zip
holds 11 QML modules: QML, QtQml, QtQml.Models, QtQml.WorkerScript, QtQuick, QtQuick.Controls,
its Basic style and impl modules, QtQuick.Layouts, QtQuick.Shapes and QtQuick.Templates.

**Checked:**

- The smoke test passes: version, simulator, CLI and all eight pages, with Qt and Visual Studio
  off `PATH`. The GNSS page loads map tiles over HTTPS, so the TLS plugin is in.
- The same test fails on a copy of the zip without `QtQuick.Layouts` ("module
  "QtQuick.Layouts" is not installed"), so it does catch a missing module.
- All 20 suites still pass.

**What the plan had wrong or did not say:**

- **windeployqt is more precise than macdeployqt:** it deploys only the styles in use.
  `QtQuick.Controls` itself is missing, though, because no page imports it by name.
- **`--compiler-runtime` ships the redistributable installer** in Qt 6.8, not the DLLs.
- **`opengl32sw.dll` is not part of this Qt installation** (aqt, `msvc2022_64`), so its size
  is not measured here. `--no-opengl-sw` keeps it out wherever it exists.

**Not checked:**

- **Another Windows 11 machine.** This PC has Visual Studio, and its `System32` has the MSVC
  runtime, so a run here cannot prove the app-local copies are enough. The import check does
  require them in the folder.
- **Starting from Explorer**, for the icon and the console window: this needs the PC's desktop.

**What is left:**

- **CI**, in `windows.yml` after the Test step. It needs a token with the `workflow` scope, and
  the workflow enabled again (`gh workflow enable Windows`):
  ```yaml
      - name: Package
        run: python packaging/windows/make-zip.py build dist
      - name: Package smoke test
        run: python packaging/windows/smoke-test.py dist/qmodem-*-windows-x64.zip dist/smoke
      - uses: actions/upload-artifact@<pinned sha> # as above
        with:
          name: qmodem-windows
          path: dist/qmodem-*-windows-x64.zip
  ```
  The MSVC environment step already exports `VCToolsRedistDir`, and `install-qt-action` sets
  `QT_ROOT_DIR`.
- **The Release workflow's fourth asset:** call that job from `release.yml`, then add the zip
  to the draft release and the download names to `README.md` and the release steps.
- **An Inno Setup installer** (smaller with LZMA, Start menu entry): optional, after the zip
  has run on another machine.

## Phase 7 status

Done on 2026-11-17, on the test PC, with the portable zip.

- **[WINDOWS.md](WINDOWS.md):** the user guide. It covers installing, drivers per modem, what
  differs from Linux, files, host data, eSIM, troubleshooting (dial-up included), the checklist
  results and building. The README points to it.
- **The Thingy:91 X passes the checklist of [MACOS.md](MACOS.md#hardware-test-checklist-nrf9151).**
  Items 1, 2, 3 and 7 pass as written. For items 4 and 5 (`+CFUN=41`, `+CFUN=1`) the state was
  checked but the actions were not exercised: the SIM and radio were already on, as on macOS.
  For item 6, the receiver runs and data arrives over the AT channel, without a fix indoors.
- **The EC25 is tested** (discovery, AT, GNSS with a fix, host data). The EG91, WP76xx and
  ELS61 are recorded as not tested on Windows.

**Found during the pass, not Windows-specific:** the nRF9151 session logs "Cell change" events
every few seconds for one unchanged cell, with fields alternately missing (EARFCN). That is
the shared Nordic event logic: worth a look on Linux.

**Left for the Windows version** (nothing ships before these):

- Turn `windows.yml` back on and add the package and smoke-test steps
  ([Phase 6](#phase-6-status)). This needs a token with the `workflow` scope.
- The Release workflow's fourth asset, and download names in `README.md` and the release steps.
- Optional: an Inno Setup installer, and the zip on a second Windows 11 machine without
  Visual Studio.
- ~~Optional: readable labels for Windows' provisioned profile names~~ Done on 2026-11-17:
  `!!##MBIMModemProvisionedContext<Type>Profile##<ICCID>` shows as "Modem · Internet" and a
  GUID name as "Windows · provisioned" (`WinMbn::profileLabel`). The name stays the key, and
  the form shows it read-only, since Windows would provision a renamed profile again.

## Host data on Windows

Added on 2026-11-17, at the user's request, after phase 6: the Data page's host connection on
Windows, with the EC25.

**What Windows already does.** With Quectel's driver the EC25 is a mobile broadband device.
The Quectel Wireless Ethernet Adapter (`qcusbwwan`) is the "Mobile" interface of Windows'
mobile broadband service (WwanSvc). That service plays ModemManager and NetworkManager:

- It holds the modem's data interface, its profiles (APN, credentials, auto-connect) and its
  radio switch.
- `netsh mbn` is its command-line tool.
- It never opens a COM port, so qmodem keeps the AT port (COM4), as with the port rule on Linux.

**What qmodem does with it.** `system/WinMbn` (Windows only) talks to the service through its
COM API (`mbnapi.h`, `mbnapi_uuid.lib`), not `netsh`, whose labels are translated with
Windows' language. On Windows, `NetworkManagerClient` and `ModemManagerClient` keep their
properties and signals and use it, so the Data page, Overview and footer work unchanged:

| qmodem | Windows |
|---|---|
| NetworkManager available | the service answers |
| WWAN enabled (radio switch) | software and hardware radio on; the switch sets the software radio |
| Modem device, IP interface | the interface's network adapter ("Mobile") |
| State (NetworkManager codes, 100 connected) | radio, ready state (SIM, PIN), activation and registration |
| IPv4, IPv6, gateway, DNS | the adapter's (`GetAdaptersAddresses`, matched by the interface GUID) |
| GSM profiles | the service's profiles for the current SIM. The name is the uuid; a rename is create and delete. New profiles use schema v1: `ConnectionMode` manual / auto / auto-home for autoconnect and home-only, and CHAP when there is a username |
| Connect, disconnect | `IMbnConnection`. The service answers at once: qmodem polls each second until activated or deactivated (90 s, 30 s) |
| ModemManager running, state, power, signal, conflicts | the service, the registration, the radio, the signal (0–31 as %), and no conflicts |
| Enable/Disable modem | the software radio |

Also:

- **Profile fields:** profiles for other SIMs (other eUICC profiles) are left out, as `netsh`
  leaves them out. Neither the profile XML (it holds the IMSI and ICCID) nor the password
  reaches QML.
- **`--no-system`** now turns this off on Windows as on Linux; it was always off outside
  Linux. The GUI starts without waiting for it: the service holds no COM port.
- **Wording:** the pages name "Mobile broadband" where Linux names NetworkManager and
  ModemManager (`Ui.networkManager`, `Ui.modemManager`). They hide the IP type and route
  metric, which Windows profiles do not have, and the "Start ModemManager" button.
- **`ERROR_BUSY` (170)** opening a COM port now reads as "port busy" too: Quectel's
  `qcusbser` returns it where `usbser` returns "access denied".

**Checked on the EC25** (EC25EFAR08A07M4G, registered roaming), read-only:

- `qmodemctl data` and the Data page show the service running, the radio on, device "Mobile",
  "disconnected", and the two profiles Windows has for the SIM. The page was rendered
  offscreen with `--at COM4` and clean settings.
- `tst_winmbn` covers the profile XML both ways (schema v1 and v4, escaping), the states, the
  signal scale, and a live query of the service.
- All 21 suites pass.

**Connecting, tried by the user:** Connect failed with `0x8007139F` ("not in the correct state",
`ERROR_INVALID_STATE`). Windows' roaming control for the interface is "Internet Always On: Home
carrier only" (`netsh mbn show dataroamcontrol`), its default, and the EC25 roams: an IoT SIM
roams everywhere. Windows refuses the link, and the API names no reason. qmodem now says so on
that error while roaming (`WinMbn::connectHint`). Allowing roaming is the user's choice, in
Settings > Network & internet > Cellular > Roaming options, or with
`netsh mbn set dataroamcontrol`. The mobile broadband API has no call for it. A connection with
roaming allowed, and creating, editing or deleting a profile, are not checked yet.

## Packaging and size budget

Measured in phase 6: 49 MB unpacked, 19.8 MB as a zip ([Phase 6 status](#phase-6-status)). The
estimate below was written before.

The Intel half of the 2.2.5 macOS app is the closest measurement available: 48 MB unpacked,
19 MB as a zip, 12 MB with LZMA. A Windows x64 build should land near it (estimate).

- `windeployqt --qmldir src/app/qml --no-translations --no-opengl-sw --no-system-d3d-compiler`,
  then the same rule as `packaging/macos/prune-bundle.py`: keep the QML modules the pages
  import, their plugins, and the DLLs those need. The QML half of that script is not
  macOS-specific.
- Leave out `opengl32sw.dll`, Qt's software OpenGL fallback: about 20 MB (from memory, to
  confirm), and Qt Quick uses Direct3D on Windows.
- Ship a **portable zip** first (`qmodem-X.Y.Z-windows-x64.zip`). An Inno Setup installer with
  LZMA is the smaller download and adds a Start menu entry; add it when the zip works.
- A static Qt build would go lower still (one executable, under 10 MB compressed, estimate),
  but CI would have to build Qt, and static linking has LGPL obligations. Not for the first
  version.

## Not in the first version

- ~~Host data connection.~~ Added on 2026-11-17 through Windows' own mobile broadband stack,
  see [Host data on Windows](#host-data-on-windows).
- Desktop notifications, Omarchy themes, the polkit helper, the udev rule.
- The PPP serial port over CMUX.
- Windows on ARM as a native build.

## To confirm on hardware

- The Thingy:91 X should appear as COM ports with Windows' built-in USB serial driver.
- The Quectel EC25/EG91 and Sierra WP76xx probably need their vendors' USB drivers before any
  COM port appears.
- Whether Windows' mobile broadband service holds a port qmodem wants.
- Nordic's own tools (nRF Connect, Cellular Monitor) run on Windows and open the same ports:
  **Disconnect** in the port picker is how the two share a modem.

## Decisions

| Question | Answer (2026-11-16) |
|---|---|
| eSIM on Windows | In scope: `lpa.exe` and `ipa.exe` are in the Kigen SDK's Windows build (`kigen_sdk_v0.7.2_261104_win`, x64) |
| Code signing | None. The build shows a SmartScreen warning on first run, like the un-notarized macOS app |
| First modem to validate | Thingy:91 X |
| Where the agent runs | Open. Phase 1 runs from the Mac against a Windows runner in CI; from phase 2 a shell on the test PC is needed |

## Other frameworks

| Option | Reuse | Download (estimate) | Notes |
|---|---|---|---|
| Qt 6 / QML | All of core and UI | 12 to 20 MB | One codebase for Linux, macOS and Windows |
| Tauri (Rust, WebView2) | None | 5 to 10 MB | Smallest, since Windows 11 ships WebView2; full rewrite |
| Flutter | None | 20 to 25 MB | Full rewrite |
| WinUI 3 / .NET | None | Not smaller than Qt | Native look, Windows only; full rewrite |
| Electron | None | 80 MB or more | Full rewrite |

Only Tauri is clearly smaller, and not by enough to rewrite the modem drivers, the map, the sky
plot and the charts. qmodem draws its own theme, so it does not need native controls to look
right on Windows.
