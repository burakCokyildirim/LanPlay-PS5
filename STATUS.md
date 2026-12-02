# STATUS — LanPlay

**Active phase:** 01 — LAN spike: first frame from the other PS5
**Target:** v0.1.0 public release (LAN Remote Play, PS5 host) in ~7 working sessions.

## Phases

| # | Phase | Status | CP | Est. |
|---|---|---|---|---|
| 00 | Fork & reproducible build | ✅ | ✅CP | 0.5 session |
| 01 | LAN spike: first frame from the other PS5 | 🟡 | ✅CP | 1–2 sessions |
| 02 | LAN-first product shell (cloud off) | 🟡 | ✅CP | 1 session |
| 03 | Discovery & wake | 🟡 | ✅CP | 1 session |
| 04 | In-app registration (PIN + chiaki-ng import) | 🟡 | ✅CP | 1–2 sessions |
| 05 | Polish & v0.1.0 release | 🟡 | ✅CP | 1 session |

Legend: ⬜ not started · 🟡 in progress / partially verified · ✅ done · ⛔ blocked

## Human Setup

Needed before or during the phases. Claude cannot do these.

- [x] **H1 (phase 00):** Jailbroken PS5 boots into homebrew mode with an ELF loader, an FTP server on port 2121 (e.g. ftpsrv/etaHEN), and a homebrew loader that registers `/data/homebrew/PPSA*` folders (e.g. ShadowMountPlus). Note its IP → `export PS5_HOST=...`.
- [x] **H2 (phase 00):** Docker Desktop or OrbStack installed on the dev Mac; ~10 GB free.
- [ ] **H3 (phase 01):** ⚠️ chiaki-ng on the dev Mac is registered only to **PS5-JB (192.168.1.215, the jailbroken one)**. The stock console is **PS5-STOCK, MAC ae:f1:0c:36:5b:ca, 192.168.1.223** (seen in Standby via UDP 9302 discovery). Register PS5-STOCK in chiaki-ng too; no export needed, `chiaki-ini-to-hosts.py` now reads `~/Library/Preferences/com.chiaki.Chiaki.plist` directly. On a Mac/PC: install chiaki-ng, register the **stock** PS5 (Settings → System → Remote Play → Link Device, enter PIN), confirm streaming works there, then Settings → Export Settings → save as `secrets/chiaki-export.chiaki.ini`.
- [ ] **H4 (phase 01):** Run `python3 tools/lan/chiaki-ini-to-hosts.py secrets/chiaki-export.chiaki.ini` (add `--ip MAC=IP` if it reports a missing IP), then, **with LanPlay running on the PS5** (the `/download0` mount only exists then), `python3 tools/lan/ps5ftp.py push-hosts secrets/lan_hosts.json`.
- [ ] **H5 (phase 01+):** Stock PS5: Remote Play enabled for the user; Rest Mode → "Stay connected to the internet" + "Enable turning on PS5 from network" (needed for wake in phase 03). Both consoles wired or on 5 GHz.
- [ ] **H6 (phase 04):** Find the PSN account ID (base64) of the stock PS5 user, e.g. from chiaki-ng's PSN login. Only needed to test PIN registration without chiaki-ng.
- [ ] **H7 (phase 05):** Screenshots/video from the TV; prosperostore submission; community posts.
- [ ] **H8 (remote address):** Home router: DHCP reservation for the stock PS5, forward TCP+UDP 9295 and UDP 9296, 9297, 9302 to it; a public IPv4 or DDNS name (no CGNAT). For the test, the jailbroken PS5 on a phone hotspot.
- [ ] **H9 (Play over PSN):** Sign in on the phone with the stock PS5 user's PSN account (Remote Play on, a console name that is unique on the account). Test once with nanoDNS on the jailbroken PS5.

## Known issues / assumptions to verify

- ~~A1~~ resolved (phase 00): `/download0` is the PFS image `/user/download/<TITLE_ID>/download0.dat`; over FTP its files are at `/mnt/sandbox/<TITLE_ID>_000/download0/` only while the app runs. `pull-log`/`push-hosts` need LanPlay open.
- K1: The pinned ps5-opengl SDK 1.0.0 release (`blackbearreloaded/ps5-opengl`) was deleted from GitHub; `tools/fetch-opengl-sdk.sh` 404s on a fresh `.deps/`. Workaround: download `ps5-opengl-sdk-1.0.0.tar.gz` from the mirror `JVK3R/ps5-opengl` (release v1.0.0; sha256 matches the pin) into `.deps/ps5-opengl/`. Phase 05 CI needs a permanent fix.
- K2: Upstream CI never runs `make test`; the build image lacked `libcurl4-openssl-dev` (added to `Dockerfile.build`).
- A2: Cloud Play's bundled chiaki (`chiaki-cloud`) keeps the local Remote Play branches in `session.c`/`ctrl.c`/`takion.c`, but they diverge from upstream (session.c ~300 changed lines, takion.c ~460). LAN behaviour is unproven until phase 01.
- K3 (phase 01): The existing Cloud Play quality menu (2K/4K) has no effect on LAN streams; LAN is fixed at 1080p60 15 Mbps HEVC until the phase 05 stream settings view.
- K4 (phase 01): DualSense feedback in LAN streams. Findings from on-device logs: (a) the console streams strong 3 kHz haptic PCM while driving, but a DualSense opens in advanced mode where `scePadSetVibration` is silently ignored; compatible mode (2) made it buzz, and the fork's peak-based motor conversion turned engine texture into hard rumble on every throttle press. Fix: native haptics through the pad's vibration audio port (`src/pad_haptics.cpp`, advanced mode 1), chiaki-ng-style mean conversion as fallback. (b) Touch: the pad reports touches without click, yet the console read touches as touchpad clicks. Porting chiaki-ng's numbered one-event-per-packet feedback history did not fix it: our touch records are now bit-identical to chiaki-ng's, and chiaki-ng and Veyra have the same open bug (chiaki-ng#894, Veyra-NRVideo#279, GTA 6 on PS5/PS5 Pro; no known protocol fix, chiaki-ng PR #896 drops touches). Workaround: Settings "Touchpad touch" (default Off) sends contacts only while the touchpad is physically pressed, so a click keeps its position and a resting finger is never sent; On restores full touch. (c) Triggers: the console sent only the reset effect; ported `RP-PadProcNo: 3` and trace unhandled Takion data types. `scePadSetProcessPrivilege` returns -1 (trigger test row in Settings checks the pad side). User retest 2026-11-25: adaptive triggers and haptics OK; touch-as-click still there before the workaround; the workaround is not yet tested on device.
- A3: UDP broadcast discovery through the PS5 socket shim is unverified (phase 03 has a unicast fallback).

## Backlog (post v0.1)

- Internet Remote Play: a console's remote address (port forwarding, DDNS or a VPN) and Play over PSN (D-009: opt-in, signed in on the phone, DNS-over-HTTPS for Sony's names under nanoDNS). Neither tested on a console yet.
- PS4 host validation, HDR, 1440p/2160p validation, adaptive-trigger parity.
- Offer the LAN mode upstream to Cloud Play (see D-008).

## Son Oturum Notu / Session note
- 2026-11-22 · Phase 00 (⬜): Kit bootstrapped from Cloud Play @954e970. Next: run phase 00. Blockers: H1, H2.
- 2026-11-24 · Phase 00 (✅): Docker build + host tests green, deployed to PS5 (192.168.1.215), SMOKE pass (Cloud Play UI, setup-required state; user photo), log shows `http_server`/`pad_ready`. IV0000 content ID loads fine (no D-005 revert). A1 resolved, K1/K2 logged, chiaki-ng @43728af in `.deps/upstream/`. Next: phase 01. Blockers: H3, H4 (chiaki-ng export of the stock PS5).
- 2026-11-24 · Phase 01 (🟡): lan_hosts parser + tests, LanStreamClient (REMOTE_PLAY, 1080p60 15 Mbps HEVC, IDR), Settings "LAN" row (Cross starts host 0, Options+Circle stops back to Settings) — builds, tests green, deployed. Converter reads the macOS chiaki-ng plist. Next: user registers PS5-STOCK in chiaki-ng → generate + push lan_hosts.json → on-device SMOKE. Blockers: H3, H4.
- 2026-11-24 · Phase 01 (🟡): SMOKE pass from the user — stock PS5 home screen, navigation, audio, Options+Circle stop and a second stream all work; user played a game. Fixes: HEVC DPB 16 for LAN (OVERSIZE_DECODE), per-packet session trace rate-limited (it evicted all useful log events). K3/K4 logged. Next: pull a log with LanPlay open (hosts_loaded/first_video_frame/quit STOPPED + K4 diagnostics), user secret-hygiene check, then CP commit. Blockers: PS5 FTP was down (connection refused), new build not deployed yet.
- 2026-11-25 · Phase 01 (🟡): User retest — adaptive triggers and vibration work (native haptics, PadProcNo, feedback history port). Touch still read as a click: same open bug upstream (K4b). Added Settings "Touchpad touch" (default Off: contacts only while pressed) with tests; deployed, not yet tested on device. Next: user checks touch in the game (and Astro's Playroom Controller Demo → Touch Pad if installed), then secret-hygiene check and CP commit. Blockers: none.
- 2026-11-28 · Phases 02-05 (🟡): all code merged on main. User SMOKE: 02+03 pass; 04 import pass and one PIN registration saved, wrong PIN per user (log evicted). 05, the self-host refusal, the exit prompt and Options+Triangle are not verified on device. 1440p/2160p fail to connect (cause unknown, log evicted); added /download0/sessions.log and a one-time 1080p fallback, untested on device. Next: reproduce 1440p, secret hygiene check (01, 04), D-005. Blockers: user decisions for the public release.
- 2026-11-28 · Phase 05 (🟡): 1440p reproduced on device. The console itself ends the session: "Nagare did not init! AvCap failed to initialize video: [InitResult:-6]" (no display attached to it at the time, 2160p not tried). The one-time 1080p fallback worked: first frame about 17 s after start. sessions.log, wake-and-play and the Settings view work on device. D-005 locked: LanPlay, PPSA99720. Personal identifiers scrubbed from the tree. Next: secret hygiene check (user), public snapshot, announcement text approval.
- 2026-11-29 · Phase 05 (🟡): public repo burakCokyildirim/LanPlay-PS5 (clean history); user reported the secret hygiene check clean; K1 fixed for CI (SDK mirror); v0.1.0 tagged there. Next: device checks (exit prompt, PS chord, self-host refusal, error screen, 720p), install test of the release zip, announcement. Blockers: announcement text approval.
- 2026-11-29 · Phase 05 (🟡): LanPlay icon, visual README and v0.1.1 published on LanPlay-PS5. Release zip not installed on a device yet. Next: device checks, announcement by the user. Blockers: none.
- 2026-12-02 · Backlog (🟡): PIN on the PS5, opt-in HDR, PS4 host fixes merged; internet play and PSN sign-in merged but compiled out (D-002 locked, D-009 open). v0.2.0-beta.1 published as pre-release; nothing of it tested on a console. Next: device tests, D-002/D-009 decision. Blockers: user decision.
- 2026-12-02 · Backlog (🟡): D-009 rejected by the user (no PSN sign-in on the jailbroken PS5); PSN internet play and the phone page's PSN sign-in removed. Added a console's remote address, chiaki-ng's manual remote connection (port forwarding, DDNS or VPN): discovery probes it when the console is quiet on the LAN, Cross wakes and streams through it, the address never reaches the log. Review fixes: LAN first until discovery hears the console, a new DDNS answer forgets the old address, no address on the loading screen, hex IPs are not names. Host tests, web test and PS5 build green; nothing tested on a console. v0.2.0-beta.2 pre-release. Next: hotspot test (H8), device checks of the beta features. Blockers: none.
- 2026-12-02 · Backlog (🟡): The user approved LanPlay's own opt-in PSN sign-in, done on the phone (D-002 amended, D-009 approved). Play over PSN is back: always built, off by default, sign-in on the setup page (address and QR in Settings), one file `lan_psn.json` that sign-out deletes. Under nanoDNS, LanPlay resolves only Sony's names over DNS-over-HTTPS (getaddrinfo wrap). An Offline console tries its remote address, then PSN, then the LAN. Host tests, web test and PS5 build green; nothing tested on a console. v0.2.0-beta.3 pre-release. Next: device tests H8, H9. Blockers: none.
- 2026-12-02 · Release (🟡): v0.2.0 published as the latest release at the user's request (the beta.1–3 content). Nothing new in 0.2 was tested on a console; README and the release notes name v0.1.1 as the last tested build. Next: device tests H8, H9 and the beta checks. Blockers: none.
