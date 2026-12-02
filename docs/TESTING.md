# On-device testing

## Setup once per session

```bash
export PS5_HOST=192.168.1.40          # jailbroken PS5 (FTP 2121)
export TARGET_PS5_HOST=192.168.1.50   # stock PS5 (reference only)
```
Jailbroken PS5: jailbreak loaded, FTP server and homebrew loader running.

## Smoke protocol (used by every ✅CP)

1. `tools/lan/dev.sh deploy`. Must end with the upload verified (`eboot.bin` and `param.json` listed).
2. Claude posts the **SMOKE request**: what to launch, what to do on which console, what should appear.
3. User replies: `SMOKE: pass` / `SMOKE: fail <observation>` (+ optional photo of the TV).
4. `python3 tools/lan/ps5ftp.py pull-log` and grep the phase's evidence events in `build/logs/latest.log`.
5. Evidence (user reply + log lines) goes into the STATUS.md session note.

Restart LanPlay from the PS5 home screen between runs (close the app with the PS button → close). The debug log persists across launches; look at the newest `app_start`/session block.

## Secret hygiene check (phases 01, 04, 05)

```bash
python3 - <<'PY'
import json, pathlib
log = pathlib.Path("build/logs/latest.log").read_text(errors="replace")
hosts = json.loads(pathlib.Path("secrets/lan_hosts.json").read_text())["hosts"]
leaks = []
for h in hosts:
    regist_ascii = bytes.fromhex(h["regist_key_hex"]).rstrip(b"\0").decode("ascii", "ignore")
    needles = [h["regist_key_hex"][:12], h["rp_key_hex"][:12], regist_ascii]
    if any(n and len(n) >= 6 and n.lower() in log.lower() for n in needles):
        leaks.append(h["nickname"] or h["mac"])
print("LEAK in log for:", leaks) if leaks else print("no key material in log")
PY
```
Run it yourself, as the user, not through Claude: Claude is denied read access to `secrets/`.

## Regression list (grows per phase)

- [ ] App launches to its first page within 3 s, no crash.
- [ ] Stream to stock PS5 starts, shows home screen, controller works, audio plays.
- [ ] Options+Circle ends the stream and returns to the UI. A second stream works without relaunch.
- [ ] (03+) Target in Rest Mode → Wake → stream starts.
- [ ] (04+) Fresh install → register via PIN → stream.
- [ ] (remote address) Router forwards the host's ports, the console has a remote address. Client PS5 on a phone hotspot: the card shows *Ready · remote* or *Standby · remote*, Cross wakes it if needed and streams. Back on the home network the card drops the marker and streams over the LAN. `debug.log` holds `remote=1` flags and `[remote]`, never the address or the name.
