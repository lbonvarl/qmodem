# Windows 11 port: plan

Status: a plan, written 2026-11-16 from reading the code. Phase 1 (it compiles) is done on
the `windows-port` branch, see [Phase 1 status](#phase-1-status). Sizes marked "estimate" are
not measured on Windows.

## Decision

- **Framework:** stay on Qt 6 / QML. The core (16,000 lines) is written on Qt types and the UI
  is 6,200 lines of QML, so any other framework is a rewrite and a second app to maintain
  ([comparison](#other-frameworks)).
- **Target:** Windows 11, x64 only. Windows 11 on ARM runs x64 programs under emulation.
- **Download:** 12 to 20 MB (estimate), see [size budget](#packaging-and-size-budget). The
  Kigen tools are not bundled, as on Linux.
- **First version:** the macOS feature set plus eSIM profile changes, which macOS lacks. The
  Linux-only parts (host data connection, notifications, Omarchy themes) stay out.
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
| Simulator and tests (`serial/Pty`, `tools/sim`, 5 test suites) | PTYs | Named pipes, opened by the same Win32 backend; a "virtual port pair" helper for the tests |
| CMUX PPP port (`serial/Cmux`) | A PTY for `pppd` | Not available; the AT and GNSS channels are unaffected (the phase 1 stub still fails the whole link, see below) |
| Signals (`util/Signals`) | `sigaction`, `socketpair` | Console control handler |
| `qmodemctl` hidden input | termios | `SetConsoleMode` |
| Setup checks (`system/SystemStatus`) | `uucp` group, polkit helper | Not needed; hidden as on macOS |
| Host data (`system/ModemManagerClient`, `NetworkManagerClient`) | D-Bus | Hidden as on macOS |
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
| `serial/SerialPort.cpp` | `open()` fails: "serial ports are not supported on Windows yet" | Phase 2 |
| `serial/Cmux.cpp` | No PTY: a layout with a PPP channel (two channels or more, the Nordic one) fails to connect, "The CMUX PPP serial port is not supported on Windows yet". It should leave the PPP channel out instead, as the table above plans | Phase 2 |
| `system/SystemStatus.cpp` | User from `USERNAME`, never in `uucp`; `canAccess()` is always false | Phase 2 (`canAccess`) |
| `device/Discovery.cpp` | Not stubbed: it reads `/sys/bus/usb/devices`, which does not exist, so it finds nothing | Phase 3 |
| `serial/Pty.cpp` | `openRawPty()` fails with `ENOSYS` | Phase 4 |
| `util/Signals.cpp` | `quitOnSignals()` does nothing: Ctrl+C ends the process without the shutdown | Phase 5 |
| `cli/main.cpp` (`EchoOff`) | Does nothing: a confirmation code typed at the prompt is echoed | Phase 5 |
| `esim/ApduBridge.cpp` (`checkPeer`) | Fails closed, as on macOS: "the peer check is not supported on Windows yet" | Phase 5 |

**Left out of the Windows build until phase 4** (`if(NOT WIN32)` in `CMakeLists.txt` and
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

## Packaging and size budget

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

- Host data connection. Windows has its own mobile broadband stack; an equivalent of the
  NetworkManager page would be a separate feature.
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
