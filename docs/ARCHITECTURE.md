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
- **Registration:** `chiaki_regist_start(&regist, &log, &info, cb, user)` with `ChiakiRegistInfo{ target, host, broadcast=false, psn_account_id[8], pin }`; the callback delivers `ChiakiRegisteredHost` (`rp_regist_key`, `rp_key`, `server_mac`, `server_nickname`).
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

## Registration target (`lan_console_target`)

A discovered PS5 registers as `PS5_1`, a discovered PS4 by its `system-version` (8.00+ `PS4_10`, 7.00+ `PS4_9`, unknown `PS4_10`). PS4 software older than 7.00 needs an online ID and is refused. An address nobody discovered is tried as `PS5_1` first; if the console does not answer the search (so no PIN was sent), once more as `PS4_10`. Discovery broadcasts to both 9302 (PS5) and 987 (PS4).

## HDR streams (experimental, `"hdr"` in `lan_settings.json`)

PS5 hosts with H.265 only: `CHIAKI_CODEC_H265_HDR`, VideoDec2 profile 2 (Main10), `native_agc_present_main10` and the BT.2020 PQ scanout format. The app title must keep bit `0x20000000` of `attribute` in `param.json`. No static HDR metadata is sent to the TV. The loading screen already runs in HDR, so the display is checked (`sceVideoOutGetOutputStatus`, up to 3 s) before the console is asked for HDR. Each step back is logged as `hdr_fallback after=<stage>` and taken once per stream: `decoder`, `presenter`, `display`, `session` (refused), `colour` (10-bit but not PQ, read from the SPS) or `decode` (180 frames without a picture). An 8-bit answer is shown through the NV12 SDR path. Closing the presenter restores the default output mode before the UI reopens.

## `lan_account.json` (v1) — `/download0/lan_account.json`

Only in `LANPLAY_ENABLE_INTERNET=1` builds, and written only when the user ticks "Remember" at the PSN sign-in; the default build neither reads nor writes it. Treat it like `lan_hosts.json`: never log or print it.

```json
{"version": 1, "psn_account_id": "<base64, 8 bytes>"}
```

## Build flag `LANPLAY_ENABLE_CLOUD`

`make app` builds the LAN-only app (default `0`): Consoles, Settings (stream statistics, touchpad touch, trigger test) and About pages; no catalog fetch, cover downloader, PSN token/DNS-resolve gating or Cloud Play setup server. `make app LANPLAY_ENABLE_CLOUD=1` (or `tools/lan/dev.sh app LANPLAY_ENABLE_CLOUD=1`) adds the Games, PSN Tokens and DNS Resolves pages and the cloud stream back. Cloud sources stay in the tree and compile in both builds (D-007).

## Internet play (experimental, `LANPLAY_ENABLE_INTERNET`, default 0)

`make app LANPLAY_ENABLE_INTERNET=1` adds "Play over the internet" for a registered PS5 whose card is Offline (Triangle). It also needs the user's PSN opt-in. Order as in chiaki-ng's `StreamSession::ConnectPsnConnection`; D-009 is open.

| File | Role |
|---|---|
| `src/lan_psn_tokens.cpp` | `PsnTokenStore`: opt-in and tokens in `/download0/lan_psn.json`; `set_opt_in()`, `set_tokens(refresh, access, expiry)` |
| `src/lan_psn_auth.cpp` | Token refresh and account ID lookup, transport passed in |
| `src/lan_psn_connect.cpp` | `PsnConnector`: order, cancel and teardown on a worker thread, `PsnBackend`/`PsnLink` interfaces |
| `src/lan_psn_chiaki.cpp` | The interfaces over libchiaki |
| `src/lan_psn_log_filter.cpp` | Applied to every chiaki line of an internet session |
| `src/lan_internet_play.cpp` | Dialog on the Consoles page |
| `src/lan_net_defaults.cpp` | Linker wraps: CA bundle and IPv4 for holepunch's libcurl handles, `poll()` for libevent, a fallback for `getifaddrs` |
| `src/ps5_receive_timeout.c` | `SO_RCVTIMEO` for the socket shim (STUN) |

The UI keeps EGL while the control hole is punched; only a finished link enters the AGC handoff (`LanStreamOptions::internet`). `PsnLink::release()` gives the holepunch session to `chiaki_session_init`, which owns it from then on. chiaki registers again on every PSN connection, so the keys of `lan_hosts.json` are not used; the 8-byte account ID is. Ending the stream needs the network, so the UI calls `request_internet_stop()` and joins once `active()` is false. `chiaki_holepunch_main_thread_cancel` is only used while punching: in `session_create` and `session_start` chiaki can return canceled with `state_mutex` held, and `session_fini` would then deadlock.

`lan_psn.json` (v1): `{"version":1,"opted_in":true,"refresh_token":"...","access_token":"...","access_expiry":"YYYY-MM-DD HH:MM:SS GMT+0","account_id":"<base64>"}`. Secrets: never log them, never return them over HTTP. Opting out deletes the file.

## Build flag `LANPLAY_ENABLE_INTERNET`

Default `0`: the PSN account ID for PIN registration is typed (phone page or the PS5 sheet), and the app never contacts Sony for it (D-002). `make app LANPLAY_ENABLE_INTERNET=1` (or `tools/lan/dev.sh app LANPLAY_ENABLE_INTERNET=1`) wires `LanAccount` into `LanSetupContext`: the `/account/*` routes, the sign-in part of the phone page (`kAddConsoleSignin*` pieces) and `lan_account.json`. Without those hooks `LanSetupRoutes` serves none of them and `add_console_page()` leaves the pieces out, so the default page never mentions PSN sign-in.

## On-console paths

| Path | What |
|---|---|
| `/data/homebrew/<TITLE_ID>/` | Deployed app folder (FTP) |
| `/download0/` (app view) ↔ FTP: `/mnt/sandbox/<TITLE_ID>_000/download0/` **only while the app runs** (verified phase 00). On disk it is the PFS image `/user/download/<TITLE_ID>/download0.dat`. | `debug.log`, `settings.json`, `lan_hosts.json`, `lan_state.json`, `lan_settings.json`, `lan_account.json` |

## Setup page endpoints (phase 04)

Served by the setup HTTP server (port 9055, one connection at a time). Request bodies are JSON (`Content-Type: application/json`), at most 64 KiB and 8 levels deep. Error bodies are `{"status":"<code>","message":"<English text>"}`; no response ever contains a key, the PIN or the account ID. Building blocks: `include/add_console_page.hpp`, `include/lan_host_import.hpp`, `include/lan_regist.hpp`, `include/lan_account.hpp`.

| Endpoint | Body | Success | Errors |
|---|---|---|---|
| `GET /` | — | `add_console_page()` (text/html) | — |
| `GET /consoles` | — | 200 `consoles_json(hosts, discovered)`: `{"registered":[{nickname,mac,host,ps5}],"discovered":[{nickname,mac,host,ps5,state}]}` | — |
| `POST /regist` | `{"host":"192.168.1.50","pin":"12345678","psn_account_id":"<base64, 8 bytes>"}`, or `"use_saved_account":true` in place of `psn_account_id` → `parse_regist_request(body, saved)` | 202 `{"status":"started","message":...}` after `LanRegistWorker::start()` returns `Started` | 400/413 `validation_error_json()`; 409 `no_saved_account`; 409 `busy` (`Busy`) or `already_registered` (`AlreadyRegistered`, message from `status()`); 500 `start_failed` (`Failed`) |
| `GET /regist/status` | — | 200 `regist_status_json(worker.status())`: `{"state":"idle|running|saving|done|failed|canceled","message":...}` | — |
| `POST /hosts/import` | lan_hosts.json v1 document, 1–16 hosts, all-or-nothing → `parse_hosts_import()` | 200 `import_result_json(merge)`: `{"status":"imported","added":n,"updated":m,"message":...}` | 400/413 `validation_error_json()`; 400 `too_many_hosts` when the merge would exceed 32 consoles |
| `GET /account/status` ¹ | — | 200 `account_status_json(account.status())`: `{"state":"idle\|running\|done\|failed","message":...,"attempt":n,"available":bool,"remembered":bool}` | — |
| `GET /account/login` ¹ | — | 200 `{"url":"<Sony sign-in page>"}` | 500 `login_unavailable` |
| `POST /account/signin` ¹ | `{"redirect_url":"https://remoteplay.dl.playstation.net/remoteplay/redirect?code=...","remember":bool}` → `parse_signin_request()` | 202 `account_status_json()` after `LanAccount::start()` returns `Started`; the result comes from `/account/status` with the same `attempt` | 400/413 `validation_error_json()` (`invalid_redirect`, `invalid_request`, `invalid_json`, `body_too_large`); 409 `busy`; 500 `start_failed` |
| `POST /account/forget` ¹ | `{}` | 200 `account_status_json()`; the account ID is gone from memory and disk | 409 `not_forgotten` (a sign-in is running, or the file could not be removed) |

¹ Only in `LANPLAY_ENABLE_INTERNET=1` builds; the default build answers 404 and `use_saved_account` always gets 409 `no_saved_account`.

Registration flow: the UI loop calls `worker.poll()` every frame; when it returns a host, merge it with `merge_hosts_by_mac()`, write `lan_hosts.json` atomically, then `worker.report_saved(ok, merge.updated > 0)` (state `saving` → `done`/`failed`), toast "Console added: <nickname>" and refresh Consoles. The page polls `/regist/status` every 0.8 s while the state is `running` or `saving`. Failure messages come from `RegistLogScanner`, which classifies chiaki's regist log lines (wrong/expired PIN = reason 0x80108b09; refused search = Link Device screen closed; no answer = unreachable; 0x80108b02 account rejected; 0x80108b10 busy). "Already registered" is an app-side check by IP before the PIN is used; a MAC that is already registered is updated in place.

PSN account ID (`LANPLAY_ENABLE_INTERNET=1` only): the phone opens Sony's sign-in page and posts the redirect URL; `LanAccount` runs `exchange_psn_code()` (`src/psn_account_exchange.cpp`, shared with the cloud setup) on a worker thread. The access and refresh tokens are overwritten as soon as the account ID is known and are never stored, logged or returned; `HttpTraceQuiet` silences the HTTPS diagnostics meanwhile. The account ID stays in memory and, only with `remember`, in `lan_account.json`; a sign-in without `remember` removes an older file. HTTP clients learn only whether one is there. No DNS data is needed: the PS5's own DNS is used, and a lookup that fails or gives no public address is reported as "its DNS blocks it" (`DnsBlocked`), apart from connection/TLS failures (`Unreachable`) and a used or expired code (`Rejected`). The setup page is plain HTTP, so the one-time code crosses the LAN unencrypted (like the PIN).

On the PS5, the "Add a console" tile (after the last console card; Cross on the empty Consoles page) opens `AddConsoleSheet` (`src/lan_add_console.cpp`): a discovered, unregistered PS5 or a typed IPv4, a typed account ID (base64 or numeric; with `LANPLAY_ENABLE_INTERNET=1` also the saved one) and the PIN, entered with the on-screen keyboard (`radio_ime_request_code`). It starts the same `LanRegistWorker`, refuses this PS5 itself, and the same `poll()`/save/toast path finishes it.

ABI note: `libchiaki.a` is built with `-DCHIAKI_PS5=1`, app code is not, so `ChiakiStopPipe` is 20 bytes inside the library and 8 bytes in app translation units. Structs that embed it (`ChiakiRegist`, `ChiakiDiscoveryThread`, `ChiakiCtrl`, `ChiakiTakion`, `ChiakiSession`) must not be allocated with the app's `sizeof`: `LanRegistWorker` keeps `ChiakiRegist` in oversized opaque storage and never reads its fields.
