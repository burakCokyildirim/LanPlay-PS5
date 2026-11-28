# Architecture — LanPlay

## Upstreams

| Component | Pin | Notes |
|---|---|---|
| Cloud Play (base fork) | `tertiumndatur/ps5-cloud-play@954e970` (2026-10-22) | remote `upstream` |
| Bundled chiaki (`third_party/chiaki-cloud`) | copied by Cloud Play from chiaki-ngc | AGPL-3.0-only-OpenSSL |
| chiaki-ng (reference only) | `streetpea/chiaki-ng@43728af` (2026-11-03) | clone to `.deps/upstream/chiaki-ng` for diffs |

## Build pipeline (unchanged from upstream)

`make app` → `tools/build.sh Folder`:
1. Restores pinned PS5 payload SDK, PacBrew sysroot (SDL2, curl, OpenSSL, Opus, ...) and ps5-opengl into `.deps/`.
2. Builds `libchiaki.a` for PS5 (`tools/build-chiaki-ps5.sh`), json-c, emutls.
3. Compiles **every** `src/**/*.{c,cc,cpp}` (new files are picked up automatically) with `prospero-clang18`, links with lld, converts to a PS5 FSELF.
4. Assembles `dist/<TITLE_ID>/` (`eboot.bin`, `sce_sys/param.json`, assets). `tools/deploy.sh` uploads it to `/data/homebrew/<TITLE_ID>` over FTP.

Title metadata comes only from `sce_sys/param.json` (`titleId`, `contentId`, `titleName`).

## Code map (upstream files you will touch or copy from)

| File | Role | LanPlay use |
|---|---|---|
| `src/main.cpp` (~1.1k lines) | Startup, view state machine (`View::Catalog/Settings/Tokens/Resolves/Stream`), input loop, stream lifecycle, EGL↔AGC handoff | Add LAN views and start `LanStreamClient`; gate cloud views (phase 02) |
| `src/cloud_stream_client.cpp` | Session worker: provision → `ChiakiConnectInfo` → `chiaki_session_*_ex` → join; video/audio/haptics sinks; controller state; stats | **Template** for `src/lan_stream_client.cpp` (drop provisioning) |
| `src/ps5_video_decoder.cpp` | VideoDec2 H.264/HEVC decode | Reuse as-is |
| `src/native_agc_present.cpp` | AGC zero-copy presenter | Reuse as-is |
| `src/radio_input.cpp` | DualSense → `ChiakiControllerState`, rumble, triggers | Reuse; exit chord is Options+Circle |
| `src/radio_ime.cpp` | Native on-screen keyboard | Manual IP / PIN entry |
| `src/credential_http.cpp` | LAN setup HTTP server (port 9055), JSON POST receiver | Phase 04 "Add console" page |
| `src/storage_io.cpp` | Atomic file IO under `/download0/` | `lan_hosts.json`, `lan_settings.json` |
| `src/app_log.cpp` | Appends events to `/download0/debug.log` (128 KiB cap) | `app_log("lan", ...)` |
| `src/ps5_sockets.c` | BSD socket API → `sceNet*` shim | Discovery/regist sockets go through it |
| `src/cloud_ui_view.cpp`, `src/gfx/*`, `src/ui/*` | ps5-homebrew-ui "Paper" rendering | Consoles page, settings rows |

## Chiaki LAN APIs (already compiled into libchiaki.a)

- **Session:** `ChiakiConnectInfo` with `service_type = CHIAKI_SERVICE_TYPE_REMOTE_PLAY` (0), `host`, `ps5`, `regist_key[16]`, `morning[16]`, `video_profile`, `enable_dualsense`, `video_recovery_mode`. Cloud fields stay zero. Local branches in `session.c` are gated by `chiaki_service_type_is_cloud()`.
- **Registration:** `chiaki_regist_start(&regist, &log, &info, cb, user)` with `ChiakiRegistInfo{ target=CHIAKI_TARGET_PS5_1, host, broadcast=false, psn_account_id[8], pin }`; the callback delivers `ChiakiRegisteredHost` (`rp_regist_key`, `rp_key`, `server_mac`, `server_nickname`).
- **Discovery:** `chiaki_discovery_service_init` (periodic, with hosts callback) or `chiaki_discovery_init` + `chiaki_discovery_send` for unicast probes. PS5 discovery port 9302 (UDP), PS4 987.
- **Wake:** `chiaki_discovery_wakeup(log, NULL, host, credential, ps5)` where `credential = strtoull(regist_key_ascii, NULL, 16)`, the same as chiaki-ng's `sendWakeup`.
- **Events to log/handle:** `CHIAKI_EVENT_CONNECTED`, `CHIAKI_EVENT_QUIT` (`chiaki_quit_reason_string()`), `CHIAKI_EVENT_LOGIN_PIN_REQUEST` (target user has a login passcode, so call `chiaki_session_set_login_pin`), `CHIAKI_EVENT_NICKNAME_RECEIVED`.

Ports the stock PS5 uses: 9295 TCP/UDP (session/ctrl/regist), 9296 UDP (stream), 9297 UDP (senkusha/MTU), 9302 UDP (discovery).

## Key mapping from desktop chiaki-ng

| chiaki-ng `RegisteredHost` | `ChiakiConnectInfo` | Notes |
|---|---|---|
| `rp_regist_key` (16 B) | `regist_key` | ASCII hex, NUL-padded; also the wake credential |
| `rp_key` (16 B) | `morning` | binary |
| `target` | `ps5 = target >= 1000000` | PS5_1 = 1000100 |
| `server_mac` | — | host identity for discovery matching |

## `lan_hosts.json` (v1) — `/download0/lan_hosts.json`

```json
{
  "version": 1,
  "hosts": [
    {
      "nickname": "PS5-123",
      "mac": "aa:bb:cc:dd:ee:ff",
      "target": 1000100,
      "ps5": true,
      "host": "192.168.1.50",
      "regist_key_hex": "<32 hex chars>",
      "rp_key_hex": "<32 hex chars>",
      "rp_key_type": 0
    }
  ]
}
```
Producers: `tools/lan/chiaki-ini-to-hosts.py` (phase 01), in-app registration/import (phase 04). Consumers must validate lengths and must never log the key fields.

## `lan_state.json` (v1) — `/download0/lan_state.json`

UI state per console, kept out of `lan_hosts.json` so the key file is never rewritten for UI changes. Hosts are matched by MAC; newest first, at most 64 entries.

```json
{"version": 1, "hosts": [{"mac": "aa:bb:cc:dd:ee:ff", "last_used": 1764000000}]}
```
`last_used` is Unix time (seconds) of the last stream start from the Consoles page. Code: `src/lan_state.cpp`.

## Build flag `LANPLAY_ENABLE_CLOUD`

`make app` builds the LAN-only app (default `0`): Consoles, Settings (stream statistics, touchpad touch, trigger test) and About pages; no catalog fetch, cover downloader, PSN token/DNS-resolve gating or Cloud Play setup server. `make app LANPLAY_ENABLE_CLOUD=1` (or `tools/lan/dev.sh app LANPLAY_ENABLE_CLOUD=1`) adds the Games, PSN Tokens and DNS Resolves pages and the cloud stream back. Cloud sources stay in the tree and compile in both builds (D-007).

## On-console paths

| Path | What |
|---|---|
| `/data/homebrew/<TITLE_ID>/` | Deployed app folder (FTP) |
| `/download0/` (app view) ↔ FTP: `/mnt/sandbox/<TITLE_ID>_000/download0/` **only while the app runs** (verified phase 00). On disk it is the PFS image `/user/download/<TITLE_ID>/download0.dat`. | `debug.log`, `settings.json`, `lan_hosts.json`, `lan_state.json`, `lan_settings.json` |

## Setup page endpoints (phase 04)

Served by the setup HTTP server (port 9055, one connection at a time). Request bodies are JSON (`Content-Type: application/json`), at most 64 KiB and 8 levels deep. Error bodies are `{"status":"<code>","message":"<English text>"}`; no response ever contains a key, the PIN or the account ID. Building blocks: `include/add_console_page.hpp`, `include/lan_host_import.hpp`, `include/lan_regist.hpp`.

| Endpoint | Body | Success | Errors |
|---|---|---|---|
| `GET /` | — | `add_console_page()` (text/html) | — |
| `GET /consoles` | — | 200 `consoles_json(hosts, discovered)`: `{"registered":[{nickname,mac,host,ps5}],"discovered":[{nickname,mac,host,ps5,state}]}` | — |
| `POST /regist` | `{"host":"192.168.1.50","pin":"12345678","psn_account_id":"<base64, 8 bytes>"}` → `parse_regist_request()` | 202 `{"status":"started","message":...}` after `LanRegistWorker::start()` returns `Started` | 400/413 `validation_error_json()`; 409 `busy` (`Busy`) or `already_registered` (`AlreadyRegistered`, message from `status()`); 500 `start_failed` (`Failed`) |
| `GET /regist/status` | — | 200 `regist_status_json(worker.status())`: `{"state":"idle|running|saving|done|failed|canceled","message":...}` | — |
| `POST /hosts/import` | lan_hosts.json v1 document, 1–16 hosts, all-or-nothing → `parse_hosts_import()` | 200 `import_result_json(merge)`: `{"status":"imported","added":n,"updated":m,"message":...}` | 400/413 `validation_error_json()`; 400 `too_many_hosts` when the merge would exceed 32 consoles |

Registration flow: the UI loop calls `worker.poll()` every frame; when it returns a host, merge it with `merge_hosts_by_mac()`, write `lan_hosts.json` atomically, then `worker.report_saved(ok, merge.updated > 0)` (state `saving` → `done`/`failed`), toast "Console added: <nickname>" and refresh Consoles. The page polls `/regist/status` every 0.8 s while the state is `running` or `saving`. Failure messages come from `RegistLogScanner`, which classifies chiaki's regist log lines (wrong/expired PIN = reason 0x80108b09; refused search = Link Device screen closed; no answer = unreachable; 0x80108b02 account rejected; 0x80108b10 busy). "Already registered" is an app-side check by IP before the PIN is used; a MAC that is already registered is updated in place.

ABI note: `libchiaki.a` is built with `-DCHIAKI_PS5=1`, app code is not, so `ChiakiStopPipe` is 20 bytes inside the library and 8 bytes in app translation units. Structs that embed it (`ChiakiRegist`, `ChiakiDiscoveryThread`, `ChiakiCtrl`, `ChiakiTakion`, `ChiakiSession`) must not be allocated with the app's `sizeof`: `LanRegistWorker` keeps `ChiakiRegist` in oversized opaque storage and never reads its fields.
