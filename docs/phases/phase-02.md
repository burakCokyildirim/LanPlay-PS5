# Phase 02 — LAN-first product shell (cloud off) ✅CP

## Amaç / Goal
LanPlay opens straight to a "Consoles" page listing registered hosts, streams from there, and contains no reachable cloud/PSN flow in the default build.

## Bloklayan / Blocker
- Phase 01 ✅. Decision D-007 (locked).

## Kapsam / Scope
1. Build flag `LANPLAY_ENABLE_CLOUD` (default 0) via `APP_DEFINITIONS` in the Makefile. With 0: no catalog fetch, no cover downloader, no PSN token/DNS-resolve gating, no Cloud views in navigation. Keep cloud files compiling with 1 (CI doesn't need to build both. A local `LANPLAY_ENABLE_CLOUD=1` build check is enough).
2. New view `View::Consoles` (default startup view): one card per `LanHost` (nickname, IP, PS5/PS4 badge, "last used"). Cross = stream, Square = details (IP, MAC; keys never shown). Empty state text: "No consoles yet. Open http://<PS5_IP>:9055 on your phone to add one." (page itself lands in phase 04).
3. Remove the temporary Settings-row entry from phase 01.
4. Branding: `titleName` "LanPlay (dev)" stays until D-005. App header/footer text, an About view with attribution (Cloud Play, chiaki-ng, chiaki-ngc, ps5-homebrew-ui, ProsperoLight, ps5-opengl) and the unofficial/not-affiliated disclaimer.
5. `last_used` per host persisted in `/download0/lan_state.json` (not in `lan_hosts.json`, so key files are never rewritten for UI state).

## Kapsam DIŞI / Out of scope
Discovery/wake, registration, stream quality settings, icon artwork, README.

## Kabul kriterleri / Acceptance criteria
- [ ] Default build: `rg -n "CloudCatalogClient|CloudCoverDownloader" src/main.cpp` shows these only inside `#if LANPLAY_ENABLE_CLOUD` blocks.
- [ ] `tools/lan/dev.sh test` passes; a local `LANPLAY_ENABLE_CLOUD=1` build also succeeds.
- [ ] Human-verify: fresh launch shows Consoles with the imported host within ~3 s; streaming from the card works; About view is readable.
- [ ] Log from a launch contains no `catalog_*`, `provision_*` or PSN/DNS events.
- [ ] Human-verify: with `lan_hosts.json` removed (`ps5ftp.py rm-hosts`, ask first), the empty state appears and nothing crashes. Re-push hosts afterwards.

## ✅CP
Commit(s): `feat(phase-2): consoles page as default view`, `chore(phase-2): compile out cloud features`.
