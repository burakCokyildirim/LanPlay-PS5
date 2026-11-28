# Phase 04 — In-app registration (PIN + chiaki-ng import) ✅CP

## Amaç / Goal
A user with only the jailbroken PS5 and a phone can add a console: either by entering the 8-digit Link Device PIN, or by uploading a chiaki-ng settings export. No desktop scripts or FTP needed.

## Bloklayan / Blocker
- Phase 03 ✅. Human Setup **H6** (PSN account ID of the stock PS5 user) for the PIN path.

## Kapsam / Scope
1. Repurpose the setup HTTP server (`credential_http.cpp`, port 9055) in the default build: `GET /` serves an "Add console" page (single static HTML/JS asset, mobile-friendly, English).
2. **PIN path:** form with console (dropdown of discovered hosts, or manual IP), PIN (8 digits), PSN account ID (base64 → 8 bytes; help text: how to find it). `POST /regist` (JSON) → app runs `chiaki_regist_start` with `target = CHIAKI_TARGET_PS5_1` (PS4 targets via the discovered system version) → on success append to `lan_hosts.json` (atomic) and refresh Consoles. Status via polling `GET /regist/status` (state + human message only).
3. **Import path:** file input for the chiaki-ng `.ini`. Parse **in the browser** (port the decoder from `tools/lan/chiaki-ini-to-hosts.py`, keeping its Qt escaping rules) → `POST /hosts/import` with the v1 host objects → validate lengths server-side → merge by MAC.
4. On-PS5 feedback: toast "Console added: <nickname>" and the Consoles page updates live.
5. Delete host: details view → "Remove" (confirm dialog) → atomic rewrite.
6. Errors mapped to clear messages: wrong PIN, PIN expired/screen closed ("keep the Link Device screen open"), console unreachable, already registered.
7. Security: LAN-only bind as upstream, single connection, ≤64 KiB bodies, responses never contain keys, PIN/account ID/keys never logged. Port the upstream refusal hint from chiaki-ng regist.c only if it's an app-side message (no vendor edit needed).

## Kapsam DIŞI / Out of scope
PSN OAuth sign-in to fetch the account ID automatically (backlog), PIN entry on the PS5 itself via IME (stretch, only if time remains), internet play.

## Kabul kriterleri / Acceptance criteria
- [ ] Human-verify: fresh install (hosts removed) → phone → PIN path → card appears → stream works.
- [ ] Human-verify: import path with a chiaki-ng export → same result.
- [ ] Human-verify: wrong PIN shows the wrong-PIN message; nothing is written.
- [ ] Host unit tests: JSON validation for `/hosts/import` and `/regist` bodies (bad base64, wrong PIN length, wrong key length).
- [ ] Secret hygiene check passes on the log after both flows; `curl` of every endpoint response contains no key/PIN material (Claude verifies by reading handler code + one curl run with dummy data).

## ✅CP
Commits: `feat(phase-4): pin registration via setup page`, `feat(phase-4): chiaki-ng import in browser`.
