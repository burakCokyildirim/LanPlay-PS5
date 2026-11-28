# Vendor patches

Every file edited under `third_party/` or `vendor/` must have a row here **before** the edit (the PreToolUse hook checks for the backticked path). Port upstream chiaki-ng code where possible; reference: `streetpea/chiaki-ng@43728af` (2026-11-03).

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
