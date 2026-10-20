# eSIM in qmodem

qmodem manages the eSIM of the modem's eUICC with the **Kigen SDK for Embedded C** tools:
consumer eUICCs (GSMA SGP.22) since 2.0, through `lpa`, and IoT eUICCs managed by an eIM
(GSMA SGP.32) since 2.1, through `ipa`. qmodem does not build or link the SDK: it runs the
installed tools (package `kigen-sdk`) and gives them the eUICC through its own AT session.

## What you get

- **eSIM page** (`Ctrl+4`):
  - **eUICC:** EID, SGP.22, profile and firmware versions, free memory, the certificate issuers
    it trusts, the default SM-DP+ and root SM-DS.
  - **Profiles:** the profile list. Select a row to enable, disable, rename (nickname) or delete it.
  - **Add a profile:** from an activation code (`LPA:1$smdp.example.com$MATCHING-ID`, with a
    confirmation code when the operator gave one), from the default SM-DP+, or by SM-DS
    discovery.
  - **Notifications:** what the eUICC still has to report to the operators' servers, with
    **Send**.
  - **Configuration:** the default SM-DP+ address, LPAe activation and the eUICC memory reset.
  - **Operations:** the running operation with its stage, the install progress of a profile
    package, the APDU count and **Cancel**, and the recent operations.
  - On an **IoT eUICC (SGP.32)**:
    - **eIM:** the eIMs configured on the card, its connectivity parameters and the eUICC
      package results still waiting for the eIM. **Poll the eIM** runs the eUICC packages it
      has for this EID (download, enable, disable, delete, eIM changes) and reports their
      results and the notifications to it. **Add the first eIM** on a card without one, run an
      **eIM package** you have as JSON, and **export** the EIS (eUICC Information Set, to
      register the eUICC with an eIM), the eUICC and EUM certificates and the eIM's keys.
    - **Fallback and emergency:** enable or disable the emergency profile, switch to the
      fallback profile and back, roll back to the profile enabled before the last eIM package.
    - **Add a profile** downloads through `ipa` (from an activation code, the default SM-DP+
      or the SM-DS), or through `lpa` on request.
    - The SGP.32 memory reset and IPAe activation.
- **`qmodemctl esim <command>`:** any `lpa` command through qmodem, as JSON; `--tool ipa` for
  the `ipa` ones.
- **`qmodemctl bridge`:** serves the eUICC to the Kigen tools you run yourself
  (`lpa`, `ipa`, `kigen`, `loader` with `--tcp`).

The card state on the page comes from qmodem's own eUICC read-out, so reading works without
`kigen-sdk`. Changes need it:

```sh
sudo pacman -U kigen-sdk-0.7.0-1-x86_64.pkg.tar.zst   # provides /usr/bin/lpa and /usr/bin/ipa
lpa --version
```

## How it works

```
EsimPage ─► EsimService ─► lpa|ipa <command> --tcp=127.0.0.1:<port> --no-terminal-emulation
                │              │  (KDM_OUTPUT_FORMAT=xml: results, prompts)
                │              ▼
                └──────► ApduBridge (the SDK's TCP eUICC transport, on 127.0.0.1)
                               ▼
                         ModemController: AT+CCHO/AT+CGLA or AT+CSIM ─► AT port
```

- **One port owner.** On the EC25 the AT ports belong to qmodem (`ttyUSB2`) and ModemManager
  (`ttyUSB3`), so `lpa --serial` cannot run next to qmodem. The SDK's TCP transport (the one
  `simlink` serves) lets `lpa` reach the card through qmodem instead. Its APDUs share qmodem's AT
  queue with the polling and the terminal.
- **Logical channels only.** The modem owns the basic channel and the SIM Toolkit.
  - The bridge answers MANAGE CHANNEL itself with a virtual channel (1–3).
  - The SELECT that follows opens a real channel: `AT+CCHO` on the EC25, EG91 and Cinterion,
    MANAGE CHANNEL through `AT+CSIM` on the WP76xx and Nordic.
  - Later APDUs move to that channel.
  - A client closes only the channels it opened (the SDK closes channel 1 on every connect),
    and all of them when it goes.
  - qmodem's channel tracking covers these channels too, including the clean-up after a crash.
- **Read-only mode** lets through only the ES10 requests that read the eUICC:
  - SGP.22: GetEID, GetProfilesInfo, EuiccInfo1/2, configured addresses, ListNotification,
    RetrieveNotificationsList, GetRAT.
  - SGP.32: IPA and eIM data, certificates, connectivity parameters.

  Reading jobs also get `--no-notifications`: delivering a notification removes it from the
  card. (`ipa` takes it only on the commands that can deliver notifications; `info` and `list`
  refuse it.)
- **The tool's process only.** The bridge listens on 127.0.0.1, on a new port per operation.
  It accepts one connection, from this user, owned by the `lpa` or `ipa` it started (checked
  through `/proc`).
- **Progress.** The tools report only their result. The bridge sees the ES10 requests, so the
  page names the stage (authenticating, preparing, installing…) and counts the bytes of the
  profile package being loaded.
- **After a change.** Enable, disable and delete run with `--refresh`: the eUICC asks the modem
  to reset it, and qmodem waits for the SIM to be back before reading the card again.
  Notifications are left for **Send**: the reset breaks the session that would deliver them.

### SGP.32 (IoT eUICC)

- **Which card.** qmodem's own read-out asks the eUICC for its eIM configuration
  (GetEimConfigurationData). An IoT eUICC answers, even with no eIM; a consumer one does not.
  The page then shows the eIM sections and runs `ipa`. The read-out also gets the connectivity
  parameters, the eUICC package results waiting for the eIM (RetrieveNotificationsList), and
  the SGP.32 fields of EuiccInfo2 (IPA mode, SGP.32 version) and of each profile (emergency,
  fallback) when the card has them.
- **Poll.** `ipa poll` connects to the eIM (ESipa over HTTPS), delivers the package results
  still on the card, then asks for eUICC packages until there are none, and runs each one: a
  signed eUICC package (PSMOs: enable, disable, delete, list…; eCOs: eIM changes), a profile
  download trigger, or a request for eUICC data. It sends the results and the notifications
  back. qmodem gives `ipa` the modem's TAC (the first 8 digits of the IMEI, which name the
  model, not the device) and, when you give it, the last registered network (rPLMN).
- **A card reset in the middle.** An enable makes the eUICC ask the modem for a REFRESH, and
  the modem resets the card: every logical channel ends. `ipa` only recovers from that with
  its own terminal emulation, which must stay off next to a modem, and the TCP protocol has
  no way to say it. So the bridge takes it on: when the modem refuses an APDU on an open
  channel (`ERROR` within 1.5 s), it opens the ISD-R again, retrying for about 25 s while the
  SIM restarts, and resends the APDU if it starts a new command (the first STORE DATA block of
  an ES10 request, a SELECT or GET DATA). The EC25 also answers a bare `ERROR` when the card
  takes more than about 6 s; that command reached the card, so it only gets `6F00`. `ipa poll` then removes the acknowledged result and
  carries on. A GET RESPONSE lost with the reset, or a command that timed out (it may have
  reached the card), still gets `6F00`.
- **Local download.** `ipa` has no download command: qmodem builds an ESipa
  ProfileDownloadTriggerRequest (an activation code, the default SM-DP+ or the SM-DS) and
  runs it with `ipa process`, which downloads directly from the SM-DP+ (ES9+) and returns the
  profile installation result. `ipa process` needs an eIM configuration on the card.
- **Files.** `addInitialEim` and `process` read JSON files: qmodem writes them in a private
  temporary directory (mode 0600) and deletes it after the run.

## Safety

- Every change is refused while read-only mode is on and asks for a confirmation. Enable,
  disable, delete, discovery and the memory reset ask for a dangerous one.
- The enabled profile cannot be deleted. Disabling it, or enabling another, says when it
  carries the modem's network connection.
- A download shows the profile (ICCID, name, provider) before installing it.
  - **Install** or **Decline**. Declining is the clean way out: the SDK cancels the session
    with the server.
  - `lpa` waits 60 seconds for the answer, and the dialog counts down.
- SM-DS discovery downloads and installs every pending profile without asking again; the
  confirmation says so.
- Activation and confirmation codes are passed on to the tool only, never logged (2.0.0 wrote
  the whole `lpa` command line, codes included, to the event log): the event log, the last
  result and `qmodemctl esim`'s JSON show them redacted, and `qmodemctl esim` reads a
  confirmation code without echoing it. They are on the tool's command line, though, which
  other local users can read while it runs (`ps`, `/proc/<pid>/cmdline`): `lpa` takes the
  activation code only as an argument; a confirmation code typed at the prompt stays off it.
- SGP.32: polling the eIM, processing an eIM package, adding the first eIM, the fallback,
  emergency and rollback switches, IPAe activation and the memory reset ask for a dangerous
  confirmation: an eIM package runs without asking again, and the switches reset the card.
  `ipa` downloads without showing the profile first.

## Command line

```sh
qmodemctl esim getEid
qmodemctl esim listProfiles --all | jq .decoded.profiles
qmodemctl esim config | jq .decoded.addresses
qmodemctl esim info | jq .decoded.info.EUICCInfo2
qmodemctl esim --write setNick 8988211000000000002 "spare"   # changes need --write
qmodemctl esim --write download 'LPA:1$smdp.example.com$ABC'  # prompts on the terminal
qmodemctl bridge --trace &                                     # read-only unless --write
lpa listProfiles --tcp --no-terminal-emulation --no-notifications

# SGP.32
qmodemctl eid | jq '{sgp32, eims, packageResults}'             # qmodem's own read-out
qmodemctl esim --tool ipa list | jq .decoded.eims
qmodemctl esim --tool ipa info | jq '.decoded.info | keys'
qmodemctl esim --tool ipa --write poll --rplmn=23415            # runs the eIM's packages
qmodemctl esim --tool ipa --write fallback execute --refresh --no-notifications
qmodemctl esim --tool ipa eis my-owner-id --output=.            # read-only: writes <EID>.xml
```

`qmodemctl` opens the AT port itself: close the qmodem window first.
