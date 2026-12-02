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
      "remote_host": "home.example.net",
      "regist_key_hex": "<32 hex chars>",
      "rp_key_hex": "<32 hex chars>",
      "rp_key_type": 0
    }
  ]
}
```
Producers: `tools/lan/chiaki-ini-to-hosts.py` (phase 01), in-app registration/import (phase 04). Consumers must validate lengths and must never log the key fields.

`remote_host` is optional and only present when set (older files have none and load unchanged): the console's address from outside the home, an IPv4 host address or a DNS name such as a DDNS hostname, in the form `normalize_remote_address()` returns (dotted quad, or the name in lowercase without a trailing dot; at most 253 characters). `serialize_lan_hosts()` writes it right after `host`; `update_host_remote()` sets or removes it in place under the same lock and atomic write as `update_host_ip()`, so the key strings keep their exact text; `merge_hosts_by_mac()` keeps it when a new registration or import has none. A value that does not validate is dropped on load without rejecting the entry. Never log it.

## `lan_state.json` (v1) — `/download0/lan_state.json`

UI state per console, kept out of `lan_hosts.json` so the key file is never rewritten for UI changes. Hosts are matched by MAC; newest first, at most 64 entries.

```json
{"version": 1, "hosts": [{"mac": "aa:bb:cc:dd:ee:ff", "last_used": 1764000000}]}
```
`last_used` is Unix time (seconds) of the last stream start from the Consoles page. Code: `src/lan_state.cpp`.

## Remote address (play away from home)

chiaki-ng's manual remote connection without PSN: the home router forwards the console's Remote Play ports (PS5: TCP+UDP 9295, UDP 9296, 9297, 9302; PS4 also UDP 987) and LanPlay connects to `remote_host` with the keys registered on the LAN. No new protocol: the same discovery packets, the same wake and the same `LanStreamClient` session with `host` set to the remote address.

| Piece | Where | What |
|---|---|---|
| Field, validation, edit | `src/lan_hosts.cpp` | `normalize_remote_address`, `parse_remote_address_input` (blank clears), `update_host_remote`, `is_private_ipv4` |
| Remote side of a host | `src/lan_discovery_model.cpp` | `remote_probe_targets`, `remote_lookups`, `set_remote_address`, `wake_target`; `HostStatus::remote` |
| Probes, lookups, wake | `src/lan_discovery.cpp` | `DiscoveryOptions::resolve` (PS5: `resolve_ipv4_name` in `lan_discovery_chiaki.cpp`, the socket shim's `getaddrinfo`) |
| Card, details, Cross | `src/lan_consoles.cpp` | `ConsoleLive`, `console_presence_label` (`Ready · remote`), `choose_console_action` |
| Stream | `src/lan_stream_client.cpp` | `LanStreamOptions::remote`: connects to `remote_host`; chiaki lines go through `redact_remote_log` (`src/lan_remote_log.cpp`) |
| Edit on the PS5 | `src/main.cpp` | Details sheet: Square opens `radio_ime` with the current value; Triangle still edits the LAN IP |

Rules:
- A host is probed at its remote address only after `kRemoteProbeAfterMs` (two probe rounds, 5 s) without a LAN reply, on the unicast socket, port 9302 (987 for a PS4). At home nothing is resolved or sent remotely.
- A name is resolved on the discovery worker thread, never under a lock the UI waits for, one name per probe round; again after `kRemoteResolveIntervalMs` (5 min), and after a failure after `kRemoteResolveRetryMs` (60 s) doubling with each further failure up to 5 min, keeping the last answer meanwhile. The PS5 resolver waits about 5 s per try, so a dead DNS server can hold up discovery's next round (and a queued wake) for that long, never the UI; `stop()` at exit can wait for it too. Lookups only happen while the console is quiet on the LAN, so at home there are none.
- A fresh LAN state always wins. A remote reply only updates the remote side: it never heals or rewrites the LAN address, never reaches the setup page's discovered list (imports use those addresses) and never feeds the broadcast verdict. A reply from a public address never counts for a host whose LAN address is private.
- The card shows the remote state while the LAN is stale; `restart_window()` after a stream extends only the side that was shown, so neither side's old state is revived.
- Cross (`choose_console_action`): LAN when found there; otherwise the remote address when set, woken there first if in Standby (wake-and-play); otherwise, for a named PS5 that is Offline on the LAN while "Play over PSN" is on and signed in, PSN (after a confirmation); otherwise the LAN address anyway. So with a remote address set, a console discovery cannot see at home (Searching or Offline) is tried at the remote address, which needs NAT loopback from inside the home. The wake goes where the card shows (`wake_target`), and Waking keeps that route. chiaki resolves a name in `chiaki_session_init` on the stream worker thread.
- Logs never carry the address, a resolved IP or the name: `host_state ... remote=1`, `host_ready ... remote=1`, `wake_sent ... remote=1`, `remote_lookup host=N result=0|1` (only when the answer changes), `start_requested remote=1`, `wake_and_play_ready remote=1`, `host_remote_edited status=<update> remote=0|1`. chiaki names the address at INFO level ("Trying to request session from ..."), so remote sessions log through `redact_remote_log()`, which replaces every IPv4/IPv6 literal and the name with `[remote]`.
- The on-screen keyboard takes at most 127 characters (`IME_TEXT_CHARACTERS` in `radio_ime.cpp`); longer names (up to 253) come only from an import.
- chiaki-ng keeps its manual remote connections in `[manual_hosts]` with the local ones, linked by `registered_mac`. The phone page's import and `tools/lan/chiaki-ini-to-hosts.py` (kept in lock-step by `make web-test`) turn a manual host that is a public IPv4, or a DNS name with a dot outside `.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.localdomain` and `.fritz.box`, into `remote_host`; every other one stays the LAN `host`. The page shows it in an editable field per console and validates it like `normalize_remote_address()` before sending.

## Registration target (`lan_console_target`)

A discovered PS5 registers as `PS5_1`, a discovered PS4 by its `system-version` (8.00+ `PS4_10`, 7.00+ `PS4_9`, unknown `PS4_10`). PS4 software older than 7.00 needs an online ID and is refused. An address nobody discovered is tried as `PS5_1` first; if the console does not answer the search (so no PIN was sent), once more as `PS4_10`. Discovery broadcasts to both 9302 (PS5) and 987 (PS4).

## HDR streams (experimental, `"hdr"` in `lan_settings.json`)

PS5 hosts with H.265 only: `CHIAKI_CODEC_H265_HDR`, VideoDec2 profile 2 (Main10), `native_agc_present_main10` and the BT.2020 PQ scanout format. The app title must keep bit `0x20000000` of `attribute` in `param.json`. No static HDR metadata is sent to the TV. The loading screen already runs in HDR, so the display is checked (`sceVideoOutGetOutputStatus`, up to 3 s) before the console is asked for HDR. Each step back is logged as `hdr_fallback after=<stage>` and taken once per stream: `decoder`, `presenter`, `display`, `session` (refused), `colour` (10-bit but not PQ, read from the SPS) or `decode` (180 frames without a picture). An 8-bit answer is shown through the NV12 SDR path. Closing the presenter restores the default output mode before the UI reopens.

## `lan_psn.json` (v1) — `/download0/lan_psn.json`

"Play over PSN": the opt-in and the phone page's PSN sign-in in one file (`PsnTokenStore`, `src/lan_psn_tokens.cpp`). It exists only while the setting is on; turning it off deletes it (and a leftover `.tmp`), and a file that does not parse is deleted at startup. Treat it like `lan_hosts.json`: never log, print or serve it.

```json
{"version": 1, "opted_in": true, "refresh_token": "...", "access_token": "...",
 "access_expiry": "YYYY-MM-DD HH:MM:SS GMT+0", "account_id": "<base64, 8 bytes>"}
```
The token members are present only while signed in. `access_expiry` is five minutes early (`psn_access_expiry`); `ensure_psn_access()` refreshes an expired token before a connect and saves the new pair first (`replace_after_refresh`, refused after a sign-out or a new sign-in). The account ID also serves PIN registration (`use_saved_account`).

## Build flag `LANPLAY_ENABLE_CLOUD`

`make app` builds the LAN-only app (default `0`): Consoles, Settings (stream statistics, touchpad touch, trigger test) and About pages; no catalog fetch, cover downloader, PSN token/DNS-resolve gating or Cloud Play setup server. `make app LANPLAY_ENABLE_CLOUD=1` (or `tools/lan/dev.sh app LANPLAY_ENABLE_CLOUD=1`) adds the Games, PSN Tokens and DNS Resolves pages and the cloud stream back. Cloud sources stay in the tree and compile in both builds (D-007).

## Play over PSN (experimental, D-009)

Always built, off by default: the Settings row "Play over PSN (experimental)" switches it (`LanAccount::set_enabled`, `lan_psn.json`). Off, nothing contacts Sony, no `/account/*` request can start a sign-in, the DNS hook passes everything through and nothing is stored. On, the phone page offers the sign-in, and Cross on a named PS5 that is Offline on the LAN and has no remote address offers "Play over PSN" (`choose_console_action(host, live, psn_ready)` returns `ConsoleRoute::Psn`; a remote address always wins). Order as in chiaki-ng's `StreamSession::ConnectPsnConnection`.

| File | Role |
|---|---|
| `src/lan_account.cpp` | `LanAccount`: the switch, the phone page's sign-in worker, sign-out; `psn_login_url()` (chiaki-ng's authorize URL, client and scopes); `psn_setting_text()` for the Settings rows |
| `src/lan_psn_tokens.cpp` | `PsnTokenStore`: opt-in, tokens and account ID in `/download0/lan_psn.json` |
| `src/lan_psn_auth.cpp` | Token refresh and account ID lookup, transport passed in |
| `src/lan_psn_connect.cpp` | `PsnConnector`: order, cancel and teardown on a worker thread, `PsnBackend`/`PsnLink` interfaces |
| `src/lan_psn_chiaki.cpp` | The interfaces over libchiaki |
| `src/lan_psn_log_filter.cpp` | Applied to every chiaki line of a PSN session |
| `src/lan_internet_play.cpp` | The "Play over PSN" confirmation and progress dialog on the Consoles page |
| `src/lan_psn_dns.cpp` | Sony's names over DNS-over-HTTPS: query, answer parser, blocked-answer rule, TTL cache |
| `src/lan_net_defaults.cpp` | Linker wraps (every build): CA bundle and IPv4 for libcurl handles, `poll()` for libevent, a fallback for `getifaddrs`, and the `getaddrinfo` hook with the DNS-over-HTTPS transport |
| `src/ps5_receive_timeout.c` | `SO_RCVTIMEO` for the socket shim (STUN) |

The UI keeps EGL while the control hole is punched; only a finished link enters the AGC handoff (`LanStreamOptions::internet`). `PsnLink::release()` gives the holepunch session to `chiaki_session_init`, which owns it from then on. chiaki registers again on every PSN connection, so the keys of `lan_hosts.json` are not used; the 8-byte account ID is. Ending the stream needs the network, so the UI calls `request_internet_stop()` and joins once `active()` is false. `chiaki_holepunch_main_thread_cancel` is only used while punching: in `session_create` and `session_start` chiaki can return canceled with `state_mutex` held, and `session_fini` would then deadlock.

Settings: "Play over PSN (experimental)" (On/Off; X or Left/Right) and "PSN sign-in" (X: a dialog with the phone page's address as text and as a QR code, `CloudUiModel::dialog_qr` drawn by `LanUiPages::draw_dialog`; or sign out when signed in). Turning it on opens that dialog; a finished sign-in closes it with a toast.

### Sony's names when the console's DNS blocks them

DNS filters on jailbroken consoles (nanoDNS and the like) answer Sony's names with 0.0.0.0 or the console's own address. The PacBrew libcurl (8.18.0, configured `--with-openssl` without c-ares) resolves with its threaded resolver: `asyn-thrdd.o` → `Curl_getaddrinfo_ex` → `getaddrinfo`, which the socket shim (`src/ps5_sockets.c`, `sceNetResolverStartNtoa`, one IPv4 address) implements. libcurl's own DoH (`doh.o`) is compiled in but takes one URL per handle and would apply to every name, so it is not used. Our HTTP client (`psn_transport.c`) builds `CURLOPT_RESOLVE` entries in `cloudplay_psn_resolves()` (`src/psn_resolve.cpp`), which also calls `getaddrinfo`; holepunch and chain recovery (`aia.c`) use plain curl handles. So one hook covers all of LanPlay's PSN traffic: `--wrap=getaddrinfo` (`tools/build.sh`).

`__wrap_getaddrinfo` passes the call straight to the shim unless "Play over PSN" is on, the family allows IPv4 and the name is under `playstation.net`, `playstation.com`, `sony.com` or `sonyentertainmentnetwork.com` (`psn_dns_name`). Those names in use: `auth.api.sonyentertainmentnetwork.com` (tokens), `web.np.playstation.com` (devices, sessions), `mobile-pushcl.np.communication.playstation.net` and the push websocket name it returns, `asm.np.community.playstation.net` (PS4 wake). For such a name:
1. a cached DNS-over-HTTPS answer within its TTL is used;
2. else the system answer: kept unless it is missing or holds only non-public addresses (0.0.0.0/8, loopback, 10/8, 172.16/12, 192.168/16, 169.254/16, 100.64/10, 224/3, or the console's own address; `psn_dns_blocked`);
3. else RFC 8484 POSTs (`application/dns-message`, ID 0, type A) to `https://1.1.1.1/dns-query`, then `https://8.8.8.8/dns-query`, certificates checked against the app's CA bundle and the IP address; the answer's CNAME chain is followed (8 hops, no loops) and only its public A records count. Up to four addresses go back as the shim's own replies for IPv4 literals, so `freeaddrinfo` needs no wrap.

Answers are cached for their TTL (10 s to 1 h), at most 32 names; switching off clears the cache and drops answers still on their way. When both resolvers fail the lookup fails (`EAI_NONAME`, never the blocked address) and the UI says the DNS blocks Sony and DNS-over-HTTPS failed too. The system DNS, other names and other apps are never touched. Logs carry only ` psn_dns=doh system=blocked|missing result=<PsnDnsResult> resolver=<1|2|0>`. `cloudplay_psn_resolves()` does not pin names this layer handles. The hook runs on libcurl's resolver threads and holepunch threads with their default stacks; the DoH request itself (TLS) runs there too.

## On-console paths

| Path | What |
|---|---|
| `/data/homebrew/<TITLE_ID>/` | Deployed app folder (FTP) |
| `/download0/` (app view) ↔ FTP: `/mnt/sandbox/<TITLE_ID>_000/download0/` **only while the app runs** (verified phase 00). On disk it is the PFS image `/user/download/<TITLE_ID>/download0.dat`. | `debug.log`, `settings.json`, `lan_hosts.json`, `lan_state.json`, `lan_settings.json`, `lan_psn.json` (only while "Play over PSN" is on) |

## Setup page endpoints (phase 04)

Served by the setup HTTP server (port 9055, one connection at a time). Request bodies are JSON (`Content-Type: application/json`), at most 64 KiB and 8 levels deep. Error bodies are `{"status":"<code>","message":"<English text>"}`; no response ever contains a key, the PIN or the account ID. Building blocks: `include/add_console_page.hpp`, `include/lan_host_import.hpp`, `include/lan_regist.hpp`, `include/lan_account.hpp`.

| Endpoint | Body | Success | Errors |
|---|---|---|---|
| `GET /` | — | `add_console_page()` (text/html) | — |
| `GET /consoles` | — | 200 `consoles_json(hosts, discovered)`: `{"registered":[{nickname,mac,host,ps5}],"discovered":[{nickname,mac,host,ps5,state}]}` | — |
| `POST /regist` | `{"host":"192.168.1.50","pin":"12345678","psn_account_id":"<base64, 8 bytes>"}`, or `"use_saved_account":true` in place of `psn_account_id` → `parse_regist_request(body, saved)` | 202 `{"status":"started","message":...}` after `LanRegistWorker::start()` returns `Started` | 400/413 `validation_error_json()`; 409 `no_saved_account`; 409 `busy` (`Busy`) or `already_registered` (`AlreadyRegistered`, message from `status()`); 500 `start_failed` (`Failed`) |
| `GET /regist/status` | — | 200 `regist_status_json(worker.status())`: `{"state":"idle|running|saving|done|failed|canceled","message":...}` | — |
| `POST /hosts/import` | lan_hosts.json v1 document, 1–16 hosts, all-or-nothing → `parse_hosts_import()`; an entry may carry `remote_host` (empty or a valid remote address) | 200 `import_result_json(merge)`: `{"status":"imported","added":n,"updated":m,"message":...}` | 400/413 `validation_error_json()` (`invalid_remote_host` among them); 400 `too_many_hosts` when the merge would exceed 32 consoles |
| `GET /account/status` | — | 200 `account_status_json(account.status())`: `{"state":"idle\|running\|done\|failed","message":...,"attempt":n,"enabled":bool,"signed_in":bool}` | — |
| `GET /account/login` | — | 200 `{"url":"<Sony sign-in page>"}` (`psn_login_url()`) | 409 `psn_off`; 500 `login_unavailable` |
| `POST /account/signin` | `{"redirect_url":"https://remoteplay.dl.playstation.net/remoteplay/redirect?code=..."}` → `parse_signin_request()` | 202 `account_status_json()` after `LanAccount::start()` returns `Started`; the result comes from `/account/status` with the same `attempt` | 400/413 `validation_error_json()` (`invalid_redirect`, `invalid_json`, `body_too_large`); 409 `psn_off` or `busy`; 500 `start_failed` |
| `POST /account/signout` | `{}` | 200 `account_status_json()`; tokens and account ID are gone from memory and disk, PSN play stays on | 409 `not_signed_out` (a sign-in is running, or the file could not be written) |

The `/account/*` routes answer with booleans and messages only: never a token, the account ID or a code. `LanSetupRoutes` serves them only when all of `LanSetupContext`'s account hooks are set (always in the app). `use_saved_account` gets 409 `no_saved_account` while nobody is signed in.

Registration flow: the UI loop calls `worker.poll()` every frame; when it returns a host, merge it with `merge_hosts_by_mac()`, write `lan_hosts.json` atomically, then `worker.report_saved(ok, merge.updated > 0)` (state `saving` → `done`/`failed`), toast "Console added: <nickname>" and refresh Consoles. The page polls `/regist/status` every 0.8 s while the state is `running` or `saving`. Failure messages come from `RegistLogScanner`, which classifies chiaki's regist log lines (wrong/expired PIN = reason 0x80108b09; refused search = Link Device screen closed; no answer = unreachable; 0x80108b02 account rejected; 0x80108b10 busy). "Already registered" is an app-side check by IP before the PIN is used; a MAC that is already registered is updated in place.

PSN sign-in ("Play over PSN" on): the page shows its PSN part only when `/account/status` says `enabled`. The phone opens Sony's sign-in page (`/account/login`) and posts the redirect URL; only `https://remoteplay.dl.playstation.net/remoteplay/redirect?` with a `code` is accepted (`valid_psn_redirect`, and the page's `SigninInput.normalizeRedirect` first). `LanAccount` runs `exchange_psn_code()` (`src/psn_account_exchange.cpp`, shared with the cloud setup) on a worker thread through our HTTP client, with `HttpTraceQuiet` silencing the HTTPS diagnostics, and keeps the tokens and the account ID in `lan_psn.json`; a sign-in started before PSN play was switched off is dropped. A failed sign-in keeps the previous one. Failures: no public address even over DNS-over-HTTPS (`DnsBlocked`), connection/TLS failures (`Unreachable`), a used or expired code (`Rejected`). The setup page is plain HTTP, so the one-time code crosses the LAN unencrypted (like the PIN). Once signed in, the page registers with `use_saved_account` unless the user picks "Use another account ID".

On the PS5, the "Add a console" tile (after the last console card; Cross on the empty Consoles page) opens `AddConsoleSheet` (`src/lan_add_console.cpp`): a discovered, unregistered PS5 or a typed IPv4, a typed account ID (base64 or numeric) or the account of the PSN sign-in ("PSN sign-in"; Square switches back to it) and the PIN, entered with the on-screen keyboard (`radio_ime_request_code`). It starts the same `LanRegistWorker`, refuses this PS5 itself, and the same `poll()`/save/toast path finishes it.

ABI note: `libchiaki.a` is built with `-DCHIAKI_PS5=1`, app code is not, so `ChiakiStopPipe` is 20 bytes inside the library and 8 bytes in app translation units. Structs that embed it (`ChiakiRegist`, `ChiakiDiscoveryThread`, `ChiakiCtrl`, `ChiakiTakion`, `ChiakiSession`) must not be allocated with the app's `sizeof`: `LanRegistWorker` keeps `ChiakiRegist` in oversized opaque storage and never reads its fields.
