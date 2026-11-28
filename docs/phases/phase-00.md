# Phase 00 — Fork & reproducible build ✅CP

## Amaç / Goal
Our fork builds reproducibly on the dev Mac, installs on the jailbroken PS5 as its own title next to any Cloud Play install, launches, and we can read its log over FTP.

## Bloklayan / Blocker
- STATUS.md Human Setup **H1** (jailbroken PS5 with FTP 2121 + homebrew loader) and **H2** (Docker).
- `PS5_HOST` exported in the shell Claude runs in.

## Kapsam / Scope
1. Confirm `bootstrap.sh` results: remote `upstream` points at Cloud Play, `sce_sys/param.json` has `titleId` PPSA99720, `titleName` "LanPlay (dev)", `.gitignore` includes `secrets/`.
2. `tools/lan/dev.sh` → first build (downloads into `.deps/`; may take a while). Fix only environment issues (Docker platform, permissions, missing tools in `Dockerfile.build`). Don't touch app code.
3. `tools/lan/dev.sh test`.
4. `tools/lan/dev.sh deploy` → SMOKE request: launch "LanPlay (dev)" from the home screen. Cloud Play's UI is expected; it will show missing-token/setup state. That's fine.
5. Find the FTP path behind `/download0`: `python3 tools/lan/ps5ftp.py ls` (default guess), else explore with `ls /user/download`, `ls /user/app`, etc. Update `DEFAULT_APPDATA_TEMPLATE` in `tools/lan/ps5ftp.py`, assumption A1 in STATUS.md, and the paths table in `docs/ARCHITECTURE.md`.
6. `python3 tools/lan/ps5ftp.py pull-log` and confirm the log is from this launch.
7. Clone the reference chiaki-ng at the pinned commit into `.deps/upstream/chiaki-ng` (`git clone https://github.com/streetpea/chiaki-ng .deps/upstream/chiaki-ng && git -C .deps/upstream/chiaki-ng checkout 43728af`). Phase 01 needs it for diffs.

## Kapsam DIŞI / Out of scope
Any LAN code, UI or branding changes beyond `param.json`, renaming namespaces/macros (`CLOUDPLAY_PS5` stays), CI changes.

## Kabul kriterleri / Acceptance criteria
- [ ] `tools/lan/dev.sh` exits 0 and `dist/PPSA99720/eboot.bin` + `dist/PPSA99720/sce_sys/param.json` exist.
- [ ] `tools/lan/dev.sh test` passes.
- [ ] Deploy output confirms `eboot.bin` and `param.json` are listed on the PS5.
- [ ] Human-verify: the "LanPlay (dev)" tile appears and the app opens to the Cloud Play UI without crashing (`SMOKE: pass`).
- [ ] `build/logs/latest.log` contains `http_server` and `pad_ready` events from this launch.
- [ ] The FTP app-data path is recorded (script default + ARCHITECTURE.md + A1 resolved).
- [ ] If the `IV0000` content-ID prefix breaks loading, revert to the upstream `UP9000` prefix and note it under D-005.

## ✅CP
Build + deploy + SMOKE + log pull, then commit: `chore(phase-0): reproducible docker build, dev title id, log access`.
