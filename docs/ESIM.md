# eSIM in qmodem

qmodem 2.0 manages the eSIM of the modem's eUICC (GSMA SGP.22, consumer RSP; SGP.32 to come)
with the **Kigen SDK for Embedded C** tools. qmodem does not build or link the SDK: it runs the
installed `lpa` (package `kigen-sdk`) and gives it the eUICC through its own AT session.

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
- **`qmodemctl esim <lpa command>`:** any `lpa` command through qmodem, as JSON.
- **`qmodemctl bridge`:** serves the eUICC to the Kigen tools you run yourself
  (`lpa`, `ipa`, `kigen`, `loader` with `--tcp`).

The card state on the page comes from qmodem's own eUICC read-out, so reading works without
`kigen-sdk`. Changes need it:

```sh
sudo pacman -U kigen-sdk-0.7.0-1-x86_64.pkg.tar.zst   # provides /usr/bin/lpa
lpa --version
```

## How it works

```
EsimPage ─► EsimService ─► lpa <command> --tcp=127.0.0.1:<port> --no-terminal-emulation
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
  card.
- **The tool's process only.** The bridge listens on 127.0.0.1, on a new port per operation.
  It accepts one connection, from this user, owned by the `lpa` it started (checked through
  `/proc`).
- **Progress.** The tools report only their result. The bridge sees the ES10 requests, so the
  page names the stage (authenticating, preparing, installing…) and counts the bytes of the
  profile package being loaded.
- **After a change.** Enable, disable and delete run with `--refresh`: the eUICC asks the modem
  to reset it, and qmodem waits for the SIM to be back before reading the card again.
  Notifications are left for **Send**: the reset breaks the session that would deliver them.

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
- Activation and confirmation codes are passed on to `lpa` only, never logged.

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
```

`qmodemctl` opens the AT port itself: close the qmodem window first.
