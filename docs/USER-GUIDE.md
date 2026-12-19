# qmodem user guide

qmodem 1.5 · Quectel EC25 (USB `2c7c:0125`), Sierra Wireless WP76xx (USB `1199:68c0`),
Nordic nRF9151 / Thingy:91 X (USB `1915:910a`), Cinterion ELS61-E R2 / Zoom 4625
(USB `1e2d:005b`), Quectel EG91 (USB `2c7c:0191`, same layout as the EC25), generic
3GPP modems · Linux, Qt 6. Modem support and profiles: [MODEMS.md](MODEMS.md).

- [1. Installation](#1-installation)
- [2. First-run setup](#2-first-run-setup)
- [3. The window](#3-the-window)
- [4. Pages](#4-pages)
- [5. Terminal and quick commands](#5-terminal-and-quick-commands)
- [6. Safety: read-only mode and confirmations](#6-safety-read-only-mode-and-confirmations)
- [7. Privacy: redaction mode](#7-privacy-redaction-mode)
- [8. Theming and Omarchy integration](#8-theming-and-omarchy-integration)
- [9. Command-line tools](#9-command-line-tools)
- [10. Files and settings](#10-files-and-settings)
- [11. Troubleshooting](#11-troubleshooting)

---

On Windows 11 x64, use the [Windows guide](WINDOWS.md) for USB serial drivers,
COM-port selection and platform limits.

## 1. Installation

### Arch / Omarchy package

```sh
git clone https://github.com/lbonvarl/qmodem.git
cd qmodem/packaging
makepkg -si          # use makepkg -sfiC to rebuild cleanly after an update
```

The package installs:

| Path | Content |
|---|---|
| `/usr/bin/qmodem` | the application |
| `/usr/bin/qmodemctl` | the command-line tool |
| `/usr/lib/qmodem/qmodem-setup` | privileged setup helper (run through `pkexec` or `sudo`) |
| `/usr/lib/udev/rules.d/78-qmodem.rules` | tells ModemManager to leave the AT and NMEA ports to qmodem |
| `/usr/share/applications/qmodem.desktop` | menu entry |
| `/usr/share/doc/qmodem/` | this documentation |
| `/usr/share/man/man1/qmodem.1`, `qmodemctl.1` | manual pages |

Runtime dependencies are Qt 6 (base, declarative, wayland) and polkit. ModemManager and
NetworkManager are optional but needed for the data connection. gpsd and kigen-sdk (eSIM profile changes) are optional.

### From source

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/src/app/qmodem
```

A source build doesn't install the udev rule. Install it from the Setup page, or with
`sudo packaging/qmodem-setup install-rule`.

---

## 2. First-run setup

Open the **Setup** page (`Ctrl+0`). Each line is a check with its fix:

| Check | Why | Fix |
|---|---|---|
| Modem detected | qmodem looks for a supported USB id in sysfs (`2c7c:0125`, `1199:68c0`, `1915:910a`, `1e2d:005b`, or a profile of yours) and shows which profile it uses | Check the cable or adapter and `lsusb`; see [MODEMS.md](MODEMS.md) |
| Serial port access | `/dev/ttyUSB*` are `root:uucp 0660` | **Add me to uucp**, then log out and back in |
| ModemManager running | Runs the data call for NetworkManager | **Enable and start** |
| Port rule | Without it ModemManager also uses the AT and NMEA ports and commands would interleave. The check also verifies that the installed rule lists the connected modem | **Install rule** or **Update rule** (restarts ModemManager) |
| No port conflict | Confirms ModemManager no longer uses qmodem's ports | Install the rule |
| NetworkManager and mobile radio | NetworkManager must run with WWAN enabled | **Enable WWAN** |
| Data profile | A NetworkManager gsm profile with your APN | **Open Data** |
| AT session | qmodem talks to its selected AT port (usually `ttyUSB2`; Cinterion uses secondary AT if02) | **Retry** |
| GNSS data | NMEA is arriving from the NMEA port (`ttyUSB1`) or gpsd, for profiles that support GNSS | **Open GNSS** |

Privileged fixes run `qmodem-setup` through `pkexec`, so Omarchy's polkit agent asks for your
password. Each failed check also shows the equivalent terminal command, with a copy button.

### How the ports are shared

Quectel EC25:

```
ttyUSB0 (if00)  DM / diagnostics        unused
ttyUSB1 (if01)  NMEA                    qmodem GNSS (or gpsd)
ttyUSB2 (if02)  AT                      qmodem AT engine (exclusive)
ttyUSB3 (if03)  AT / modem              ModemManager
cdc-wdm0 (if04) QMI + wwp… netdev       ModemManager → NetworkManager data call
```

Sierra Wireless WP76xx:

```
ttyUSB0 (if00)  DM / diagnostics        unused
ttyUSB1 (if02)  NMEA                    qmodem GNSS (or gpsd)
ttyUSB2 (if03)  AT                      qmodem AT engine (exclusive)
cdc-wdm0 (if08) QMI + wwp… netdev       ModemManager (QMI only) → NetworkManager data call
enp…i19 (if19)  ECM                     link to the module's Linux (192.168.2.2)
```

Cinterion ELS61-E R2 / Zoom 4625 (the observed USB composition):

```
ttyACM0 (if00)  primary AT              ModemManager
ttyACM1 (if02)  secondary AT            qmodem (after the updated udev rule is active)
ttyACM2/3/4     auxiliary ACM ports      ModemManager; one was labeled GPS by MM, not GNSS-tested
enx… (if0a/0c)  ECM                     ModemManager → NetworkManager host data
```

ModemManager and NetworkManager bring the data link up and configure IP, routes and DNS, with
no root needed at runtime. qmodem drives them for the connection and talks to the module
directly for everything else. If ModemManager still holds the AT port, qmodem stays on hold
rather than interleave with it, and shows a banner.

### Thingy:91 X

The main CDC UART requires an application exposing AT commands. qmodem sends CRLF,
which restored communication on the connected board. AT Client supports native
cellular commands; legacy SLM and Serial Modem add GNSS/network commands. A factory/cloud
application may expose fewer commands. The other CDC UART
carries binary traces, not NMEA. The Setup page explains the firmware requirement;
NetworkManager data controls are hidden because this board has no USB QMI/MBIM link.
GNSS fixes arrive on the AT port with compatible serial firmware. See
[NORDIC.md](NORDIC.md) for setup, supported features and validation status.

### Cinterion ELS61-E R2 / Zoom 4625

qmodem uses the secondary AT interface (USB if02, normally `/dev/ttyACM1`) and leaves the
primary AT interface plus both ECM links to ModemManager and NetworkManager. Use Setup →
**Install rule** or **Update rule** before first use. The profile offers GSM/UMTS/LTE
registration, serving and registered neighbor cells, SIM/eUICC inspection, RAT and LTE
band controls, PDP state, embedded-stack ping/DNS, supply voltage and thermal state. Host
data uses ECM; module-side ping/DNS uses its separate bearer profile. CMUX is supported by
the modem but qmodem leaves it disabled because the USB composition already has separate
AT and data channels. This variant has no documented GNSS receiver; see
[CINTERION.md](CINTERION.md), including the current hardware-validation status.

### Which modem qmodem uses

qmodem recognises the modem by its USB id, or by its `ATI` answer when you give ports by hand,
and loads the matching **modem profile**. The sidebar shows the modem's name. Pages show only
what that modem supports: for example, the WP76xx has band presets instead of a band mask
editor, and no cell lock. **Device → Modem profile** shows how the modem was recognised and
lets you force a profile. [MODEMS.md](MODEMS.md) lists what each modem supports and how to
customise a profile or add a modem.

### Choosing the port, connecting and disconnecting

At start, qmodem opens the first modem it recognises, or the ports given with `--at` and
`--nmea`. Click the port line at the bottom of the sidebar to open the **port picker**. It
lists every USB serial port, grouped by USB device. Each device shows its product name, its
USB ids and serial number, and the modem profile it matches. Each port shows its role in that
profile: **AT**, **NMEA**, **DM**, or **AT 2** (a secondary AT port). The list follows plug and
unplug.

- **Connect** on a port uses it as the AT port. When the port belongs to a known modem, qmodem
  also takes that modem's profile and NMEA port. Any port can be chosen, including one the
  profile gives another role or a device qmodem doesn't know.
- **Disconnect** closes the AT and NMEA ports and keeps them closed. Another tool (a terminal,
  `lpa`, nRF Connect's Cellular Monitor) can then use them without quitting qmodem.
  **Connect** at the bottom of the picker opens them again. If a band or RAT change is still
  running, wait for it to finish first: qmodem won't leave the radio offline.
- **Auto** goes back to finding the first supported modem, as at start.

The choice lasts until qmodem quits. None of these actions write to the modem, so they work in
read-only mode. Redaction mode masks the serial numbers.

---

## 3. The window

```
┌ status strip: operator · RAT/band · signal · registration · data · GNSS · temperature   READ-ONLY  AT ● ┐
├ banner (only when something needs attention)                                                            ┤
│ sidebar │ page                                                                                          │
├ footer: AT port and state · NMEA source · ModemManager / NetworkManager state · theme · version         ┤
```

- **Status strip:** a live summary that stays visible on every page. On the right:
  - **REDACTED** when redaction mode is on.
  - **READ-ONLY** when writes are blocked.
  - The **AT activity dot**: grey means idle, accent colour means a command was sent and qmodem
    is waiting for the answer, green means data is arriving, and hollow means the port is
    closed. Hover it for the port, its state and the queue length. The dot never changes size,
    so polling doesn't move anything.
- **Sidebar:** the eleven pages, with their shortcuts. At the bottom are the port state
  and the read-only state. Click the port to open the port picker
  ([Choosing the port](#choosing-the-port-connecting-and-disconnecting)).
- **Banner:** permission problems, a missing modem, a port conflict with ModemManager, or a
  lost port. It has buttons to open Setup or retry.

Keyboard: `Ctrl+1` … `Ctrl+0` pages, `Ctrl+,` Settings · `Ctrl+R` refresh everything · `Ctrl+Shift+P` redaction
mode · `Ctrl+Q` quit.

---

## 4. Pages

### Overview (`Ctrl+1`)

- Signal: RSRP, RSRQ, SINR and RSSI with quality colours, plus a 15-minute RSRP chart.
- Network: operator, registration, RAT, band, EARFCN, cell, TAC.
- Data connection: NetworkManager state, IP, DNS, throughput, module counters (EC25), and a
  **Connect / Disconnect** button for your preferred profile.
- SIM, GNSS and module summaries.
- Event log: registration changes, cell changes, SIM state, PDP context changes, GNSS fix
  gained or lost, port events.

### Radio (`Ctrl+2`)

- **Serving cell:** technology, PLMN, cell ID split into eNB and sector, PCI, EARFCN and band,
  downlink/uplink frequency and bandwidth, TAC, RSRP/RSRQ/SINR/RSSI, srxlev. The WP76xx adds the
  diversity-antenna RSRP, Tx power and EMM/PS state. Cinterion supplies GSM/UMTS/LTE cell
  details, and its LTE connection state distinguishes srxlev from transmit power.
- **Signal history:** four live charts with quality bands. Pick a 5 min, 15 min or 1 h window,
  or pause them.
- **Neighbour cells:** LTE intra- and inter-frequency and WCDMA, sorted by level, with the
  difference against the serving cell (a stronger neighbour is highlighted). Cinterion
  neighbor measurements are polled only while the modem is registered.
- **LTE bands (EC25):** tick the module's bands (EC25-E: B1/3/5/7/8/20/38/40/41, set by the
  profile) and choose **Apply**, or **Revert** to go back to the masks before your last change.
  The serving band is marked ●.
- **Band preset (WP76xx):** the module's own band sets (`AT!BAND=?`) with their LTE and 2G/3G
  bands. Pick one and **Apply**, or **Revert**.
- **LTE bands (Cinterion):** select among the ELS61-E R2 supported bands B1/B3/B8/B20/B28.
  qmodem applies the hexadecimal mask immediately; excluding the serving band forces
  reselection.
- **Network selection:**
  - access technology: the modes the modem offers (EC25: automatic, GSM, WCDMA or LTE only;
    WP76xx: the eight `AT!SELRAT` modes; Cinterion: seven GSM/UMTS/LTE combinations)
  - EC25: scan order, roaming and service domain
  - an **operator scan** (up to 3 minutes) with manual **Select**, or **Automatic** to go back
  - EC25: **cell lock** to an EARFCN and PCI, with **Clear lock**

### SIM (`Ctrl+3`)

- Card status, initialisation, insertion and hot-plug settings, PIN lock, and the retries left
  for PIN1, PUK1, PIN2 and PUK2 (yellow or red when low).
- Identity: ICCID, EID (WP76xx from `AT+CCID`; EC25/Cinterion from eUICC read-out), IMSI, MSISDN, the service provider name from
  EF_SPN (EC25), SMS centre.
- PIN: unlock, enable or disable the lock, change the PIN. Retries are shown before you send,
  and PINs are never stored or logged.
- eUICC: whether the card is an eUICC, its EID and profile count, with a link to the eSIM page.

### eSIM (`Ctrl+4`)

The page reads the eUICC when it is first shown, and again with **Read eUICC**:
- It opens a logical channel to the ISD-R: `AT+CCHO`/`AT+CGLA` on the EC25, EG91 and Cinterion,
  MANAGE CHANNEL through `AT+CSIM` on the WP76xx and Nordic.
- The channel is always closed afterwards. qmodem also remembers channels left open by a crash
  and closes them on the next start.

It shows:
- **eUICC:** the EID (with a copy button), the kind of eUICC (consumer, SGP.22, or IoT,
  SGP.32), the SGP.22, profile and firmware versions, free memory, the certificate issuers the
  card trusts (the GSMA CI for live profiles, the SGP.26 test CI for test servers), the default
  SM-DP+ and the root SM-DS. An IoT eUICC also shows where its IPA runs and its SGP.32 version,
  when the card reports them.
- **Profiles:** state, ICCID, name, nickname, provider and class. Select a row for:
  - **Enable**: the enabled profile is disabled, and the modem resets the card and registers
    again with the new one.
  - **Disable**
  - **Rename** (nickname)
  - **Delete**: disabled profiles only, and it cannot be undone.
- **Add a profile:** paste an activation code (`LPA:1$smdp.example.com$MATCHING-ID`, from the
  operator's QR code) and the confirmation code if one was given, then **Download**. qmodem
  shows the SM-DP+ and matching ID it read from the code. Before installing, a dialog shows
  the profile (ICCID, name, provider): **Install** or **Decline**, within 60 seconds.
  - **From default SM-DP+** asks the server configured in the card for a profile reserved for
    this EID.
  - **Discover (SM-DS)** asks the discovery server for pending events and installs every
    profile it finds.
- **Notifications:** the install, enable, disable and delete events the eUICC still has to
  report to the operators' servers. **Send** delivers them (through this computer's internet
  connection) and removes them from the card.
- **Configuration:** the default SM-DP+ address, LPAe activation, and the **memory reset** of
  operational profiles, test profiles and/or the default SM-DP+ address.
- **Operations:** whether `lpa` and `ipa` are installed, the running operation (stage, profile
  install progress, APDUs, **Cancel**) and the recent ones with their result.

**IoT eUICC (SGP.32).** A card that answers with an eIM configuration is an IoT eUICC: its
eIM (eSIM IoT remote Manager) manages its profiles. The page then adds:
- **eIM:** the configured eIMs (ID, type, protocols, direct or indirect download, key
  fingerprint), the server, the counter, the connectivity parameters and the eUICC package
  results still waiting for the eIM.
  - **Poll the eIM** asks it for pending eUICC packages and runs them: profile download,
    enable, disable, delete, eIM changes. Their results and the notifications go back to the
    eIM. Give the last registered network (rPLMN) if the eIM wants it; **Direct download
    (ES9+)** fetches profiles from the SM-DP+ instead of through the eIM.
  - **Add the first eIM** on a card that has none: its ID, address, type, counter, the eIM's
    public key or certificate (hex or PEM) and optionally its TLS key.
  - **eIM package:** runs a package you have as JSON (ESipa.GetEimPackage), pasted or from a
    file, without contacting the eIM.
  - **Exports:** the eUICC Information Set (EIS, to register the eUICC with an eIM, for an
    owner ID), the eUICC and EUM certificates and the eIM's keys, as files in
    `~/.local/state/qmodem/esim/`.
- **Fallback and emergency:** the profile switches an IoT eUICC allows without its eIM:
  enable or disable the emergency profile, switch to the fallback profile and back, and roll
  back to the profile enabled before the last eIM package.
- **Add a profile** goes through `ipa` (a direct download from the activation code, the
  default SM-DP+ or the SM-DS) or, when chosen, `lpa`. `ipa` installs without showing the
  profile first and cannot send a confirmation code.
- **Notifications:** **Send** delivers them with `lpa`, straight to the server each one names;
  a poll of the eIM delivers them through the eIM.
- **Configuration:** IPAe activation, and the SGP.32 memory reset (operational, field-loaded
  and pre-loaded test, provisioning profiles, default SM-DP+, eIM configuration, immediate
  enable configuration).

Enable, disable, rename and delete stay available: they are SGP.22 operations, which an IoT
eUICC may refuse.

Changes run the Kigen SDK's `lpa` and `ipa` (package `kigen-sdk`) through qmodem, so they use
the modem without taking its port; reading works without them. See [eSIM](ESIM.md) for how
this works and its limits.

### Data (`Ctrl+5`)

- **Connection:**
  - NetworkManager state, the WWAN radio switch, modem device, active profile, IPv4, gateway,
    DNS and IPv6
  - **Connect / Disconnect** for the chosen profile
  - ModemManager state and port conflicts, plus **Enable / Disable modem**
- **Profiles:** create, edit and delete NetworkManager gsm profiles (not tied to one modem, so a
  profile keeps working after you swap modems; one bound to another modem's device name shows a
  warning with **Use with any modem**): name, APN, user, password,
  IP type, route metric, connect automatically, home network only. A metric above Wi-Fi's 600
  (the default is 700) keeps cellular as a fallback; lower it to prefer cellular.
- **Traffic:** host download and upload rates with a 10-minute chart, plus the module's own
  counters with **Reset** (EC25).
- **Module contexts:** the PDP contexts stored in the module (CGDCONT, CGACT, CGPADDR,
  CGCONTRDP) and, on the EC25, the TCP/IP context. Cinterion also shows its own internet
  profiles and active service connections. **Define CID 1** changes only the module's
  stored definition.
- **Diagnostics:** EC25 provides module-side ping, DNS and NTP. Cinterion and Nordic provide
  module-side ping and DNS. A failed command shows its error rather than statistics.
  - The Cinterion ELS61 runs them on its own TCP/IP stack, separate from host ECM networking,
    on a **module internet profile**. A fresh module has none: in the "Cinterion internet
    profiles" card use **Set up profile** (the APN is pre-filled from your NetworkManager
    profile) before pinging. The profile is lost at module reset, and the tests can use mobile
    data.

### GNSS (`Ctrl+6`)

- **Engine** (top left, beside the map):
  - start or stop the engine, and **Cold start** (deletes assistance data, so the next fix
    measures a true cold TTFF)
  - EC25: auto-start at boot, NMEA to USB port, and the current output port, constellation
    configuration and sentence mask
  - WP76xx: session and last fix status, NMEA output, XTRA assistance, and auto start (disabled,
    on boot, or when the NMEA port is opened; the factory default is the last one, so the
    engine runs as soon as qmodem reads the NMEA port). Its NMEA port only streams after
    `$GPS_START`, which qmodem sends when it opens the port; **Reconnect NMEA source** sends it
    again.
- **Map:** OpenStreetMap tiles recoloured to the theme (switch **Theme tint** off for the
  original colours). It shows the fix, an estimated accuracy circle (HDOP × 4 m), heading while
  moving, and the track. Drag to pan (this turns off follow), use the wheel or **+/−** to zoom,
  and ⌖ to follow the fix again. Tiles are cached in `~/.cache/qmodem/tiles`.
- **Fix:** position in decimal and DMS, altitude, geoid separation, speed, course, HDOP, VDOP
  and PDOP, satellites, UTC, time to first fix, source, sentence count. **Copy position** and
  **Open in OSM** are below.
- **Sky:** a polar plot by constellation. Filled means used in the fix, a ring means tracked,
  faded means not tracked.
- **Signal strength:** C/N0 per satellite, with the 30 dB-Hz reference line.
- **NMEA:** a live console with a sentence filter and pause.
- **Record track** writes `~/.local/state/qmodem/tracks/qmodem-<date>.gpx` and `.nmea`.
  **Export GPX** saves the current track.

Sources: qmodem reads NMEA from the modem's NMEA port. If gpsd is running on `localhost:2947`, it uses gpsd's
stream instead of fighting it for the port.

### Terminal (`Ctrl+7`)

See [section 5](#5-terminal-and-quick-commands). The side panel holds the connected modem's
**Macros** (Full status, Serving and neighbour cells, Radio configuration, SIM status, and GNSS
status or Data contexts, depending on the modem) and **Restore defaults** for the quick
commands. Macros only read, so they also run in read-only mode.

### Commands (`Ctrl+8`)

Three panes:

- **Left:** the terminal, the same one as on the Terminal page.
- **Top right:** the command library. It lists the command sets of the connected
  modem (3GPP plus the relevant vendor set); the button next to the area filter switches to
  all modems. Search by text and filter by area. Each row shows its risk (**R** read, **W**
  write, **!** dangerous), ✓ when verified on the connected modem, ✗ when not supported, and ⚡
  when it's in your quick commands.
- **Bottom right:** details for the selected command:
  - syntax, summary, risk, command set, status on the connected modem, notes, and a
    **sensitive** marker for PINs
  - a parameter form, with the resulting command shown underneath
  - **Run** sends it to the terminal beside it, **Edit in terminal** puts it in the input,
    **Add to quick commands** saves it, and **Copy** copies it

### Device (`Ctrl+9`)

- **Modem profile:** the profile in use, how the modem was recognised (USB id, ATI model,
  forced, or fallback), its driver, whether it is bundled or changed by a file of yours, how
  the eUICC is reached, and the command sets. Force another profile with the selector and
  **Use**, or reread your profile files with **Reload files**.
- Module identity (WP76xx: also serial number, SKU, hardware revision, carrier PRI),
  temperatures (EC25: PMIC, XO, PA; WP76xx: module, with the thermal state) and supply voltage,
  with a 1-hour chart.
- Module clock and network time.
- USB interface map: device path, IDs, which tty is which interface (numbers from the profile),
  network device, drivers, USB network mode (EC25) or composition (WP76xx), the ECM link to the
  module's Linux (WP76xx), command queue. **Reconnect AT port** is here.
- URC output port and how to change it (EC25).
- Radio power: full, flight or minimum. When ModemManager manages the modem, this uses
  **Enable / Disable modem** through ModemManager instead.
- **Reboot module** (`AT+CFUN=1,1` or `AT!RESET`): the USB ports disappear while the module restarts (about 20 s on the EC25),
  and qmodem reconnects on its own.

### Setup (`Ctrl+0`) and Settings (`Ctrl+,`)

Setup is described in [section 2](#2-first-run-setup). Settings covers:

- **Safety:** read-only mode, confirm page actions, exclusive AT port.
- **Privacy:** redaction mode, desktop notifications.
- **Polling intervals:** signal and serving cell (1–10 s); registration, neighbours and data
  (5–60 s); health, clock and SIM (15 s – 5 min).
- **Appearance:** follow Omarchy, or pick a theme just for qmodem.
- **Map:** tile URL and theme tint.
- **About:** version, paths, helper location.

---

## 5. Terminal and quick commands

The terminal sends AT commands on the same queue as qmodem's own polling, so your commands
never interleave with background traffic. Interactive commands go to the front of the queue.

- **Input:**
  - `Enter` sends, and pasting several lines sends one command per line
  - `↑` / `↓` browse the history (saved between sessions; sensitive commands aren't stored)
  - `Tab` completes from the command library
  - `Esc` closes the suggestions
- **Risk hint:** the line under the input classifies what you type as read only, changes state
  or dangerous, and names it when it's in the library.
- **Output colours:** your command (accent), response lines, `OK` (green), errors (red, with
  the decoded `+CME ERROR` text and the elapsed time), URCs (magenta, ⚑), qmodem messages (cyan).
- **Header controls, the same on the Terminal and Commands pages:**
  - **URC** shows unsolicited results
  - **Polling** shows qmodem's own background queries (dimmed)
  - **Time** shows timestamps
  - **Clear**
  - **Export** writes the session to `~/.local/state/qmodem/terminal-<date>.log`
- **Commands that complete on a later result** (`AT+QPING`, `AT+QIDNSGIP`, `AT+QNTP`, `AT+CUSD`)
  wait for their result lines before finishing.
- **Logical channels** opened by hand (`AT+CCHO`) are tracked. A warning lists the open ones
  until you close them with `AT+CCHC=n`.

### Quick commands

Quick commands are chips under the terminal, shared by both terminal panes and saved in your
settings. Each modem keeps its own list, starting from its profile's defaults:

- Click a chip to send it.
- Hover a chip and click **×** to remove it.
- **Add input** saves what is in the input box.
- On the Commands page, **Add to quick commands** saves the command you built, parameters
  included.
- **Restore defaults** (Terminal page) puts back the modem's default list.

Commands marked sensitive (PIN entry, PIN changes) can be added. Their chip shows 🔒 and masks
the arguments. Sending the command uses the original value. Saving a chip stores it in plain text in
`~/.config/qmodem/qmodem.ini`, which only you can read.

---

## 6. Safety: read-only mode and confirmations

| Situation | Behaviour |
|---|---|
| Read-only mode **on** (the default) | Every write is blocked: page actions, and terminal commands classified **W** or **!**. Reads always work |
| Read-only **off**, terminal or quick command or **Run** | Sent as typed, without confirmation. Read-only mode is the guard for AT commands |
| Read-only **off**, write buttons on the pages | Ask first when **Confirm page actions** is on (the default) |
| Read-only **off**, dangerous page actions (reboot, cell lock, PIN changes) | Always ask |

Classification comes from the command library: an entry's `match` pattern or template, with
the highest risk winning. A template's placeholder stands for one parameter of its type, so a
read entry does not match the write form that adds parameters. A command line that chains
commands (`AT+CFUN?;+CGMM`) is as risky as its riskiest command. An unknown command counts as a
write unless it has the form `AT+NAME?` or `AT+NAME=?` (or the equivalent vendor prefix).
A trailing question mark on a value does not make an assignment a query. Raw APDUs
(`AT+CSIM`, `AT+CGLA`) are rated by what they do: reads, channel management and ES10 read
requests (EID, profile list, EuiccInfo) pass; anything else, such as enabling or deleting a
profile, is **!**. `qmodemctl at` sends **W** and **!** commands only with `--write`.

Other safeguards:
- The terminal masks sensitive arguments, including unquoted PINs and commands in chains.
  It excludes the entire sensitive line from history and removes such entries from older
  history files on load. Previously exported logs are unchanged.
- Each queued request accepts one line. The GUI checks pasted lines individually.
  Transport changes, even in chains, must use the CMUX setting or `--cmux`.
- **Revert** on the band editor restores the previous masks.
- The AT port is opened exclusively (`TIOCEXCL`), so other programs can't interleave
  commands. You can turn this off in Settings.
- qmodem never closes or tears down a NetworkManager connection it didn't start, except when
  you choose **Disconnect**.

---

## 7. Privacy: redaction mode

`Ctrl+Shift+P`, or the switch in Settings, masks the following everywhere on screen,
including the terminal output and the map:
- IMEI, IMSI, ICCID, EID, MSISDN
- cell IDs and TAC
- IP addresses
- the position (the map is hidden)

The status strip shows **REDACTED** while it's on. It's meant for screen sharing and
screenshots. Data is still read and stored normally, and **Export** in the terminal writes the
unmasked session.

---

## 8. Theming and Omarchy integration

- **Theme:** qmodem reads the active Omarchy theme from
  `~/.local/state/omarchy/current/theme/colors.toml` (palette) and `shell.toml` (control alphas,
  border width, font size, spacing scale), plus your `~/.config/omarchy/shell.toml`. These are
  the same tokens as the Omarchy shell. `omarchy theme set` restyles qmodem live, including
  the map tint.
- **Per-app theme:** Settings → Appearance lists the stock and user Omarchy themes, plus two
  bundled fallbacks. `qmodem --theme <name>` overrides it for one run.
- **Colour overrides:** put any `colors.toml` key in `~/.config/qmodem/theme.toml`, for example
  `accent = "#ff9e64"`.
- **Font:** the shell's monospace (`fc-match monospace`, JetBrainsMono Nerd Font on Omarchy).
  Icons are Nerd Font glyphs.
- **Window rule and key:** add to `~/.config/hypr/bindings.lua` (see
  `packaging/hyprland.lua.example`):
  ```lua
  o.window("qmodem", { tag = "+floating-window" })
  o.bind("SUPER + ALT + M", "Modem workbench", { launch = "omarchy-launch-or-focus qmodem qmodem" })
  ```
- **Notifications** (registration lost, SIM change, module restart) go through the freedesktop
  notification API and are shown by the Omarchy shell.

---

## 9. Command-line tools

### qmodem

```
qmodem [--at DEV] [--nmea DEV] [--profile ID] [--replay FILE] [--no-system] [--page NAME]
       [--theme NAME] [--size WxH] [--screenshot FILE [--screenshot-delay MS]]
```

| Option | Meaning |
|---|---|
| `--at`, `--nmea` | Use these ports instead of USB discovery (for example the simulator) |
| `--profile` | Use this modem profile instead of recognising the modem (`qmodemctl profiles` lists them) |
| `--replay FILE` | Play an NMEA log instead of the live GNSS port |
| `--no-system` | Don't talk to ModemManager or NetworkManager |
| `--page` | Open on overview, radio, sim, data, gnss, terminal, commands, device, setup or settings |
| `--theme` | Use this Omarchy theme for this run only |
| `--screenshot` | Render, save a PNG and exit (works with `QT_QPA_PLATFORM=offscreen`) |

### qmodemctl

Prints JSON, except for `at`. It opens the AT port exclusively, so stop the qmodem GUI first or
the command fails with "busy". The data commands go through NetworkManager and don't need the
port.

| Command | Output |
|---|---|
| `qmodemctl ports` | Discovered USB interfaces and the matching profile |
| `qmodemctl profiles` | Every modem profile (bundled and yours) and your profile directory |
| `qmodemctl status` | The modem's state as the driver reads it: identity, SIM, network, serving cell, signal, neighbours, radio configuration, PDP contexts, health, GNSS engine |
| `qmodemctl at 'AT+QENG="servingcell"' [--timeout MS] [--write]` | Raw response lines and the final result. Commands that change the modem need `--write` |
| `qmodemctl eid` | eUICC EID, EuiccInfo1/2, profiles, configured addresses and pending notifications; for an IoT eUICC (`sgp32`) also its eIMs, connectivity parameters and pending eUICC package results |
| `qmodemctl esim LPA-COMMAND [OPTIONS]` | Any Kigen `lpa` command through qmodem, as JSON (decoded for `getEid`, `listProfiles`, `config`, `info`, `rat`, `discover`). Read-only unless `--write`; `--trace` |
| `qmodemctl esim --tool ipa IPA-COMMAND [OPTIONS]` | The same with the SGP.32 `ipa` (decoded for `getEid`, `listProfiles`, `info`, `list`, `poll`, `process`, `eis`, `addInitialEim`, and the result code of `emergency`, `fallback`, `rollback`, `reset`, `activate`) |
| `qmodemctl bridge [--listen PORT] [--write] [--trace]` | Serve the eUICC to the Kigen tools you run yourself (`lpa … --tcp --no-terminal-emulation`) until Ctrl+C |
| `qmodemctl gnss` | Engine state; on the EC25 also the current fix (exit code 1 without a fix) |
| `qmodemctl data` | NetworkManager state and gsm profiles |
| `qmodemctl connect [PROFILE]` | Connect a profile by name or UUID (the first one by default) |
| `qmodemctl disconnect` | Disconnect the modem device |
| `qmodemctl profile-add NAME APN` | New profile (IPv4v6, metric 700, no autoconnect) |
| `qmodemctl profile-delete PROFILE` | Delete a profile |

`--port DEV` overrides the discovered AT port, and `--profile ID` the recognised profile.

### qmodem-sim (source builds)

`qmodem-sim [--model ec25|wp76] [--info FILE] [--lat DEG --lon DEG] [--fix-delay S]` runs a
simulated EC25 or WP7607 on two pseudo terminals and prints `AT=/dev/pts/N` and
`NMEA=/dev/pts/M`. Start qmodem with `--no-system --at … --nmea …` to explore the UI without
hardware; the modem is recognised from its `ATI` answer.

---

## 10. Files and settings

| Path | Content |
|---|---|
| `~/.config/qmodem/qmodem.ini` | Settings (read-only, polling, theme, map, terminal, quick commands per modem, forced modem profile, last page) |
| `~/.config/qmodem/modems/*.json` | Your modem profiles and overrides, merged by `id` (see [MODEMS.md](MODEMS.md)) |
| `~/.config/qmodem/commands.json` | Your own command library entries (same format as `data/commands.json`, merged by `id`) |
| `~/.config/qmodem/theme.toml` | Colour overrides |
| `~/.local/state/qmodem/history` | Terminal history |
| `~/.local/state/qmodem/terminal-*.log` | Exported terminal sessions |
| `~/.local/state/qmodem/tracks/` | Recorded GPX and NMEA |
| `~/.local/state/qmodem/open-channels` | Logical channels to close after a crash, with the modem they belong to |
| `~/.cache/qmodem/tiles/` | Map tile cache (200 MB maximum) |

---

## 11. Troubleshooting

| Symptom | Cause and fix |
|---|---|
| Nothing happens from the menu | Run `qmodem` in a terminal to see the error. After an update, rebuild with `makepkg -sfiC` |
| Banner: "No permission to open /dev/ttyUSB2" | Not in `uucp`, or the session predates it. Use Setup → **Add me to uucp**, then log out and back in |
| Banner: "ModemManager is using ttyUSB2" | The port rule isn't installed, doesn't list this modem (rules from qmodem 1.0 only know the EC25), or ModemManager wasn't restarted. Use Setup → **Install rule** / **Update rule** |
| "Looking for a supported modem…" | The USB device isn't present, or its USB id has no profile. Check `lsusb` for `2c7c:0125`, `2c7c:0191`, `1199:68c0`, `1915:910a` or `1e2d:005b`, or add a profile ([MODEMS.md](MODEMS.md)) |
| Setup: "no profile matches, using generic 3GPP commands" | The modem answered `ATI` with a model no profile knows. Force a profile in Device → Modem profile, or add one |
| WP76xx: proprietary commands answer `ERROR` | The `AT!ENTERCND` password differs from the factory `A710`. Set `cndPassword` in a profile override |
| Cinterion: AT session is on hold | ModemManager may still own interface 02. Install/update the qmodem udev rule from Setup, then let ModemManager release the port; qmodem uses `/dev/ttyACM1` in the observed composition |
| Cinterion: no GPS/NMEA fix | The ELS61-E R2 manuals do not document a GNSS receiver. Its auxiliary interface label in ModemManager is not proof of GNSS support; see [CINTERION.md](CINTERION.md) |
| EG91-E: no GNSS page | The EG91-E has no GNSS receiver (datasheet, and no satellites seen with an antenna), although its firmware answers `AT+QGPS`. Other EG91 variants keep GNSS; see [EG91.md](EG91.md) |
| EG91: ModemManager shows the modem as `failed` (`sim-missing`) | Its QMI probe got "Illegal SIM/USIM application state" while the SIM answers on AT. `mmcli -m <n> --reset` re-probes the modem; qmodem is not affected |
| `qmodemctl` says busy | The GUI holds the port exclusively. Close it, or turn off "Exclusive AT port" |
| No GNSS data | The engine is off: start it on the GNSS page. Check that the NMEA port is `usbnmea` (**NMEA to USB port**). If gpsd is running, qmodem uses it |
| WP76xx: no NMEA data | The NMEA port needs `$GPS_START` (sent by qmodem 1.1.1 and later). Use **Reconnect NMEA source** on the GNSS page, and check that no other program (gpsd, ModemManager location) holds `ttyUSB1` |
| Only GPS satellites | The module's constellation setting. On the EC25, check `AT+QGPSCFG="gnssconfig"` in the Commands page |
| Connect fails | Check the APN on the Data page, that WWAN is enabled, and that ModemManager shows the modem (`mmcli -L`). The error from NetworkManager appears under the profile list |
| Map stays blank | No internet route, or the tile server refuses. Set another tile URL in Settings → Map |
| Map isn't tinted | The theme tint needs GPU rendering. The software renderer shows plain tiles |
| A module reboot | The ports disappear for about 20 s and qmodem reconnects on its own. The event log records it |

### Uninstall

```sh
sudo pacman -R qmodem
rm -rf ~/.config/qmodem ~/.local/state/qmodem ~/.cache/qmodem    # optional
```

A rule installed by hand with `qmodem-setup install-rule` is removed with
`sudo /usr/lib/qmodem/qmodem-setup remove-rule`.
