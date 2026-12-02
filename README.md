<p align="center"><img src="docs/images/banner.svg" alt="LanPlay" width="100%"></p>

<p align="center">
  <a href="https://github.com/burakCokyildirim/LanPlay-PS5/releases/latest"><img src="https://img.shields.io/github/v/release/burakCokyildirim/LanPlay-PS5?color=f3c14b&label=download" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/video-1080p60%20HEVC-2a1a78" alt="1080p60 HEVC">
  <img src="https://img.shields.io/badge/network-LAN%20%2B%20remote-2a1a78" alt="LAN and remote">
  <img src="https://img.shields.io/badge/license-GPL--3.0-2a1a78" alt="GPL-3.0">
</p>

<p align="center">Play your stock PS5 on the TV of a jailbroken PS5, over your home network.<br><sub>Unofficial homebrew. Not affiliated with Sony.</sub></p>

| Pick a console | Tune the stream |
|:---:|:---:|
| ![Consoles page](docs/images/consoles.jpg) | ![Settings page](docs/images/settings.jpg) |

> **New in 0.2.0:** [Play over PSN](#play-over-psn) (experimental, off by default): sign in to PSN on your phone, play a PS5 that is not on your network, and let that sign-in fill in the account ID when you add a console; it works when the PS5's DNS blocks Sony. Also [play away from home](#play-away-from-home) through port forwarding or a VPN, PIN registration on the PS5 itself, opt-in HDR (experimental), PS4 host fixes, and a crash fix for consoles that cannot display content. These were not tested on a console before this release; if something breaks, [v0.1.1](https://github.com/burakCokyildirim/LanPlay-PS5/releases/tag/v0.1.1) is the last tested build.

## How it works

![How LanPlay works](docs/images/flow.svg)

## What you get

| | |
|---|---|
| 🎮 **Full DualSense** | Haptics, adaptive triggers, motion |
| 🖥️ **1080p60 HEVC** | Decoded by the PS5 hardware decoder |
| 🌙 **Wake and play** | Starts a console that is in Rest Mode |
| 📱 **Phone setup** | Link with a PIN, or import from chiaki-ng |
| 🔎 **Discovery** | Finds consoles and follows IP changes |
| 🌍 **Away from home** | Port forwarding or a VPN, or Play over PSN (experimental) |

## Start in three steps

| 1. Install | 2. Add a console | 3. Play |
|:---:|:---:|:---:|
| Copy `PPSA99720` from the [release](https://github.com/burakCokyildirim/LanPlay-PS5/releases/latest) to `/data/homebrew/` | Open the address LanPlay shows on your phone | Press **Cross** on its card |

| While streaming | |
|---|---|
| **Options + Circle** | End the stream |
| **Options + Triangle** | PS button on the streamed console |

> Early release, tested on one pair of consoles on one home network. Away from home it uses port forwarding or a VPN ([Play away from home](#play-away-from-home)) or a PSN sign-in made on your phone ([Play over PSN](#play-over-psn)); neither is tested on a console yet. The host tested so far refuses 1440p; LanPlay then falls back to 1080p.

## Details

<details>
<summary><b>Requirements</b></summary>

- **Client:** a jailbroken PS5 with an ELF loader, an FTP server (for example
  etaHEN or ftpsrv, port 2121) and a homebrew loader that lists folders in
  `/data/homebrew/` (for example ShadowMountPlus).
- **Host:** a PS5 with Remote Play turned on: *Settings > System > Remote Play >
  Enable Remote Play*. PS4 hosts may work but are not tested for this release.
- **Network:** both consoles on the same local network, wired or on 5 GHz Wi-Fi.
- **A phone or computer** with a web browser on the same network, to add the
  host.
- **To add the host by PIN:** the PSN account ID (base64) of the user who plays
  on the host, or that user's PSN sign-in on the setup page with
  [Play over PSN](#play-over-psn) turned on, which fills it in. Without either,
  import the host from chiaki-ng instead (see [Add a console](#add-a-console)).
- **Optional, to wake the host from Rest Mode:** on the host, *Settings > System
  > Power Saving > Features Available in Rest Mode*, turn on *Stay Connected to
  the Internet* and *Enable Turning On PS5 from Network*.

</details>

<details>
<summary><b>Install</b></summary>

1. Download `LanPlay-PS5.zip` from the
   Releases page and unzip it. It contains one folder, `PPSA99720`, with `eboot.bin` and `sce_sys/`.
2. Copy that folder to `/data/homebrew/` on the client PS5, for example with an
   FTP client on port 2121. The result is
   `/data/homebrew/PPSA99720/eboot.bin`.
3. Let the homebrew loader register it, then start LanPlay from the home
   screen.

To update, replace the folder. Consoles and settings are kept: they live in the
app's data storage (`/download0/`), not in the folder.

</details>

<details>
<summary><b>Add a console</b></summary>

While no console is added, LanPlay shows its setup address, for example
`http://192.168.1.40:9055`. Open it in a browser on a phone or computer on the
same network. The page offers two ways to add a host.

#### With the Link Device PIN

1. On the host: *Settings > System > Remote Play > Link Device*. Keep the
   screen with the 8-digit PIN open until LanPlay confirms.
2. On the setup page, pick the host from the consoles found on the network (or
   type its IP address), then enter the PIN and the PSN account ID. Signed in
   with [Play over PSN](#play-over-psn), the page uses that account instead.
3. LanPlay shows *Console added* with the console's name, and the console
   appears on the Consoles page.

#### Import from chiaki-ng

If [chiaki-ng](https://github.com/streetpea/chiaki-ng) on a computer already
streams from the host:

1. In chiaki-ng, use *Settings > Export Settings* and save the `.ini` file.
2. On the setup page, choose that file under the chiaki-ng import. The browser
   reads the file; only the console entries (name, address and registration
   keys) are sent to LanPlay.

The registration keys are stored on the client in `/download0/lan_hosts.json`.
LanPlay never shows them, writes them to its log or sends them back over the
network. Treat that file like a password: it lets a device on your network
stream from your console.

To remove a console, open its details from the Consoles page and choose
*Remove*.

</details>

<details>
<summary><b>Controls and settings</b></summary>

The Consoles page shows each host as *Ready*, *Standby* (Rest Mode) or
*Offline*.

| Button | On the Consoles page |
|---|---|
| Cross | Start streaming. A host in Rest Mode is woken first. A host that is Offline here streams through its remote address, or over PSN when you signed in. |
| Triangle | Wake a host from Rest Mode without streaming. |
| Square | Details: addresses, edit the IP (Triangle) or the remote address (Square), remove (Options). Keys are never shown. |

#### Controls while streaming

| Input | Effect |
|---|---|
| Buttons, sticks, triggers, touchpad, motion | Sent to the host. Rumble, haptics and adaptive trigger effects come back to your DualSense. |
| **Options + Circle** together | End the stream and return to LanPlay. |
| **Options + Triangle** together | Press the PS button on the host. |
| PS button | Opens the system menu of the client PS5. It is not sent to the host. |

#### Stream settings

| Setting | Choices | Default |
|---|---|---|
| Resolution | 720p, 1080p, 1440p (experimental), 2160p (experimental) | 1080p |
| Frame rate | 30 or 60 fps | 60 fps |
| Bitrate | 5, 10, 15, 20, 30, 40, 50, 75 or 100 Mbps | 15 Mbps |
| Video codec | H.265 or H.264. PS4 hosts always use H.264. | H.265 |
| Show stream statistics | On or Off | Off |
| Touchpad touch | On: finger positions are sent. Off: only while the touchpad is pressed. | Off |
| Play over PSN (experimental) | On or Off. See [Play over PSN](#play-over-psn). | Off |
| PSN sign-in | Cross shows the setup page's address and QR code for signing in, or signs out. | — |

1440p and 2160p are experimental: the host tested so far refuses 1440p. If the host ends
the session, LanPlay retries once at 1080p. *Touchpad touch* is off by default because some games
read a finger resting on the touchpad as a click.

Settings are saved in `/download0/lan_settings.json`. A missing or damaged
file falls back to the defaults.

</details>

<details>
<summary><b id="play-away-from-home">Play away from home</b></summary>

LanPlay can stream a console at home while the client PS5 is somewhere else,
the way chiaki-ng's manual remote connection works: the home router forwards
the console's Remote Play ports and LanPlay connects to the home's public
address with the keys registered at home. No PSN sign-in is needed.

1. **Add the console at home first** (PIN or chiaki-ng import). Its keys work
   from anywhere.
2. **Give the console a fixed address** in the router: a DHCP reservation (or
   a static IP), so the forwarding rules keep pointing at it.
3. **Forward the ports** on the home router to that address:

   | Host | Ports |
   |---|---|
   | PS5 | TCP+UDP 9295, UDP 9296, UDP 9297, UDP 9302 |
   | PS4 | UDP 987, TCP+UDP 9295, UDP 9296, UDP 9297 |

4. **Find the home's public address:** the router's WAN address, or any
   "what is my IP" site opened at home. If it changes from time to time, use
   a dynamic DNS (DDNS) name from the router or a DDNS service instead.
5. **Enter it on the PS5:** on the Consoles page, Square on the console, then
   Square (*Remote address*). Type the public IPv4 address or the DDNS name;
   an empty field removes it. A chiaki-ng import brings a manual remote
   connection along, and the setup page lets you check it first.

When the console does not answer on the local network, LanPlay looks for it
at the remote address: after a few seconds the card shows *Ready · remote* or
*Standby · remote*, and Cross wakes it if needed and streams through it. Until
then Cross tries the local network. A PS5 is found and woken
through the forwarded UDP 9302. A PS4 is usually not found remotely, but
Cross still connects to its remote address.

**Test from outside the home:** put the client PS5 on a phone's hotspot
(mobile data). A test from inside the home can fail even when everything is
set up right, because many routers do not support NAT loopback (reaching
their own public address from inside).

**If it does not work,** check the forwarding and the address first. Many
providers use carrier-grade NAT (CGNAT): the router's WAN address is then not
public (often 100.64.x.x to 100.127.x.x) and forwarded ports never arrive.
Ask the provider for a public IPv4 address, or run a VPN into the home
network (for example WireGuard on the router or a small computer), connect
the client PS5's network to it and enter the console's address inside that
VPN as the remote address.

**Security:** forwarding exposes the console's Remote Play ports to the
internet. A session still needs the registration keys, which only the
devices you registered have, but anyone can see that a console answers at
your address. Remove the forwarding when you no longer need it; a VPN
exposes nothing. The remote address never appears in LanPlay's log.

**The PSN account ID without a PSN sign-in in LanPlay:** PIN registration
asks for the account ID of the user on the host. Import the console from
chiaki-ng instead (no account ID needed), or sign in to PSN in chiaki-ng on a
computer (*Register Console › PSN Account-ID › Get Account ID*) and type the ID
it shows on the setup page.

</details>

<details>
<summary><b id="play-over-psn">Play over PSN (experimental)</b></summary>

Play over PSN reaches a PS5 that is not on the client's network through
PlayStation Network, the way chiaki-ng's PSN connection does: no port
forwarding, but a PSN sign-in. It is in every build, off by default, and not
yet tested on a console. While it is off, LanPlay never contacts Sony and
stores nothing for it.

**Sign in, on your phone.** Never in the PS5's system settings.

1. On the client PS5: *Settings › Play over PSN (experimental)* → *On*.
   LanPlay shows its setup page's address as text and as a QR code.
2. Open that page on a phone on the same network. Under *Play over PSN*, tap
   *Sign in with PSN*: Sony's own sign-in page opens, as in chiaki-ng. Your
   password goes to Sony only.
3. Sony ends on a page that only says "redirect". Copy its whole address
   (`https://remoteplay.dl.playstation.net/remoteplay/redirect?...code=...`),
   paste it on the setup page and tap *Finish signing in*. The PS5 trades the
   code in it for a sign-in; the code works once, for a few minutes.

**Play.** On the Consoles page, Cross on a PS5 that is *Offline* on this
network and has no remote address asks "Play … over PSN?". LanPlay finds the
console by its name on your account, so the name must be unique there, and
Remote Play must be on. The console registers LanPlay anew for every session.

**What is stored, and where.** One file on the client PS5,
`/download0/lan_psn.json`, written only after you turn the setting on: the PSN
access and refresh tokens, the access token's expiry and your account ID.
LanPlay refreshes the access token when it expires. The same sign-in fills in
the account ID when you add a console by PIN, so nobody types it. The tokens
never appear in the log, and the setup page only ever learns whether you are
signed in.

**Sign out.** *Sign out* on the setup page, or Cross on *PSN sign-in* in
Settings, deletes the tokens and the account ID. Turning *Play over PSN* off
signs out and deletes the file.

**With nanoDNS or another DNS blocker.** Jailbroken consoles often block
Sony's servers in DNS. While Play over PSN is on, LanPlay resolves only Sony's
names (under `playstation.net`, `playstation.com`, `sony.com` and
`sonyentertainmentnetwork.com`) itself, and only when the console's DNS
answers them with nothing, 0.0.0.0, a private address or the console itself:
over DNS-over-HTTPS to 1.1.1.1, then 8.8.8.8, with their certificates checked.
The system's DNS and its block stay as they are, for the console and for
every other name. If DNS-over-HTTPS fails as well, LanPlay says so.

**Risks.**

- The same account risk as chiaki-ng: Sony sees a Remote Play client sign in
  with your account, with chiaki-ng's client ID and permissions.
- Anyone with FTP access to the client PS5 can read `lan_psn.json` and use your
  PSN account with it. Sign out before you lend the console, and keep its FTP
  server off or on a network you trust.
- It does not work behind every NAT: with strict or carrier-grade NAT on both
  sides, no direct connection forms. Use port forwarding then
  ([Play away from home](#play-away-from-home)).

**Compared with Play away from home.** A remote address (port forwarding or a
VPN) needs access to the home router but no PSN sign-in, and is the more
reliable route; a console with a remote address always uses it, never PSN.
Play over PSN needs no router changes, only the sign-in.

</details>

<details>
<summary><b>Troubleshooting</b></summary>

When a stream ends with an error, LanPlay shows one of these messages. The code
is the `quit code=` value in the log, useful in bug reports.

| Message | What to do | Code |
|---|---|---|
| Console is off or in Rest Mode | Wake it from the Consoles page or turn it on, then start the stream again. | 12 |
| Remote Play is in use on another device | End Remote Play on the other phone, PC or handheld, then try again. | 4 |
| Console refused the connection | Turn the console on and enable Remote Play in Settings > System > Remote Play. | 3, 9 |
| Console did not start Remote Play | Check that it is on and on this network; if it keeps failing, remove and add it again. | 2, 8 |
| Console ended the stream | Check the console's screen for a message, then start the stream again. | 11 |
| Connection to the console was lost | Use a cable or 5 GHz Wi-Fi, or lower the bitrate or resolution in Settings. | 10 |
| Remote Play version not supported | Install the latest release of this app; if it persists, remove and add the console again. | 6 |
| Remote Play crashed on the console | Restart the console, then try again. | 5 |
| Console user has a login passcode | Passcode entry is not supported yet: remove it in Users and Accounts > Login Settings. | — |
| Stream stopped unexpectedly | Try again; if it keeps happening, restart both consoles. | 0, 7, 13 |

Other problems:

- **The host shows Offline or is missing.** Both consoles must be on the same
  network and subnet. Check the host's IP address in its network settings and
  enter it in the console's details. Away from home, see
  [Play away from home](#play-away-from-home).
- **Black screen or a decoder error.** Go back to 1080p and H.265 in the stream
  settings.
- **Reporting a bug.** LanPlay writes `/download0/debug.log`. While LanPlay is
  open, FTP shows it as
  `/mnt/sandbox/PPSA99720_000/download0/debug.log`. The log never contains registration keys,
  PINs, PSN tokens or the remote address. Do not share `lan_hosts.json` or `lan_psn.json`.

</details>

<details>
<summary><b>Build from source</b></summary>

The build runs in Docker (Docker Desktop or OrbStack on macOS):

```bash
tools/lan/dev.sh
```

builds the app folder into `dist/PPSA99720/`, and

```bash
tools/lan/dev.sh test
```

runs the host unit tests. The first build makes the `lanplay-build:24.04`
image from `Dockerfile.build` and downloads the pinned PS5 SDKs into `.deps/`.
See `docs/ARCHITECTURE.md` for the code map.

To free the space between builds, delete `build/`, `dist/` and everything in
`.deps/` except `.deps/ps5-opengl/`, and remove the image
(`docker image rm lanplay-build:24.04`). The next `tools/lan/dev.sh` sets it all
up again. Keep `.deps/ps5-opengl/`: the SDK's original release is gone and only
a mirror is left (pinned in `tools/fetch-opengl-sdk.sh`).

</details>

## Credits

LanPlay is a fork of [Cloud Play](https://github.com/tertiumndatur/ps5-cloud-play),
which supplies the PS5 build, hardware video decoding and presentation,
DualSense input and the user interface. The Remote Play protocol comes from the
bundled chiaki library of [chiaki-ngc](https://github.com/tertiumndatur/chiaki-ngc),
based on [chiaki-ng](https://github.com/streetpea/chiaki-ng) and the original
Chiaki. The interface uses
[ps5-homebrew-ui](https://github.com/blackbearreloaded/ps5-homebrew-ui) and
[ps5-opengl](https://github.com/blackbearreloaded/ps5-opengl); parts of the PS5
scaffold, input and socket code come from ProsperoLight. Full notices and
licenses: [NOTICE.md](NOTICE.md).

## Legal

LanPlay is an independent, unofficial project. It is not affiliated with,
endorsed by, certified by or sponsored by Sony Interactive Entertainment.
PlayStation, PS5, PS4, DualSense and Remote Play are trademarks of Sony
Interactive Entertainment Inc. LanPlay contains no Sony SDK, firmware, keys or
game files. Use it only with consoles and accounts you own. Running homebrew on
a PS5 is at your own risk.

## License

LanPlay's own code is licensed under the
[GNU General Public License v3.0 or later](LICENSE). The bundled chiaki library
is licensed under the AGPL-3.0 with an OpenSSL exception
(`third_party/chiaki-cloud/LICENSES/`). Because the app links that library,
release builds are distributed under the AGPL-3.0 terms, and each release links
its exact source.

Source code: <https://github.com/burakCokyildirim/LanPlay-PS5>
