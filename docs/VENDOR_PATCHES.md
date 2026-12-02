# Vendor patches

Every file edited under `third_party/` or `vendor/` must have a row here **before** the edit (the PreToolUse hook checks for the backticked path). Port upstream chiaki-ng code where possible; reference: `streetpea/chiaki-ng@43728af` (2026-11-03).

The rows marked "internet" stay although the app no longer uses PSN hole punching (D-009 rejected, 2026-12-02): they are unchanged upstream files that libchiaki still builds, and keeping them keeps later chiaki-ng merges cheap.

| Path | Phase | Reason | Upstream reference |
|---|---|---|---|
| `third_party/chiaki-cloud/lib/src/ctrl.c` | 01 | PS5 sends no usable adaptive trigger effects without `RP-PadProcNo: 3` in the ctrl request (LAN test: only the reset effect arrived while driving). | `27ab96fd` Ask a PS5 for trigger effects the controller can apply |
| `third_party/chiaki-cloud/lib/src/feedback.c` | 01 | Console applies one new event per history packet; batched events were dropped (touch lift lost, L2+R2 as R2, touch read as touchpad click in the LAN test). Port `chiaki_feedback_history_buffer_record_state` (releases, touches, presses). | `4382c1c7`, `698e0ec8` |
| `third_party/chiaki-cloud/lib/include/chiaki/feedback.h` | 01 | Declaration for the ported `chiaki_feedback_history_buffer_record_state`. | `4382c1c7` |
| `third_party/chiaki-cloud/lib/src/feedbacksender.c` | 01 | One packet per history event, sequence number per event, 8-event resend window, tail resends of the last packet. Keeps the fork's send-delay stats. | `4382c1c7`, `bfbb2968`, `c938844a`, `bc397a72` |
| `third_party/chiaki-cloud/lib/include/chiaki/feedbacksender.h` | 01 | Fields for per-packet event counts/sequence numbers and tail resends. | `bfbb2968`, `c938844a`, `bc397a72` |
| `third_party/chiaki-cloud/lib/src/takion.c` | 01 | Feedback history header byte 3 = event count less one (was 0/TODO); takes the packet's sequence number and event count. | `c938844a`, `bc397a72` |
| `third_party/chiaki-cloud/lib/include/chiaki/takion.h` | 01 | `chiaki_takion_send_feedback_history` gains `event_count`. | `c938844a` |
| `third_party/chiaki-cloud/lib/src/streamconnection.c` | 01 | LanPlay diagnostic, not upstream: trace unhandled Takion data types (stage 600+type) to find where trigger effects go. No behaviour change. | — |
| `third_party/chiaki-cloud/lib/src/remote/holepunch.c` | internet | File taken from upstream unchanged. The fork waited forever, and could not be cancelled, when the PSN push websocket did not open; it also read a notification after handing it over and copied STUN host lines without a bound. Adds certificate chain recovery for push servers that send a leaf-only chain. | `5ada159a`, `df55652c`, `a138ab3d`, `81671b8b` |
| `third_party/chiaki-cloud/lib/include/chiaki/remote/holepunch.h` | internet | Declaration that goes with the ported `holepunch.c` (`chiaki_holepunch_session_set_ws_fqdn_override`). File taken from upstream unchanged. | `5ada159a` |
| `third_party/chiaki-cloud/lib/src/remote/stun.h` | internet | Bounds checks on STUN replies from the internet. File taken from upstream unchanged. | `473364ad`, `a7831ec0` |
| `third_party/chiaki-cloud/lib/src/aia.c` | internet | New file, taken from upstream unchanged: certificate chain recovery used by `holepunch.c`. | `5ada159a`, `df55652c` |
| `third_party/chiaki-cloud/lib/src/aia.h` | internet | New file, taken from upstream unchanged (see `aia.c`). | `5ada159a`, `df55652c` |
| `third_party/chiaki-cloud/lib/src/aia_openssl.c` | internet | New file, taken from upstream unchanged (see `aia.c`). | `ad9af14c`, `df55652c` |
| `third_party/chiaki-cloud/lib/src/common.c` | internet | `chiaki_lib_init` initializes the chain recovery cache. | `5ada159a` |
| `third_party/chiaki-cloud/lib/CMakeLists.txt` | internet | Build `aia.c` and `aia_openssl.c`. | `5ada159a`, `ad9af14c` |
| `third_party/chiaki-cloud/lib/src/ctrl.c` (rudp) | internet | Ctrl over rudp: one bad packet no longer ends the session, frame lengths are checked (the fork underflows on a short frame), and heartbeat replies are repeated. LAN ctrl is unchanged. | `65583ae2`, `02124454`, `ac7a2848`, `30ad76c9`, `728d2b60` |
| `third_party/chiaki-cloud/lib/include/chiaki/ctrl.h` | internet | `heartbeat_rep_last_ms` for the ported ctrl change. | `02124454` |
