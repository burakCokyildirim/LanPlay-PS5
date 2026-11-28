# Phase 03 — Discovery & wake ✅CP

## Amaç / Goal
The Consoles page shows each host's live state (Ready / Standby / Offline), can wake a console from Rest Mode, and heals a changed IP automatically.

## Bloklayan / Blocker
- Phase 02 ✅. Human Setup **H5** (network wake enabled on the stock PS5).

## Kapsam / Scope
1. `src/lan_discovery.cpp`: run chiaki discovery on a worker thread while the Consoles view is visible (pause during streams). Probe every 2–3 s: broadcast to 255.255.255.255:9302 **and** unicast to each known host IP. Log once at startup whether a broadcast reply was ever seen (`discovery_broadcast_ok`), since this resolves assumption A3.
2. Match responses to hosts by MAC/host-id. Map `CHIAKI_DISCOVERY_HOST_STATE_READY/STANDBY` to card badges; no reply for ~8 s means Offline.
3. Wake: Triangle on a Standby card → `chiaki_discovery_wakeup(..., credential = strtoull(regist_key_ascii, 16), ps5)`. Show "Waking…", poll until Ready (timeout 30 s), then auto-start the stream if the user pressed Cross ("wake and play") or just update the badge for Triangle.
4. IP healing: if a host's MAC answers from a new IP, update `host` in `lan_hosts.json` via atomic write (keys unchanged) and log `host_ip_updated`, without logging the IP.
5. Manual IP edit from the details view using `radio_ime` (IPv4 validation).

## Kapsam DIŞI / Out of scope
Registering new hosts, internet play, PS4-specific discovery tuning beyond what chiaki already does.

## Kabul kriterleri / Acceptance criteria
- [ ] Human-verify: putting the stock PS5 into Rest Mode flips the badge to Standby within ~10 s; turning it fully off → Offline.
- [ ] Human-verify: from Standby, "wake and play" reaches the home screen stream without touching the stock PS5.
- [ ] Human-verify: after changing the stock PS5's IP (router DHCP reservation or manual), the card heals and streaming works without editing files.
- [ ] Log shows `discovery_broadcast_ok` (true/false recorded in ARCHITECTURE.md + STATUS A3), `wake_sent`, `host_ready`.
- [ ] No discovery traffic while a stream is running (log shows pause/resume).

## ✅CP
Commit: `feat(phase-3): discovery, wake-on-lan and ip healing`.
