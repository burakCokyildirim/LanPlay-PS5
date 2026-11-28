# LanPlay

LanPlay turns a jailbroken PS5 into a Remote Play client for another PS5 on the
same local network. Your games run on the regular console; you play them on the
TV of the jailbroken one. Video is decoded by the PS5 hardware decoder, and the
DualSense works as usual, including haptics and adaptive triggers.

LanPlay is unofficial homebrew and is not affiliated with Sony. See
[Legal](#legal).

Two consoles take part:

- **Host:** a regular (stock) PS5 where the games run.
- **Client:** the jailbroken PS5 that runs LanPlay, connected to the TV you
  play on.

## Requirements

- **Client:** a jailbroken PS5 with an ELF loader, an FTP server (for example
  etaHEN or ftpsrv, port 2121) and a homebrew loader that lists folders in
  `/data/homebrew/` (for example ShadowMountPlus).
- **Host:** a PS5 with Remote Play turned on: *Settings > System > Remote Play >
  Enable Remote Play*. PS4 hosts may work but are not tested for this release.
- **Network:** both consoles on the same local network, wired or on 5 GHz Wi-Fi.
- **A phone or computer** with a web browser on the same network, to add the
  host.
- **To add the host by PIN:** the PSN account ID (base64) of the user who plays
  on the host. Without it, import the host from chiaki-ng instead (see
  [Add a console](#add-a-console)).
- **Optional, to wake the host from Rest Mode:** on the host, *Settings > System
  > Power Saving > Features Available in Rest Mode*, turn on *Stay Connected to
  the Internet* and *Enable Turning On PS5 from Network*.

## Install

1. Download `LanPlay-PS5.zip` from the
   Releases page and unzip it. It contains one folder, `PPSA99720`, with `eboot.bin` and `sce_sys/`.
2. Copy that folder to `/data/homebrew/` on the client PS5, for example with an
   FTP client on port 2121. The result is
   `/data/homebrew/PPSA99720/eboot.bin`.
3. Let the homebrew loader register it, then start LanPlay from the home
   screen.

To update, replace the folder. Consoles and settings are kept: they live in the
app's data storage (`/download0/`), not in the folder.

## Add a console

While no console is added, LanPlay shows its setup address, for example
`http://192.168.1.40:9055`. Open it in a browser on a phone or computer on the
same network. The page offers two ways to add a host.

### With the Link Device PIN

1. On the host: *Settings > System > Remote Play > Link Device*. Keep the
   screen with the 8-digit PIN open until LanPlay confirms.
2. On the setup page, pick the host from the consoles found on the network (or
   type its IP address), then enter the PIN and the PSN account ID.
3. LanPlay shows *Console added* with the console's name, and the console
   appears on the Consoles page.

### Import from chiaki-ng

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

## Play

The Consoles page shows each host as *Ready*, *Standby* (Rest Mode) or
*Offline*.

| Button | On the Consoles page |
|---|---|
| Cross | Start streaming. A host in Rest Mode is woken first. |
| Triangle | Wake a host from Rest Mode without streaming. |
| Square | Details: address, edit the IP, remove. Keys are never shown. |

### Controls while streaming

| Input | Effect |
|---|---|
| Buttons, sticks, triggers, touchpad, motion | Sent to the host. Rumble, haptics and adaptive trigger effects come back to your DualSense. |
| **Options + Circle** together | End the stream and return to LanPlay. |
| PS button | Opens the system menu of the client PS5. It is not sent to the host. |

### Stream settings

| Setting | Choices | Default |
|---|---|---|
| Resolution | 720p, 1080p, 1440p (experimental), 2160p (experimental) | 1080p |
| Frame rate | 30 or 60 fps | 60 fps |
| Bitrate | 5, 10, 15, 20, 30, 40, 50, 75 or 100 Mbps | 15 Mbps |
| Video codec | H.265 or H.264. PS4 hosts always use H.264. | H.265 |
| Show stream statistics | On or Off | Off |
| Touchpad touch | On: finger positions are sent. Off: only while the touchpad is pressed. | Off |

1440p and 2160p are experimental: chiaki-ng offers at most 1080p for Remote
Play on a local network, and the host may refuse them. If a stream does not
start, go back to 1080p. *Touchpad touch* is off by default because some games
read a finger resting on the touchpad as a click.

Settings are saved in `/download0/lan_settings.json`. A missing or damaged
file falls back to the defaults.

## Troubleshooting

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
  enter it in the console's details.
- **Black screen or a decoder error.** Go back to 1080p and H.265 in the stream
  settings.
- **Reporting a bug.** LanPlay writes `/download0/debug.log`. While LanPlay is
  open, FTP shows it as
  `/mnt/sandbox/PPSA99720_000/download0/debug.log`. The log never contains registration keys or
  PINs. Do not share `lan_hosts.json`.

## Build from source

The build runs in Docker (Docker Desktop or OrbStack on macOS):

```bash
tools/lan/dev.sh
```

builds the app folder into `dist/PPSA99720/`, and

```bash
tools/lan/dev.sh test
```

runs the host unit tests. The first build downloads the pinned PS5 SDKs into
`.deps/`. See `docs/ARCHITECTURE.md` for the code map.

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
