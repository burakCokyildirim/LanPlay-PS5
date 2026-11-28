# Phase 01 — LAN spike: first frame from the other PS5 ✅CP

**This phase decides the project.** If a local session can't reach video here, stop and reassess (see Kill criteria).

## Amaç / Goal
With registration keys imported from desktop chiaki-ng, LanPlay starts a local Remote Play session to the stock PS5 and shows its home screen with working controller and audio.

## Bloklayan / Blocker
- Phase 00 ✅.
- Human Setup **H3**, **H4** (`lan_hosts.json` uploaded) and **H5** (stock PS5 on, or in Rest Mode with network wake).

## Kapsam / Scope
1. `include/lan_hosts.hpp`, `src/lan_hosts.cpp` (`namespace lanplay`): load and validate `/download0/lan_hosts.json` v1 (schema in ARCHITECTURE.md) into `struct LanHost { nickname, mac[6], target, ps5, host, regist_key[16], morning[16] }`. Reject wrong lengths. Never log key fields. Host unit test added to the `make test` target (parser only, no chiaki).
2. `include/lan_stream_client.hpp`, `src/lan_stream_client.cpp`: modelled on `CloudStreamClient` (same threading, decoder init/release, Opus sink, haptics sink, controller forwarding, stats, stop/join, EGL↔AGC handoff hooks) **without** provisioning. Build `ChiakiConnectInfo`: `service_type = CHIAKI_SERVICE_TYPE_REMOTE_PLAY`, `host`, `ps5`, `regist_key`, `morning`, `enable_dualsense = ps5`, `video_profile` 1920×1080 @ 60, 15000 kbps, H.265 for PS5 (H.264 for PS4), `video_profile_auto_downgrade = true`, `video_recovery_mode = IDR`. Handle `CHIAKI_EVENT_QUIT` (log `chiaki_quit_reason_string`) and `CHIAKI_EVENT_LOGIN_PIN_REQUEST` (log + end session cleanly; PIN UI is backlog).
3. Minimal entry point in `main.cpp`: if `lan_hosts.json` loaded, show one extra row on the Settings view: "LAN: <nickname>". Cross starts `LanStreamClient` for host 0 and switches to `View::Stream`. The LAN path must not require PSN tokens, DNS resolves or nanoDNS.
4. Log events (`app_log("lan", ...)`): `hosts_loaded` (count), `session_init`, `session_start`, `connected`, `first_video_frame`, `quit` (reason code + string), `session_joined`.

## Kapsam DIŞI / Out of scope
Discovery, wake, registration, new pages/branding, stream settings UI, cloud gating changes beyond "LAN path doesn't need them", multi-host selection.

## Debug playbook (if no video)
1. Read the `quit` reason. `SESSION_REQUEST_*` → HTTP 9295 request/auth (keys, target version); `CTRL_*` → ctrl handshake; `STREAM_CONNECTION_*` → takion/senkusha.
2. Use the `chiaki-protocol` subagent to diff the local-path code in `third_party/chiaki-cloud/lib/src/{session,ctrl,takion,senkusha,streamconnection}.c` against `.deps/upstream/chiaki-ng/lib/src/` and identify cloud-fork changes that affect `REMOTE_PLAY`.
3. Port the minimal upstream fix via `docs/VENDOR_PATCHES.md` (policy D-006).
4. Rule out environment issues: confirm desktop chiaki-ng streams with the same keys; target awake; both consoles on the same subnet.

## Kill criteria
After two working sessions of the playbook without reaching `connected`, stop: set phase ⛔, write findings to STATUS.md, and add a ❓ decision in DECISIONS.md (options: deeper vendor port from upstream chiaki-ng lib, or abandon in favour of the Linux + desktop chiaki-ng route).

## Kabul kriterleri / Acceptance criteria
- [ ] `make test` passes, including the new `lan_hosts` parser tests (valid file, wrong key length, missing host IP).
- [ ] Human-verify: the stock PS5's home screen is visible on the jailbroken PS5's TV; D-pad/Cross navigate it; audio plays.
- [ ] Human-verify: Options+Circle ends the stream and returns to the UI; a second stream starts without relaunching the app.
- [ ] Log shows `hosts_loaded`, `connected`, `first_video_frame` and a `quit` with reason STOPPED for the user-ended session.
- [ ] Secret hygiene check from TESTING.md, run by the user: no key material in the log.
- [ ] Notes in STATUS: perceived latency, stats-overlay FPS/packet loss if the overlay is on.

## ✅CP
Commit: `feat(phase-1): local remote play session from imported chiaki-ng keys`.
