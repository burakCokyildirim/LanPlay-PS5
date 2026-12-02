#!/usr/bin/env python3
"""Convert a chiaki-ng settings export (.ini) into LanPlay's lan_hosts.json.

chiaki-ng (desktop) -> Settings -> Export Settings writes a QSettings INI file.
Registered consoles live in the [registered_hosts] array and manually added
addresses in [manual_hosts] ("host" plus the console's "registered_mac").
chiaki-ng keeps a manual remote connection (public IP or DDNS name) there too:
an address only reachable from outside the home, a public IPv4 or a DNS name
outside the local-only suffixes, becomes "remote_host"; any other one is the
console's LAN "host". Binary fields are stored as Qt "@ByteArray(...)" values
with Qt's INI escaping, which this script decodes without needing Qt.

On macOS the live chiaki-ng settings (~/Library/Preferences/com.chiaki.Chiaki.plist)
can be read directly instead of an export: pass the .plist path.

Usage:
    python3 tools/lan/chiaki-ini-to-hosts.py chiaki-export.ini \
        [--ip AA:BB:CC:DD:EE:FF=192.168.1.50] [-o secrets/lan_hosts.json]
    python3 tools/lan/chiaki-ini-to-hosts.py ~/Library/Preferences/com.chiaki.Chiaki.plist --ip ...

The output contains Remote Play registration keys. Treat it as a secret:
keep it under secrets/ (git-ignored) and never paste it into chats or issues.
"""
from __future__ import annotations

import argparse
import json
import os
import plistlib
import re
import sys
from pathlib import Path

PS5_TARGET_MIN = 1000000  # ChiakiTarget values >= 1000000 are PS5 (PS5_1 = 1000100)
REGIST_KEY_SIZE = 0x10    # CHIAKI_SESSION_AUTH_SIZE
RP_KEY_SIZE = 0x10        # ChiakiRegisteredHost.rp_key -> ChiakiConnectInfo.morning
MAC_SIZE = 6
# DNS names that only resolve inside a home network (mDNS, router names).
LOCAL_NAME_SUFFIXES = (".local", ".lan", ".home", ".home.arpa", ".internal", ".localdomain",
                       ".fritz.box")
DNS_LABEL = re.compile(r"[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?")
IPV4_PART = re.compile(r"0|[1-9][0-9]{0,2}")

_SIMPLE_ESCAPES = {
    "a": "\a", "b": "\b", "f": "\f", "n": "\n", "r": "\r", "t": "\t",
    "v": "\v", '"': '"', "'": "'", "?": "?", "\\": "\\",
}
_HEX = "0123456789abcdefABCDEF"
_OCT = "01234567"


def qt_ini_unescape(raw: str) -> list[str]:
    """Decode one QSettings INI value into its string list.

    Mirrors QSettingsPrivate::iniUnescapedStringList: double quotes toggle
    quoting, backslash escapes (simple, \\xHH..., octal), and unquoted commas
    split the value into a list.
    """
    out: list[str] = []
    cur: list[str] = []
    in_quotes = False
    i = 0
    n = len(raw)
    while i < n:
        ch = raw[i]
        if ch == '"':
            in_quotes = not in_quotes
            i += 1
        elif ch == "\\":
            i += 1
            if i >= n:
                break
            esc = raw[i]
            if esc in _SIMPLE_ESCAPES:
                cur.append(_SIMPLE_ESCAPES[esc])
                i += 1
            elif esc in "xX":
                i += 1
                start = i
                while i < n and raw[i] in _HEX:
                    i += 1
                digits = raw[start:i]
                cur.append(chr(int(digits, 16) & 0xFFFF) if digits else "")
            elif esc in _OCT:
                start = i
                while i < n and raw[i] in _OCT:
                    i += 1
                cur.append(chr(int(raw[start:i], 8) & 0xFFFF))
            else:
                cur.append(esc)
                i += 1
        elif ch == "," and not in_quotes:
            out.append("".join(cur))
            cur = []
            i += 1
        else:
            cur.append(ch)
            i += 1
    out.append("".join(cur))
    return out


def qt_value(raw: str) -> bytes | str:
    """Return bytes for @ByteArray(...) values, otherwise the plain string."""
    # Callers pass the raw text after '='; Qt quotes values whose edges are spaces.
    parts = qt_ini_unescape(raw.strip())
    value = ",".join(parts)
    if value.startswith("@ByteArray(") and value.endswith(")"):
        inner = value[len("@ByteArray("):-1]
        return bytes(ord(c) & 0xFF for c in inner)
    return value


def parse_ini(text: str) -> dict[str, dict[str, str]]:
    sections: dict[str, dict[str, str]] = {}
    current = sections.setdefault("General", {})
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith(";"):
            continue
        if stripped.startswith("[") and stripped.endswith("]"):
            current = sections.setdefault(stripped[1:-1], {})
            continue
        if "=" not in line:
            continue
        key, value = line.split("=", 1)
        current[key.strip()] = value
    return sections


def read_array(section: dict[str, str]) -> list[dict[str, bytes | str]]:
    items: dict[int, dict[str, bytes | str]] = {}
    for key, raw in section.items():
        m = re.fullmatch(r"(\d+)\\(.+)", key)
        if not m:
            continue
        items.setdefault(int(m.group(1)), {})[m.group(2)] = qt_value(raw)
    return [items[k] for k in sorted(items)]


def fmt_mac(mac: bytes) -> str:
    return ":".join(f"{b:02x}" for b in mac)


def as_bytes(value: bytes | str | None) -> bytes:
    if isinstance(value, bytes):
        return value
    return b""


Entries = list[dict[str, "bytes | str"]]


def entries_from_ini(ini_text: str) -> tuple[Entries, Entries]:
    sections = parse_ini(ini_text)
    return (read_array(sections.get("registered_hosts", {})),
            read_array(sections.get("manual_hosts", {})))


def entries_from_plist(data: bytes) -> tuple[Entries, Entries]:
    """QSettings on macOS flattens arrays to 'registered_hosts.<n>.<field>' keys."""
    flat = plistlib.loads(data)

    def array(name: str) -> Entries:
        items: dict[int, dict] = {}
        for key, value in flat.items():
            m = re.fullmatch(re.escape(name) + r"\.(\d+)\.(.+)", key)
            if m:
                items.setdefault(int(m.group(1)), {})[m.group(2)] = (
                    value if isinstance(value, (bytes, str)) else str(value))
        return [items[k] for k in sorted(items)]

    return array("registered_hosts"), array("manual_hosts")


def parse_ipv4(text: str) -> list[int] | None:
    parts = text.split(".")
    if len(parts) != 4 or not all(IPV4_PART.fullmatch(part) for part in parts):
        return None
    octets = [int(part) for part in parts]
    return octets if all(octet <= 255 for octet in octets) else None


def remote_address(host: str) -> str | None:
    """The address in LanPlay's "remote_host" form when `host` can only be a
    manual remote connection: a public IPv4, or a DNS name with a dot outside
    LOCAL_NAME_SUFFIXES (lowercase, no trailing dot). None for anything else."""
    text = host.strip()
    octets = parse_ipv4(text)
    if octets is not None:
        first, second = octets[0], octets[1]
        private = (first == 10 or (first == 172 and 16 <= second <= 31) or
                   (first == 192 and second == 168) or (first == 169 and second == 254))
        usable = first not in (0, 127) and first < 224
        return text if usable and not private else None
    name = text.lower()
    if name.endswith("."):
        name = name[:-1]
    labels = name.split(".")
    if len(labels) < 2 or len(name) > 253 or name.endswith(LOCAL_NAME_SUFFIXES):
        return None
    if not all(DNS_LABEL.fullmatch(label) for label in labels) or labels[-1].isdigit():
        return None
    return name


def build_hosts(registered: Entries, manual: Entries, ip_overrides: dict[str, str]) -> list[dict]:

    ip_by_mac: dict[str, str] = {}
    remote_by_mac: dict[str, str] = {}
    for entry in manual:
        mac = as_bytes(entry.get("registered_mac"))
        host = entry.get("host")
        if len(mac) == MAC_SIZE and isinstance(host, str) and host:
            remote = remote_address(host)
            if remote:
                remote_by_mac[fmt_mac(mac)] = remote
            else:
                ip_by_mac[fmt_mac(mac)] = host
    ip_by_mac.update(ip_overrides)

    hosts = []
    for entry in registered:
        mac = as_bytes(entry.get("server_mac"))
        regist_key = as_bytes(entry.get("rp_regist_key"))
        rp_key = as_bytes(entry.get("rp_key"))
        if len(mac) != MAC_SIZE or len(regist_key) != REGIST_KEY_SIZE or len(rp_key) != RP_KEY_SIZE:
            print(f"skipping malformed registered host: {entry.get('server_nickname')!r}", file=sys.stderr)
            continue
        target = int(str(entry.get("target", "0")) or 0)
        mac_s = fmt_mac(mac)
        host = {
            "nickname": str(entry.get("server_nickname", "")),
            "mac": mac_s,
            "target": target,
            "ps5": target >= PS5_TARGET_MIN,
            "host": ip_by_mac.get(mac_s, ""),
        }
        if mac_s in remote_by_mac:
            host["remote_host"] = remote_by_mac[mac_s]
        host["regist_key_hex"] = regist_key.hex()
        host["rp_key_hex"] = rp_key.hex()
        host["rp_key_type"] = int(str(entry.get("rp_key_type", "0")) or 0)
        hosts.append(host)
    return hosts


def parse_ip_overrides(values: list[str]) -> dict[str, str]:
    result = {}
    for item in values:
        if "=" not in item:
            raise SystemExit(f"--ip expects MAC=IP, got {item!r}")
        mac, ip = item.split("=", 1)
        result[mac.strip().lower().replace("-", ":")] = ip.strip()
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("ini", type=Path, help="chiaki-ng exported settings .ini, or the macOS .plist")
    parser.add_argument("--ip", action="append", default=[], metavar="MAC=IP",
                        help="console IP for a MAC (repeatable); overrides [manual_hosts]")
    parser.add_argument("--only", action="append", default=[], metavar="MAC",
                        help="keep only these consoles (repeatable); order is preserved")
    parser.add_argument("-o", "--output", type=Path, default=Path("secrets/lan_hosts.json"))
    args = parser.parse_args()

    if args.ini.suffix == ".plist":
        registered, manual = entries_from_plist(args.ini.read_bytes())
    else:
        registered, manual = entries_from_ini(args.ini.read_text(encoding="latin-1"))
    hosts = build_hosts(registered, manual, parse_ip_overrides(args.ip))
    if args.only:
        wanted = [m.strip().lower().replace("-", ":") for m in args.only]
        hosts = [h for m in wanted for h in hosts if h["mac"] == m]
    if not hosts:
        print("no registered hosts found in the export", file=sys.stderr)
        return 1

    args.output.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(args.output, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as fh:
        json.dump({"version": 1, "hosts": hosts}, fh, indent=2)
        fh.write("\n")

    for h in hosts:
        ip = h["host"] or "NO IP - pass --ip " + h["mac"] + "=<console-ip>"
        remote = "  (remote address set)" if "remote_host" in h else ""
        print(f"{h['nickname'] or '(unnamed)'}  {h['mac']}  {'PS5' if h['ps5'] else 'PS4'}  {ip}{remote}")
    print(f"wrote {len(hosts)} host(s) to {args.output} (keys not printed)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
