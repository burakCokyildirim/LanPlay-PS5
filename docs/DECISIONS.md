# DECISIONS

✅ = locked (change only with user approval; strike through the old text and add the new one, dated). ❓ = open (a phase that depends on it must stop and ask).

## ✅ D-001 · Base: fork Cloud Play, not chiaki-ng from scratch
2026-11-22. Cloud Play already ships PS5 toolchain/build, VideoDec2 + AGC zero-copy video, Opus/SDL audio, DualSense mapping, socket shim, on-screen keyboard and UI kit, and its bundled chiaki library compiles `regist.c`, `discovery.c`, `discoveryservice.c` and the local branches of `session.c`. Porting chiaki-ng's Qt client would mean redoing all of that. Pinned upstream: `tertiumndatur/ps5-cloud-play@954e970` (2026-10-22). Remote `upstream` stays configured for merges.

## ✅ D-002 · v0.1 scope: LAN only, PS5 host first
2026-11-22. One registered or imported stock PS5 on the same LAN, 720p/1080p at 60 fps, H.265 default. PS4 hosts may work but aren't release-blocking. ~~No internet play, no PSN sign-in on the jailbroken PS5.~~
2026-12-02 (user): no PSN sign-in in the PS5's system settings; LanPlay may keep its own opt-in PSN sign-in, done on the phone.

## ✅ D-003 · License and monetization
2026-11-22. App code GPL-3.0-or-later. Bundled chiaki is AGPL-3.0-only (+OpenSSL exception), so the shipped binary is effectively AGPL: the repo is public at release and every release links its exact source. No paid tier. Optional donation link (Ko-fi/GitHub Sponsors). The value for us is reputation and reach in the PS5 homebrew scene, not direct revenue.

## ✅ D-004 · Registration path order
2026-11-22. Phase 01 uses keys imported from desktop chiaki-ng (`tools/lan/chiaki-ini-to-hosts.py` → `lan_hosts.json` over FTP), so the stream path is proven before any registration UI exists. Phase 04 adds PIN registration and browser-side `.ini` import through the existing setup HTTP server (port 9055).

## ✅ D-005 · Public name and final title ID
2026-11-28 (user): public name **LanPlay**, title ID **PPSA99720** stay.
Dev identity: name "LanPlay (dev)", `titleId` PPSA99720, `contentId` IV0000-PPSA99720_00-LANPLAYPS5000000. Before the phase 05 release: pick the public name (no Sony trademarks such as "PlayStation" or "Remote Play" in the name) and confirm the title ID doesn't collide with existing homebrew (check prosperostore listings). **Blocks phase 05 only.**

## ✅ D-006 · Vendor patch policy
2026-11-22. `third_party/` and `vendor/` are read-only by default. A patch is allowed only after its path and reason are listed in `docs/VENDOR_PATCHES.md`, and it should port the equivalent upstream chiaki-ng code rather than invent a fix. Enforced by `.claude/hooks/guard-vendor.py`.

## ✅ D-007 · Cloud features: compile out, don't delete
2026-11-22. Phase 02 introduces `LANPLAY_ENABLE_CLOUD` (default 0). Cloud UI, catalog fetch, cover downloader, PSN token gating and nanoDNS checks are excluded from the default build. The files stay to keep upstream merges cheap (decoder/presenter fixes flow in).

## ❓ D-008 · Long-term: stay a fork or upstream LAN mode into Cloud Play
Not blocking. Revisit after v0.1 feedback. Upstreaming widens reach and shares maintenance; staying a fork keeps product control.

## ✅ D-009 · Internet play (PSN hole punching)
~~2026-11-30. Conflicts with D-002 ("No internet play, no PSN sign-in on the jailbroken PS5"), so it needs the user's decision before it is switched on. The code is in the tree and compiled out by default (`LANPLAY_ENABLE_INTERNET=0`). Open points: whether a PSN sign-in on a jailbroken console is acceptable (account risk, tokens on disk), and whether internet play is in scope at all. **Blocks** turning the flag on by default and wiring the sign-in into the setup page of a release.~~
~~2026-12-02 (user): rejected. PSN sign-in on the jailbroken PS5 is ruled out; remote play uses port forwarding or a VPN. The `LANPLAY_ENABLE_INTERNET` code (internet play, the phone page's PSN sign-in, `lan_account.json`) is removed; a console's remote address (README "Play away from home") takes its place. The chiaki-ng ports in `third_party/` stay.~~
2026-12-02 (user): approved as "Play over PSN (experimental)". Always built, no build flag; a Settings row turns it on, default Off. Off, LanPlay never contacts Sony and stores nothing; switching it off signs out and deletes the token file. The PSN sign-in is LanPlay's own and happens only on the phone page (Sony's sign-in with chiaki-ng's authorize URL, client and scopes; the PS5 exchanges the code of the pasted `https://remoteplay.dl.playstation.net/remoteplay/redirect` address), never in the PS5's system settings. One file, `/download0/lan_psn.json`, written only after opt-in, keeps the tokens and the account ID; it is never logged or served, and the same sign-in fills in the account ID for PIN registration. When the console's DNS blocks Sony (nanoDNS), LanPlay resolves only Sony's names itself over DNS-over-HTTPS (1.1.1.1, then 8.8.8.8) and leaves the system DNS alone. A console that is Offline on the LAN streams through its remote address when it has one, else over PSN (PS5 only, after a confirmation), else over the LAN. README "Play over PSN (experimental)".
