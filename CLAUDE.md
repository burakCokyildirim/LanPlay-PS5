# LanPlay — CLAUDE.md

LanPlay is a homebrew app for a **jailbroken PS5** that acts as a **Remote Play client** for another, stock PS5 (or PS4) on the same LAN. It is a fork of [Cloud Play](https://github.com/tertiumndatur/ps5-cloud-play), which already solved the hard PS5 parts: toolchain, VideoDec2 hardware decode, AGC zero-copy presentation, DualSense input, sockets, UI. Our work is the LAN path: hosts, registration, discovery/wake, and a LAN-first UI.

Workflow: this repo follows the phase-runner convention. Always start from `STATUS.md`, load only the active `docs/phases/phase-XX.md`, respect `docs/DECISIONS.md`.

## Commands

| Task | Command |
|---|---|
| Build app folder (dist/PPSAxxxxx/) | `tools/lan/dev.sh` (macOS/any) or `make app` (Linux with clang-18) |
| Host unit tests | `tools/lan/dev.sh test` |
| Build + FTP deploy to PS5 | `tools/lan/dev.sh deploy` (needs `PS5_HOST`) |
| Remove dev build from PS5 | `tools/lan/dev.sh undeploy` |
| Pull on-console log | `python3 tools/lan/ps5ftp.py pull-log` → `build/logs/latest.log` |
| List app data dir on PS5 | `python3 tools/lan/ps5ftp.py ls` |
| Shell in build container | `tools/lan/dev.sh shell` |

Slash commands: `/ps5-build`, `/ps5-deploy`, `/ps5-log`, `/smoke`.

## The console loop (human in the loop)

Claude cannot press buttons on the PS5 or see the TV. Every on-device check goes:
1. Claude builds and deploys.
2. Claude asks the user to launch LanPlay (and, if needed, act on the target PS5) and describes exactly what to look for.
3. The user replies `SMOKE: pass` or `SMOKE: fail <what they saw>`.
4. Claude pulls `debug.log` and checks the log events listed in the phase file.
Never claim an on-device criterion passed without the user's SMOKE reply. Record it as Human-verify in `STATUS.md` if the user is away.

## Hard rules

- **Secrets:** `secrets/` and any `lan_hosts.json` hold Remote Play registration keys. Never read, print, log, or commit them. In code, never pass `regist_key`, `rp_key`/`morning`, PINs or PSN account IDs to `app_log`. Responses from the setup HTTP server never echo keys.
- **Vendored code:** do not edit `third_party/` or `vendor/` unless the path is listed in `docs/VENDOR_PATCHES.md` (a hook enforces this). Prefer app-side code in `src/`. Upstream chiaki-ng is the reference for any LAN-path fix.
- **Upstream mergeability:** add new files (`src/lan_*.cpp`, `include/lan_*.hpp`) instead of rewriting Cloud Play files. Touch `main.cpp` and cloud files only where wiring requires it, with small diffs. Cloud features are compiled out with `LANPLAY_ENABLE_CLOUD=0` (phase 02), not deleted.
- **PS5 runtime limits:** no `thread_local` (the payload runtime's TLS support is incomplete); no blocking network or disk I/O on the UI/render thread; worker threads via `chiaki_thread` or the existing patterns; sockets go through the `src/ps5_sockets.c` shim; memory comes from the existing allocator, so don't add a second allocator.
- **Chiaki ABI:** create and configure sessions only via the exported `_ex` helpers (`chiaki_session_new_ex`, `chiaki_session_set_video_sample_cb_ex`, `chiaki_session_set_event_cb_ex`, `chiaki_session_set_audio_sink_ex`, ...) exactly as `src/cloud_stream_client.cpp` does. The inline setters are unsafe across the library ABI boundary.
- **EGL/AGC handoff order:** UI releases EGL before the AGC presenter takes video output, and reopens after the stream ends. Copy the sequence used for cloud streams; don't invent a new one.
- **Scope:** only what the active phase lists. Discoveries go to `STATUS.md` (Known issues / Backlog).

## Conventions

- C++20 for app code, C11 for C shims. New files start with `// SPDX-License-Identifier: GPL-3.0-or-later`.
- Namespace: new code lives in `namespace lanplay`. Existing `cloudplay` code keeps its namespace.
- Logging: `app_log("lan", "<event>", value)`; event names are snake_case and listed in the phase file when they are acceptance evidence.
- Persistent data lives under `/download0/` via `storage_io` atomic writes (`lan_hosts.json`, `lan_settings.json`).
- English for code, comments, docs and commit messages. UI strings: English for v0.1 (international homebrew audience).
- Commits: `feat(phase-N): ...`, `fix(phase-N): ...`, `chore(phase-N): ...`, grouped logically.

## Where things are

See `docs/ARCHITECTURE.md` for the code map, the chiaki LAN APIs, the `lan_hosts.json` schema and ports. On-device test steps are in `docs/TESTING.md`.

## Environment

- `PS5_HOST` — jailbroken PS5 IP (FTP server on `FTP_PORT`, default 2121).
- `TARGET_PS5_HOST` — stock PS5 IP (only for notes/logs, never required by code).
- Build runs in Docker (`linux/amd64`) on macOS; first build downloads pinned SDKs into `.deps/` (git-ignored).
