#!/usr/bin/env python3
"""Small FTP helper for LanPlay development on a jailbroken PS5.

Uses the same environment variables as tools/deploy.sh:
    PS5_HOST (required), FTP_PORT (default 2121),
    PS5_FTP_USER (default anonymous), PS5_FTP_PASSWORD (default codex)

The app sandbox path that backs /download0 is set by PS5_APPDATA_DIR and
defaults to /mnt/sandbox/<TITLE_ID>_000/download0 (verified in phase 00).
That mount only exists while LanPlay is running; on disk, /download0 is the
PFS image /user/download/<TITLE_ID>/download0.dat.

Commands:
    ls [PATH]                 list a remote directory (default: app data dir)
    pull-log [-o FILE]        download debug.log (default: build/logs/debug-<ts>.log)
    push-hosts FILE           upload FILE as lan_hosts.json into the app data dir
    rm-hosts                  delete lan_hosts.json from the app data dir
"""
from __future__ import annotations

import argparse
import datetime as dt
import ftplib
import json
import os
import posixpath
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# /download0 is a PFS image (/user/download/<TITLE_ID>/download0.dat); its files are
# only reachable over FTP through the sandbox mount while the app is running.
DEFAULT_APPDATA_TEMPLATE = "/mnt/sandbox/{title_id}_000/download0"


def title_id() -> str:
    param = json.loads((ROOT / "sce_sys" / "param.json").read_text(encoding="utf-8"))
    return param["titleId"]


def appdata_dir() -> str:
    return os.environ.get("PS5_APPDATA_DIR") or DEFAULT_APPDATA_TEMPLATE.format(title_id=title_id())


def connect() -> ftplib.FTP:
    host = os.environ.get("PS5_HOST", "").strip()
    if not host:
        raise SystemExit("PS5_HOST is not set (e.g. export PS5_HOST=192.168.1.40)")
    port = int(os.environ.get("FTP_PORT", "2121"))
    ftp = ftplib.FTP()
    ftp.connect(host, port, timeout=10)
    ftp.login(os.environ.get("PS5_FTP_USER", "anonymous"), os.environ.get("PS5_FTP_PASSWORD", "codex"))
    return ftp


def cmd_ls(args: argparse.Namespace) -> int:
    path = args.path or appdata_dir()
    with connect() as ftp:
        try:
            ftp.retrlines(f"LIST {path}")
        except ftplib.error_perm as exc:
            print(f"cannot list {path}: {exc}", file=sys.stderr)
            return 1
    return 0


def cmd_pull_log(args: argparse.Namespace) -> int:
    remote = posixpath.join(appdata_dir(), "debug.log")
    out = Path(args.output) if args.output else ROOT / "build" / "logs" / (
        "debug-" + dt.datetime.now().strftime("%Y%m%d-%H%M%S") + ".log")
    out.parent.mkdir(parents=True, exist_ok=True)
    with connect() as ftp, open(out, "wb") as fh:
        try:
            ftp.retrbinary(f"RETR {remote}", fh.write)
        except ftplib.error_perm as exc:
            print(f"cannot fetch {remote}: {exc}", file=sys.stderr)
            out.unlink(missing_ok=True)
            return 1
    latest = out.parent / "latest.log"
    if out.name != latest.name:
        latest.unlink(missing_ok=True)
        latest.symlink_to(out.name)
    print(f"saved {out} ({out.stat().st_size} bytes); build/logs/latest.log points to it")
    return 0


def cmd_push_hosts(args: argparse.Namespace) -> int:
    src = Path(args.file)
    data = json.loads(src.read_text(encoding="utf-8"))
    if data.get("version") != 1 or not data.get("hosts"):
        raise SystemExit(f"{src} is not a lan_hosts.json v1 document")
    missing = [h.get("nickname") or h.get("mac") for h in data["hosts"] if not h.get("host")]
    if missing:
        raise SystemExit(f"hosts without an IP: {missing}; re-run the converter with --ip")
    remote = posixpath.join(appdata_dir(), "lan_hosts.json")
    with connect() as ftp, open(src, "rb") as fh:
        ftp.storbinary(f"STOR {remote}", fh)
    print(f"uploaded {len(data['hosts'])} host(s) to {remote}")
    return 0


def cmd_rm_hosts(_: argparse.Namespace) -> int:
    remote = posixpath.join(appdata_dir(), "lan_hosts.json")
    with connect() as ftp:
        try:
            ftp.sendcmd(f"DELE {remote}")
        except ftplib.error_perm as exc:
            print(f"cannot delete {remote}: {exc}", file=sys.stderr)
            return 1
    print(f"deleted {remote}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="LanPlay PS5 FTP helper")
    sub = parser.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("ls"); p.add_argument("path", nargs="?"); p.set_defaults(fn=cmd_ls)
    p = sub.add_parser("pull-log"); p.add_argument("-o", "--output"); p.set_defaults(fn=cmd_pull_log)
    p = sub.add_parser("push-hosts"); p.add_argument("file"); p.set_defaults(fn=cmd_push_hosts)
    p = sub.add_parser("rm-hosts"); p.set_defaults(fn=cmd_rm_hosts)
    args = parser.parse_args()
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
