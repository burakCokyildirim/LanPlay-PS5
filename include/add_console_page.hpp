// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The "Add console" phone page served by the setup HTTP server (GET /).
// Fully static: console lists and results come from the JSON endpoints
// documented in docs/ARCHITECTURE.md ("Setup page endpoints").
//
// The page is the concatenation of every LANPLAY_* raw string below, in file
// order. tests/web/add_console_page.test.mjs relies on that: it rebuilds the
// page, runs its logic in Node against tools/lan/chiaki-ini-to-hosts.py and a
// fake PS5, and checks the CSP script hash in kAddConsolePageHead. After
// editing a script piece, run `make web-test` and update the sha256 it prints.
//
// One page for every build. Its "Play over PSN" part stays hidden until
// GET /account/status says the user turned it on in Settings on the PS5.

#include <string>
#include <string_view>

namespace lanplay {

inline constexpr std::string_view kAddConsolePageHead = R"LANPLAY_HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'sha256-+HIGR/21U6NQ2Jr6ydDaolB1QfMpOC0ikEB+0FApEik='; style-src 'unsafe-inline'; connect-src 'self'; img-src data:; base-uri 'none'; form-action 'none'">
<meta name="referrer" content="no-referrer">
<title>LanPlay · Add console</title>
<style>
:root{--bg:#0c0e11;--panel:#15181d;--sunken:#0f1115;--line:#272c35;--text:#eef1f5;--muted:#9aa3b2;
--accent:#4c8dff;--accent-ink:#04101f;--ok:#62d69d;--bad:#ff7d73;--radius:16px;
--mono:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;
font-family:system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;color-scheme:dark}
@media (prefers-color-scheme:light){:root{--bg:#eef0f3;--panel:#fff;--sunken:#f6f7f9;--line:#d9dde4;
--text:#12151a;--muted:#596273;--accent:#1d5fe0;--accent-ink:#fff;--ok:#12764a;--bad:#c2302a;color-scheme:light}}
*{box-sizing:border-box}
body{margin:0;min-height:100vh;background:var(--bg);color:var(--text);
background-image:radial-gradient(120% 60% at 50% -10%,color-mix(in srgb,var(--accent) 16%,transparent),transparent 70%)}
main{max-width:520px;margin:0 auto;padding:28px 16px 40px}
.brand{margin:0;font:600 12px/1 var(--mono);letter-spacing:.18em;text-transform:uppercase;color:var(--accent)}
h1{margin:8px 0 6px;font-size:30px;line-height:1.1;letter-spacing:-.02em}
.lede{margin:0 0 22px;color:var(--muted);line-height:1.5}
.tabs{display:grid;grid-template-columns:1fr 1fr;gap:4px;padding:4px;margin-bottom:14px;
background:var(--panel);border:1px solid var(--line);border-radius:999px}
.tabs button{min-height:44px;border:0;border-radius:999px;background:none;color:var(--muted);
font-family:inherit;font-size:15px;font-weight:600;cursor:pointer;transition:background .15s,color .15s}
.tabs button[aria-selected=true]{background:var(--accent);color:var(--accent-ink)}
.card{background:var(--panel);border:1px solid var(--line);border-radius:var(--radius);padding:6px 18px 20px;
box-shadow:0 18px 50px -30px #000}
label,.label{display:block;margin:18px 0 7px;font-weight:650}
input,select,textarea{width:100%;min-height:50px;padding:11px 13px;border:1px solid var(--line);border-radius:11px;
background:var(--sunken);color:var(--text);font-family:inherit;font-size:17px}
textarea{min-height:96px;resize:vertical;font-family:var(--mono);font-size:14px}
input[type=file]{padding:12px;font-size:15px}
input[type=checkbox]{width:24px;height:24px;min-height:0;margin:2px 0 0;accent-color:var(--accent)}
.code{font-family:var(--mono);font-size:24px;letter-spacing:.2em}
:focus-visible{outline:2px solid var(--accent);outline-offset:2px}
.hint{margin:7px 0 0;color:var(--muted);font-size:14px;line-height:1.5}
.hint.first{margin-top:16px}
details.hint summary{cursor:pointer;color:var(--accent);font-weight:600}
.link{margin-top:8px;padding:6px 0;border:0;background:none;color:var(--accent);font-family:inherit;font-size:14px;font-weight:600;cursor:pointer}
.button{display:block;margin-top:14px;padding:13px;border:1px solid var(--accent);border-radius:13px;background:none;
color:var(--accent);font-family:inherit;font-size:16px;font-weight:650;text-align:center;text-decoration:none;cursor:pointer}
.button:disabled{opacity:.45;cursor:default}
button.button{width:100%}
.check{display:flex;gap:12px;align-items:center;font-weight:400}
.check input{flex:none}
[hidden]{display:none!important}
.link+.link{margin-left:18px}
.primary{width:100%;min-height:54px;margin-top:22px;border:0;border-radius:13px;background:var(--accent);
color:var(--accent-ink);font-family:inherit;font-size:17px;font-weight:700;cursor:pointer;
box-shadow:0 10px 30px -14px var(--accent);transition:transform .12s,opacity .15s}
.primary:active{transform:scale(.98)}
.primary:disabled{opacity:.45;cursor:default;box-shadow:none}
.status{min-height:22px;margin:16px 0 0;padding-left:11px;border-left:3px solid transparent;line-height:1.5}
.status:empty{border-color:transparent}
.status[data-kind=busy]{border-color:var(--accent)}
.status[data-kind=ok]{border-color:var(--ok);color:var(--ok)}
.status[data-kind=error]{border-color:var(--bad);color:var(--bad)}
.console-row{display:grid;grid-template-columns:auto 1fr;gap:2px 12px;padding:14px 0;border-top:1px solid var(--line)}
.console-row:first-child{margin-top:16px}
.console-row label{margin:0}
.console-row .hint{margin:0 0 8px}
.console-row input:not([type]),.console-row input[type=text]{grid-column:2}
footer{margin-top:28px;color:var(--muted);font-size:12px;line-height:1.55}
.psn{margin-top:18px}
.psn h2{margin:16px 0 0;font-size:20px;letter-spacing:-.01em}
.tag{margin-left:6px;padding:2px 8px;border:1px solid var(--line);border-radius:999px;color:var(--muted);
font-size:12px;font-weight:600;vertical-align:middle}
@media (prefers-reduced-motion:reduce){*{transition:none!important}}
</style></head><body><main>
<header><p class="brand">LanPlay</p><h1>Add a console</h1>
<p class="lede">Link a PS5 on this network so LanPlay can stream it. Keep LanPlay open on your PS5 while you do this.</p></header>
<nav class="tabs" role="tablist" aria-label="How to add a console">
<button type="button" role="tab" id="tab-pin" aria-controls="panel-pin" aria-selected="true">Link with PIN</button>
<button type="button" role="tab" id="tab-import" aria-controls="panel-import" aria-selected="false">Import chiaki-ng</button>
</nav>
<section class="card" id="panel-pin" role="tabpanel" aria-labelledby="tab-pin">
<form id="pin-form" novalidate>
<label for="console">Console</label>
<select id="console"></select>
<button type="button" class="link" id="refresh">Search again</button>
<div id="manual-wrap" hidden><label for="address">Console IP address</label>
<input id="address" type="text" inputmode="decimal" autocomplete="off" spellcheck="false" placeholder="192.168.1.50"></div>
<label for="pin">PIN</label>
<input id="pin" class="code" type="text" inputmode="numeric" autocomplete="one-time-code" maxlength="9" placeholder="0000 0000">
<p class="hint">On that console open Settings › System › Remote Play › Link Device. Enter the code it shows and keep the screen open until this page says the console was added.</p>
<div id="account-wrap">
<label for="account">PSN account ID</label>
<input id="account" type="text" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="AbCdEfGhIjk=">
<details class="hint"><summary>Where do I find it?</summary>
<p>It belongs to the PSN user who is signed in on that console: 12 base64 characters ending in “=”. chiaki-ng shows it under Register Console › PSN Account-ID › Get Account ID. A numeric account ID from a lookup site works too; this page converts it.</p></details>
</div>
<div id="saved-account" hidden><p class="label">PSN account ID</p>
<p class="hint">Uses the account of your PSN sign-in below. This page never sees its ID.</p>
<button type="button" class="link" id="other-account">Use another account ID</button></div>
<button type="button" class="link" id="use-saved" hidden>Use the account of the PSN sign-in</button>
)LANPLAY_HTML";

inline constexpr std::string_view kAddConsolePageForm = R"LANPLAY_HTML(<button class="primary" id="register" type="submit">Register console</button>
<p class="status" id="pin-status" role="status" aria-live="polite"></p>
</form>
</section>
<section class="card" id="panel-import" role="tabpanel" aria-labelledby="tab-import" hidden>
<p class="hint first">On your computer, in chiaki-ng: Settings › Export Settings. Open that .ini file here. It is read on this device; only the consoles you pick are sent to the PS5. A remote address (chiaki-ng’s manual remote connection) comes along for playing away from home.</p>
<label for="ini">chiaki-ng settings file</label>
<input id="ini" type="file" accept=".ini,text/plain">
<div id="import-list"></div>
<button class="primary" id="import" type="button" disabled>Import selected</button>
<p class="status" id="import-status" role="status" aria-live="polite"></p>
</section>
<section class="card psn" id="psn" hidden aria-labelledby="psn-title">
<h2 id="psn-title">Play over PSN <span class="tag">experimental</span></h2>
<div id="psn-out">
<p class="hint first">Sign in on Sony’s own page with the PSN account of the PS5 you want to play from anywhere. Your password goes to Sony only. The PS5 keeps the sign-in in one file: it reaches that console over PSN and fills in the account ID when you add a console.</p>
<a class="button" id="login" target="_blank" rel="noopener noreferrer">1. Sign in with PSN</a>
<label for="redirect">2. Paste the address of the last page</label>
<textarea id="redirect" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="remoteplay.dl.playstation.net/remoteplay/redirect?code=…"></textarea>
<p class="hint">After signing in, the page only says “redirect”. Copy its whole address. It works once, for a few minutes.</p>
<button type="button" class="button" id="signin">3. Finish signing in</button>
</div>
<div id="psn-in" hidden>
<p class="hint first">Signed in. LanPlay can play your PS5 over PSN and uses this account when you add a console. Turning Play over PSN off in Settings also signs out.</p>
<button type="button" class="button" id="signout">Sign out</button>
</div>
<p class="status" id="signin-status" role="status" aria-live="polite"></p>
</section>
<footer>LanPlay is an independent, unofficial project. It is not affiliated with or endorsed by Sony Interactive Entertainment. Registration keys only travel between this device and your PS5.</footer>
</main><script>)LANPLAY_HTML";

// Pure logic, no DOM: the chiaki-ng .ini decoder (a line-by-line port of
// tools/lan/chiaki-ini-to-hosts.py, including its Qt INI escaping rules and
// Python's str.strip/splitlines/int semantics) and input normalisation.
inline constexpr std::string_view kAddConsoleLogicJs = R"LANPLAY_JS(
const ChiakiIni = (() => {
  'use strict';
  const PS5_TARGET_MIN = 1000000;
  const REGIST_KEY_SIZE = 0x10;
  const RP_KEY_SIZE = 0x10;
  const MAC_SIZE = 6;
  const SIMPLE_ESCAPES = { a: '\x07', b: '\b', f: '\f', n: '\n', r: '\r', t: '\t', v: '\v',
    '"': '"', "'": "'", '?': '?', '\\': '\\' };
  const HEX = '0123456789abcdefABCDEF';
  const OCT = '01234567';
  // Line boundaries of Python's str.splitlines() that can occur in latin-1 text.
  const LINE_BREAK = /\r\n|[\n\v\f\r\x1c\x1d\x1e\x85]/;
  const ARRAY_KEY = /^([0-9]+)\\([\s\S]+)$/;
  const LOCAL_NAME_SUFFIXES = ['.local', '.lan', '.home', '.home.arpa', '.internal', '.localdomain',
    '.fritz.box'];
  const DNS_LABEL = /^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$/;
  const IPV4_PART = /^(?:0|[1-9][0-9]{0,2})$/;

  // Python's str.isspace() for U+0000..U+00FF.
  function isPySpace(ch) {
    return ch === ' ' || (ch >= '\t' && ch <= '\r') || (ch >= '\x1c' && ch <= '\x1f') ||
      ch === '\x85' || ch === '\xa0';
  }

  function pyStrip(text) {
    let start = 0;
    let end = text.length;
    while (start < end && isPySpace(text[start])) start++;
    while (end > start && isPySpace(text[end - 1])) end--;
    return text.slice(start, end);
  }

  // Python int(str) for base-10 text.
  function pyInt(text) {
    const value = pyStrip(text);
    if (!/^[+-]?[0-9]+(?:_[0-9]+)*$/.test(value)) throw new Error('invalid number in settings file');
    const number = Number(value.replace(/_/g, ''));
    return number === 0 ? 0 : number;
  }

  // Python str(bytes), e.g. b'PS5'.
  function pyBytesRepr(bytes) {
    const hasSingle = bytes.includes(0x27);
    const quote = hasSingle && !bytes.includes(0x22) ? '"' : "'";
    let out = 'b' + quote;
    for (const byte of bytes) {
      if (byte === quote.charCodeAt(0) || byte === 0x5c) out += '\\' + String.fromCharCode(byte);
      else if (byte === 0x09) out += '\\t';
      else if (byte === 0x0a) out += '\\n';
      else if (byte === 0x0d) out += '\\r';
      else if (byte < 0x20 || byte >= 0x7f) out += '\\x' + byte.toString(16).padStart(2, '0');
      else out += String.fromCharCode(byte);
    }
    return out + quote;
  }

  function pyStr(value) {
    return value instanceof Uint8Array ? pyBytesRepr(value) : String(value);
  }

  // Bytes -> string with one char per byte, like Python's latin-1 codec. (The
  // WHATWG "latin1" TextDecoder is windows-1252 and would change 0x80..0x9f.)
  function latin1(bytes) {
    let text = '';
    for (let i = 0; i < bytes.length; i += 8192)
      text += String.fromCharCode.apply(null, bytes.subarray(i, i + 8192));
    return text;
  }

  // QSettingsPrivate::iniUnescapedStringList, as qt_ini_unescape() in the script.
  function qtIniUnescape(raw) {
    const out = [];
    let cur = '';
    let inQuotes = false;
    let i = 0;
    const n = raw.length;
    while (i < n) {
      const ch = raw[i];
      if (ch === '"') {
        inQuotes = !inQuotes;
        i++;
      } else if (ch === '\\') {
        i++;
        if (i >= n) break;
        const esc = raw[i];
        if (Object.prototype.hasOwnProperty.call(SIMPLE_ESCAPES, esc)) {
          cur += SIMPLE_ESCAPES[esc];
          i++;
        } else if (esc === 'x' || esc === 'X') {
          i++;
          let value = 0;
          let digits = 0;
          while (i < n && HEX.includes(raw[i])) {
            value = (value * 16 + parseInt(raw[i], 16)) & 0xffff;
            digits++;
            i++;
          }
          if (digits) cur += String.fromCharCode(value);
        } else if (OCT.includes(esc)) {
          let value = 0;
          while (i < n && OCT.includes(raw[i])) {
            value = (value * 8 + (raw.charCodeAt(i) - 48)) & 0xffff;
            i++;
          }
          cur += String.fromCharCode(value);
        } else {
          cur += esc;
          i++;
        }
      } else if (ch === ',' && !inQuotes) {
        out.push(cur);
        cur = '';
        i++;
      } else {
        cur += ch;
        i++;
      }
    }
    out.push(cur);
    return out;
  }

  // Uint8Array for @ByteArray(...) values, otherwise the plain string.
  function qtValue(raw) {
    const value = qtIniUnescape(pyStrip(raw)).join(',');
    if (value.startsWith('@ByteArray(') && value.endsWith(')')) {
      const inner = value.slice('@ByteArray('.length, -1);
      const bytes = new Uint8Array(inner.length);
      for (let i = 0; i < inner.length; i++) bytes[i] = inner.charCodeAt(i) & 0xff;
      return bytes;
    }
    return value;
  }

  function parseIni(text) {
    const sections = new Map([['General', new Map()]]);
    let current = sections.get('General');
    for (const line of text.split(LINE_BREAK)) {
      const stripped = pyStrip(line);
      if (!stripped || stripped.startsWith(';')) continue;
      if (stripped.startsWith('[') && stripped.endsWith(']')) {
        const name = stripped.slice(1, -1);
        if (!sections.has(name)) sections.set(name, new Map());
        current = sections.get(name);
        continue;
      }
      const eq = line.indexOf('=');
      if (eq < 0) continue;
      current.set(pyStrip(line.slice(0, eq)), line.slice(eq + 1));
    }
    return sections;
  }

  function readArray(section) {
    const items = new Map();
    for (const [key, raw] of section || []) {
      const match = ARRAY_KEY.exec(key);
      if (!match) continue;
      const index = BigInt(match[1]);
      if (!items.has(index)) items.set(index, new Map());
      items.get(index).set(match[2], qtValue(raw));
    }
    return [...items.keys()].sort((a, b) => (a < b ? -1 : a > b ? 1 : 0)).map((k) => items.get(k));
  }

  const hex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
  const fmtMac = (mac) => Array.from(mac, (b) => b.toString(16).padStart(2, '0')).join(':');
  const asBytes = (value) => (value instanceof Uint8Array ? value : new Uint8Array(0));
  const field = (entry, name, fallback) => (entry.has(name) ? entry.get(name) : fallback);

  function intField(entry, name) {
    const text = pyStr(field(entry, name, '0'));
    return text === '' ? 0 : pyInt(text);
  }

  function entriesFromIni(text) {
    const sections = parseIni(text);
    return { registered: readArray(sections.get('registered_hosts')),
             manual: readArray(sections.get('manual_hosts')) };
  }

  function parseIpv4(text) {
    const parts = text.split('.');
    if (parts.length !== 4 || !parts.every((part) => IPV4_PART.test(part))) return null;
    const octets = parts.map(Number);
    return octets.every((octet) => octet <= 255) ? octets : null;
  }

  // remote_address(): a manual remote connection (public IPv4, or a DNS name
  // outside the local-only suffixes) in "remote_host" form, else null.
  function remoteAddress(host) {
    const text = pyStrip(host);
    const octets = parseIpv4(text);
    if (octets) {
      const [first, second] = octets;
      const isPrivate = first === 10 || (first === 172 && second >= 16 && second <= 31) ||
        (first === 192 && second === 168) || (first === 169 && second === 254);
      const usable = first !== 0 && first !== 127 && first < 224;
      return usable && !isPrivate ? text : null;
    }
    let name = text.toLowerCase();
    if (name.endsWith('.')) name = name.slice(0, -1);
    const labels = name.split('.');
    if (labels.length < 2 || name.length > 253 || LOCAL_NAME_SUFFIXES.some((suffix) => name.endsWith(suffix)))
      return null;
    if (!labels.every((label) => DNS_LABEL.test(label)) || /^[0-9]+$/.test(labels[labels.length - 1]))
      return null;
    return name;
  }

  // build_hosts(); ipOverrides maps a lower-case "aa:bb:..." MAC to an IP and
  // wins over [manual_hosts], like --ip. Also returns the skipped entries.
  function buildHosts(registered, manual, ipOverrides) {
    const ipByMac = new Map();
    const remoteByMac = new Map();
    for (const entry of manual) {
      const mac = asBytes(entry.get('registered_mac'));
      const host = entry.get('host');
      if (mac.length !== MAC_SIZE || typeof host !== 'string' || !host) continue;
      const remote = remoteAddress(host);
      if (remote) remoteByMac.set(fmtMac(mac), remote);
      else ipByMac.set(fmtMac(mac), host);
    }
    for (const [mac, ip] of ipOverrides || []) ipByMac.set(mac, ip);
    const hosts = [];
    let skipped = 0;
    for (const entry of registered) {
      const mac = asBytes(entry.get('server_mac'));
      const registKey = asBytes(entry.get('rp_regist_key'));
      const rpKey = asBytes(entry.get('rp_key'));
      if (mac.length !== MAC_SIZE || registKey.length !== REGIST_KEY_SIZE || rpKey.length !== RP_KEY_SIZE) {
        skipped++;
        continue;
      }
      const target = intField(entry, 'target');
      const macText = fmtMac(mac);
      const host = {
        nickname: pyStr(field(entry, 'server_nickname', '')),
        mac: macText,
        target,
        ps5: target >= PS5_TARGET_MIN,
        host: ipByMac.has(macText) ? ipByMac.get(macText) : '',
      };
      if (remoteByMac.has(macText)) host.remote_host = remoteByMac.get(macText);
      host.regist_key_hex = hex(registKey);
      host.rp_key_hex = hex(rpKey);
      host.rp_key_type = intField(entry, 'rp_key_type');
      hosts.push(host);
    }
    return { hosts, skipped };
  }

  // File bytes -> {version: 1, hosts: [...], skipped: n}. Throws on files the
  // script would also reject.
  function convert(bytes, ipOverrides) {
    const { registered, manual } = entriesFromIni(latin1(bytes));
    const { hosts, skipped } = buildHosts(registered, manual, ipOverrides);
    return { version: 1, hosts, skipped };
  }

  return { convert, qtIniUnescape, qtValue, pyStrip };
})();

const AddConsoleInput = (() => {
  'use strict';
  const B64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
  const DNS_LABEL = /^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$/;

  // Same rules as lanplay::is_lan_ipv4().
  function isLanIpv4(text) {
    const parts = String(text).split('.');
    if (parts.length !== 4) return false;
    const octets = [];
    for (const part of parts) {
      if (!/^(?:0|[1-9][0-9]{0,2})$/.test(part) || Number(part) > 255) return false;
      octets.push(Number(part));
    }
    return octets[0] !== 0 && octets[0] !== 127 && octets[0] < 224;
  }

  // Same rules as lanplay::normalize_remote_address(): an IPv4 host address
  // or a DNS name (lowercase, no trailing dot); null otherwise.
  function normalizeRemoteAddress(text) {
    const value = String(text).trim();
    if (!value || value.length > 254) return null;
    if (/^[0-9.]+$/.test(value) && value.split('.').length === 4)
      return isLanIpv4(value) ? value : null;
    let name = value.toLowerCase();
    if (name.endsWith('.')) name = name.slice(0, -1);
    if (!name || name.length > 253 || name === 'localhost') return null;
    const labels = name.split('.');
    if (!labels.every((label) => DNS_LABEL.test(label))) return null;
    return /^[0-9]+$/.test(labels[labels.length - 1]) ? null : name;
  }

  // "1234 5678" -> "12345678"; null unless exactly 8 digits.
  function normalizePin(text) {
    const digits = String(text).replace(/[\s-]/g, '');
    return /^[0-9]{8}$/.test(digits) ? digits : null;
  }

  function base64(bytes) {
    let out = '';
    for (let i = 0; i < bytes.length; i += 3) {
      const chunk = (bytes[i] << 16) | ((bytes[i + 1] || 0) << 8) | (bytes[i + 2] || 0);
      const count = Math.min(3, bytes.length - i);
      for (let j = 0; j < 4; j++) out += j <= count ? B64[(chunk >> (18 - 6 * j)) & 63] : '=';
    }
    return out;
  }

  // Base64 account ID as entered, or a numeric account ID converted the way
  // chiaki-ng does (8 bytes, little endian). null if it cannot be valid.
  function normalizeAccountId(text) {
    const value = String(text).trim();
    if (/^[0-9]{12,20}$/.test(value)) {
      let number = BigInt(value);
      if (number >= 1n << 64n) return null;
      const bytes = [];
      for (let i = 0; i < 8; i++) {
        bytes.push(Number(number & 0xffn));
        number >>= 8n;
      }
      return base64(bytes);
    }
    // 11 base64 digits for 8 bytes; the last one must leave its 2 low bits zero.
    return /^[A-Za-z0-9+/_-]{10}[AEIMQUYcgkosw048]=?$/.test(value) ? value : null;
  }

  // account null: the PS5 uses the account it keeps; the page never sees its ID.
  function registBody(host, pin, account) {
    return account === null ? { host, pin, use_saved_account: true } : { host, pin, psn_account_id: account };
  }

  return { isLanIpv4, normalizeRemoteAddress, normalizePin, normalizeAccountId, registBody };
})();

const SigninInput = (() => {
  'use strict';
  const REDIRECT_MAX = 8192;
  const REDIRECT_HOST = 'remoteplay.dl.playstation.net';
  const REDIRECT_PATH = '/remoteplay/redirect';
  const LOGIN_HOST = 'auth.api.sonyentertainmentnetwork.com';
  const LOGIN_PATH = '/2.0/oauth/authorize';

  function parseHttps(text) {
    try {
      const url = new URL(text);
      return url.protocol === 'https:' && !url.username && !url.password && !url.port ? url : null;
    } catch (error) { return null; }
  }

  // The address Sony redirects to after signing in, or null. Like
  // cloudplay::valid_psn_redirect(), which the PS5 applies again: printable
  // ASCII, exactly that origin and path, then the query with a code.
  function normalizeRedirect(text) {
    if (typeof text !== 'string') return null;
    const value = text.trim();
    if (!value || value.length > REDIRECT_MAX || /[^\x21-\x7e]/.test(value)) return null;
    const url = parseHttps(value);
    if (!url || url.hostname !== REDIRECT_HOST || url.pathname !== REDIRECT_PATH) return null;
    if (!value.startsWith(url.origin + REDIRECT_PATH + '?')) return null;
    return url.searchParams.get('code') ? value : null;
  }

  function isLoginUrl(text) {
    const url = typeof text === 'string' ? parseHttps(text) : null;
    return !!url && url.hostname === LOGIN_HOST && url.pathname === LOGIN_PATH;
  }

  return { normalizeRedirect, isLoginUrl };
})();
)LANPLAY_JS";

// DOM wiring. Every value from the file or the PS5 is shown with textContent.
inline constexpr std::string_view kAddConsoleAppJs = R"LANPLAY_JS(
(() => {
  'use strict';
  const $ = (id) => document.getElementById(id);
  const MANUAL = '';
  const POLL_MS = 800;
  const POLL_LIMIT_MS = 60000;
  const MAX_FILE_BYTES = 1 << 20;
  const ACCOUNT_KEY = 'lanplay.psnAccountId';
  let consoles = { registered: [], discovered: [] };
  let pending = [];  // hosts read from the .ini (with keys) until they are imported
  const SIGNIN_LIMIT_MS = 150000;  // two HTTPS requests of 30 s each, and a DNS-over-HTTPS lookup
  let account = { enabled: false, signed_in: false };  // what the PS5 says, never an ID
  let useSaved = true;
  let queue = Promise.resolve();

  // The PS5 serves one connection at a time, so requests run one after another.
  function request(method, path, body) {
    const run = async () => {
      const init = { method, cache: 'no-store', headers: {} };
      if (body !== undefined) {
        init.headers['Content-Type'] = 'application/json';
        init.body = JSON.stringify(body);
      }
      const response = await fetch(path, init);
      let data = {};
      try { data = await response.json(); } catch (error) { data = {}; }
      return { ok: response.ok, status: response.status, data: data || {} };
    };
    const next = queue.then(run, run);
    queue = next.catch(() => {});
    return next;
  }

  const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

  function show(element, message, kind) {
    element.textContent = message || '';
    element.dataset.kind = kind || '';
  }

  // Kept for this browser tab only, and only after a console accepted it.
  function remember(account) {
    try { sessionStorage.setItem(ACCOUNT_KEY, account); } catch (error) { /* storage blocked */ }
  }

  function recall() {
    try { return sessionStorage.getItem(ACCOUNT_KEY) || ''; } catch (error) { return ''; }
  }

  const tabs = [['tab-pin', 'panel-pin'], ['tab-import', 'panel-import']];
  function selectTab(id) {
    for (const [tab, panel] of tabs) {
      $(tab).setAttribute('aria-selected', String(tab === id));
      $(panel).hidden = tab !== id;
    }
  }

  const registeredMacs = () => new Set(consoles.registered.map((host) => host.mac));

  function renderConsoles() {
    const select = $('console');
    const previous = select.value;
    const known = registeredMacs();
    select.replaceChildren();
    for (const host of consoles.discovered) {
      const option = document.createElement('option');
      const added = known.has(host.mac);
      const ps4 = host.ps5 === false;  // PIN registration targets PS5 only for now
      option.value = host.host;
      option.disabled = added || ps4;
      option.textContent = (host.nickname || 'Console') + ' · ' + host.host +
        (added ? ' · already added' : ps4 ? ' · PS4 not supported yet' : host.state ? ' · ' + host.state : '');
      select.append(option);
    }
    const manual = document.createElement('option');
    manual.value = MANUAL;
    manual.textContent = 'Enter an IP address';
    select.append(manual);
    const options = [...select.options];
    const keep = options.find((option) => option.value === previous && !option.disabled);
    const first = options.find((option) => !option.disabled);
    select.value = (keep || first).value;
    $('manual-wrap').hidden = select.value !== MANUAL;
  }

  async function loadConsoles() {
    try {
      const reply = await request('GET', '/consoles');
      const data = reply.data;
      if (reply.ok && Array.isArray(data.registered) && Array.isArray(data.discovered)) consoles = data;
    } catch (error) { /* keep the last list */ }
    renderConsoles();
  }

  function setBusy(busy) {
    $('register').disabled = busy;
    $('register').textContent = busy ? 'Registering…' : 'Register console';
  }

  // `attempt` is the number POST /regist returned; statuses of other
  // attempts are ignored. null follows whatever is running (after "busy").
  async function pollRegistration(status, attempt) {
    const deadline = Date.now() + POLL_LIMIT_MS;
    while (Date.now() < deadline) {
      await sleep(POLL_MS);
      let reply;
      try { reply = await request('GET', '/regist/status'); } catch (error) { continue; }
      const { state, message } = reply.data;
      if (attempt !== null && reply.data.attempt !== attempt) continue;
      if (state === 'running' || state === 'saving') {
        show(status, message, 'busy');
        continue;
      }
      if (state === 'done') {
        show(status, message, 'ok');
        $('pin').value = '';
        await loadConsoles();
        return true;
      }
      show(status, message || 'Registration did not finish. Try again.', 'error');
      return false;
    }
    show(status, 'No answer from the PS5 for a minute. Check the LanPlay screen.', 'error');
    return false;
  }

  async function register(event) {
    event.preventDefault();
    const status = $('pin-status');
    const choice = $('console').value;
    const host = choice === MANUAL ? $('address').value.trim() : choice;
    if (!AddConsoleInput.isLanIpv4(host))
      return show(status, 'Enter the console’s IP address, for example 192.168.1.50.', 'error');
    const pin = AddConsoleInput.normalizePin($('pin').value);
    if (!pin) return show(status, 'The PIN is the 8 digits on the Link Device screen.', 'error');
    const saved = usesSavedAccount();
    const typed = saved ? null : AddConsoleInput.normalizeAccountId($('account').value);
    if (!saved && !typed)
      return show(status, 'The PSN account ID is 12 base64 characters ending in “=”, or the numeric account ID.', 'error');
    setBusy(true);
    show(status, 'Sending to the PS5…', 'busy');
    try {
      const reply = await request('POST', '/regist', AddConsoleInput.registBody(host, pin, typed));
      let added = false;
      if (reply.ok) added = await pollRegistration(status, typeof reply.data.attempt === 'number' ? reply.data.attempt : null);
      else if (reply.data.status === 'busy') await pollRegistration(status, null);
      else show(status, reply.data.message || 'The PS5 refused the request (HTTP ' + reply.status + ').', 'error');
      if (added && typed) remember(typed);
    } catch (error) {
      show(status, 'Could not reach the PS5. Is LanPlay still open?', 'error');
    } finally {
      setBusy(false);
    }
  }

  function clearImport() {
    pending = [];
    $('import-list').replaceChildren();
    $('import').disabled = true;
  }

  function renderImport(skipped) {
    const list = $('import-list');
    const status = $('import-status');
    const known = registeredMacs();
    list.replaceChildren();
    if (!pending.length) return show(status, 'No registered consoles were found in this file.', 'error');
    pending.forEach((host, index) => {
      const row = document.createElement('div');
      row.className = 'console-row';
      const pick = document.createElement('input');
      pick.type = 'checkbox';
      pick.checked = true;
      pick.id = 'pick-' + index;
      const name = document.createElement('label');
      name.htmlFor = pick.id;
      name.textContent = host.nickname || host.mac;
      const meta = document.createElement('p');
      meta.className = 'hint';
      meta.textContent = (host.ps5 ? 'PS5' : 'PS4') + ' · ' + host.mac +
        (known.has(host.mac) ? ' · already added, its keys will be updated' : '');
      const address = document.createElement('input');
      address.type = 'text';
      address.inputMode = 'decimal';
      address.autocomplete = 'off';
      address.placeholder = 'Console IP address';
      address.value = host.host;
      address.id = 'address-' + index;
      address.setAttribute('aria-label', 'IP address of ' + name.textContent);
      // chiaki-ng's manual remote connection, for playing away from home.
      const remote = document.createElement('input');
      remote.type = 'text';
      remote.autocomplete = 'off';
      remote.spellcheck = false;
      remote.setAttribute('autocapitalize', 'off');
      remote.placeholder = 'Remote address (optional)';
      remote.value = host.remote_host || '';
      remote.id = 'remote-' + index;
      remote.setAttribute('aria-label', 'Remote address of ' + name.textContent);
      const text = document.createElement('div');
      text.append(name, meta);
      row.append(pick, text, address, remote);
      list.append(row);
    });
    $('import').disabled = false;
    if (skipped) show(status, skipped === 1 ? '1 incomplete entry was skipped.' : skipped + ' incomplete entries were skipped.', 'error');
    else show(status, 'Check the IP addresses, then import.', '');
  }

  async function readFile() {
    const file = $('ini').files[0];
    const status = $('import-status');
    clearImport();
    show(status, '', '');
    if (!file) return;
    if (file.size > MAX_FILE_BYTES) return show(status, 'This file is too large to be a chiaki-ng settings export.', 'error');
    try {
      const bytes = new Uint8Array(await file.arrayBuffer());
      // Live discovery answers are newer than the IPs stored in the file.
      const overrides = consoles.discovered.map((host) => [host.mac, host.host]);
      const result = ChiakiIni.convert(bytes, overrides);
      pending = result.hosts;
      renderImport(result.skipped);
    } catch (error) {
      show(status, 'This file could not be read as a chiaki-ng settings export.', 'error');
    }
  }

  async function importSelected() {
    const status = $('import-status');
    const hosts = [];
    for (let i = 0; i < pending.length; i++) {
      if (!$('pick-' + i).checked) continue;
      const field = $('address-' + i);
      const address = field.value.trim();
      if (!AddConsoleInput.isLanIpv4(address)) {
        field.focus();
        return show(status, 'Enter a valid IP address for ' + (pending[i].nickname || pending[i].mac) + '.', 'error');
      }
      const remoteField = $('remote-' + i);
      const remoteText = remoteField.value.trim();
      const remote = remoteText ? AddConsoleInput.normalizeRemoteAddress(remoteText) : '';
      if (remote === null) {
        remoteField.focus();
        return show(status, 'The remote address of ' + (pending[i].nickname || pending[i].mac) +
          ' is not an IP address or a host name like home.example.net. Fix it or leave it empty.', 'error');
      }
      const host = Object.assign({}, pending[i], { host: address });
      delete host.remote_host;
      if (remote) host.remote_host = remote;
      hosts.push(host);
    }
    if (!hosts.length) return show(status, 'Pick at least one console.', 'error');
    $('import').disabled = true;
    show(status, 'Sending to the PS5…', 'busy');
    try {
      const reply = await request('POST', '/hosts/import', { version: 1, hosts });
      if (reply.ok) {
        clearImport();
        $('ini').value = '';
        show(status, reply.data.message || 'Imported.', 'ok');
        await loadConsoles();
      } else {
        show(status, reply.data.message || 'The PS5 refused the import (HTTP ' + reply.status + ').', 'error');
      }
    } catch (error) {
      show(status, 'Could not reach the PS5. Is LanPlay still open?', 'error');
    } finally {
      $('import').disabled = pending.length === 0;
    }
  }

  // ---- Play over PSN: the sign-in kept on the PS5 ----

  const usesSavedAccount = () => account.signed_in && useSaved;

  function renderAccount() {
    const saved = usesSavedAccount();
    $('psn').hidden = !account.enabled;
    $('psn-out').hidden = account.signed_in;
    $('psn-in').hidden = !account.signed_in;
    $('saved-account').hidden = !saved;
    $('account-wrap').hidden = saved;
    $('use-saved').hidden = !account.signed_in || saved;
  }

  // A sign-in that appears becomes the account for registration again.
  function setAccount(data) {
    const enabled = data.enabled === true;
    const signedIn = enabled && data.signed_in === true;
    if (signedIn && !account.signed_in) useSaved = true;
    account = { enabled, signed_in: signedIn };
    renderAccount();
  }

  async function loadAccount() {
    try {
      const reply = await request('GET', '/account/status');
      if (!reply.ok) return;
      setAccount(reply.data);
      if (!account.enabled) return;
      const login = await request('GET', '/account/login');
      if (login.ok && SigninInput.isLoginUrl(login.data.url)) $('login').href = login.data.url;
      else show($('signin-status'), 'Signing in is not available right now. Reload this page.', 'error');
    } catch (error) { /* the account ID can still be typed */ }
  }

  async function pollSignin(status, attempt) {
    const deadline = Date.now() + SIGNIN_LIMIT_MS;
    while (Date.now() < deadline) {
      await sleep(POLL_MS);
      let reply;
      try { reply = await request('GET', '/account/status'); } catch (error) { continue; }
      if (!reply.ok || reply.data.attempt !== attempt) continue;
      if (reply.data.state === 'running') {
        show(status, reply.data.message, 'busy');
        continue;
      }
      setAccount(reply.data);
      if (reply.data.state === 'done') return show(status, reply.data.message, 'ok');
      return show(status, reply.data.message || 'The sign-in did not finish. Try again.', 'error');
    }
    show(status, 'No answer from the PS5. Check that LanPlay is still open.', 'error');
  }

  async function signin() {
    const status = $('signin-status');
    const redirect = SigninInput.normalizeRedirect($('redirect').value);
    if (!redirect)
      return show(status, 'Paste the whole address of the page that says “redirect”. It starts with remoteplay.dl.playstation.net and contains code=.', 'error');
    $('signin').disabled = true;
    show(status, 'Sending to the PS5…', 'busy');
    try {
      const reply = await request('POST', '/account/signin', { redirect_url: redirect });
      if (reply.ok) {
        $('redirect').value = '';  // the code works only once
        await pollSignin(status, reply.data.attempt);
      } else {
        show(status, reply.data.message || 'The PS5 refused the sign-in (HTTP ' + reply.status + ').', 'error');
        if (reply.data.status === 'psn_off') setAccount({ enabled: false, signed_in: false });
      }
    } catch (error) {
      show(status, 'Could not reach the PS5. Is LanPlay still open?', 'error');
    } finally {
      $('signin').disabled = false;
    }
  }

  async function signOut() {
    const status = $('signin-status');
    $('signout').disabled = true;
    try {
      const reply = await request('POST', '/account/signout', {});
      if (!reply.ok) return show(status, reply.data.message || 'The PS5 could not sign out.', 'error');
      setAccount(reply.data);
      show(status, 'Signed out. The PS5 no longer keeps the sign-in.', 'ok');
    } catch (error) {
      show(status, 'Could not reach the PS5. Is LanPlay still open?', 'error');
    } finally {
      $('signout').disabled = false;
    }
  }

)LANPLAY_JS";

inline constexpr std::string_view kAddConsoleAppInitJs = R"LANPLAY_JS(
  for (const [tab] of tabs) $(tab).addEventListener('click', () => selectTab(tab));
  $('console').addEventListener('change', () => { $('manual-wrap').hidden = $('console').value !== MANUAL; });
  $('refresh').addEventListener('click', loadConsoles);
  $('pin-form').addEventListener('submit', register);
  $('ini').addEventListener('change', readFile);
  $('import').addEventListener('click', importSelected);
  $('signin').addEventListener('click', signin);
  $('signout').addEventListener('click', signOut);
  $('other-account').addEventListener('click', () => { useSaved = false; renderAccount(); });
  $('use-saved').addEventListener('click', () => { useSaved = true; renderAccount(); });
  $('account').value = recall();
  selectTab('tab-pin');
  renderConsoles();
  renderAccount();
  loadConsoles();
  loadAccount();
})();
)LANPLAY_JS";

inline constexpr std::string_view kAddConsolePageTail = R"LANPLAY_HTML(</script></body></html>
)LANPLAY_HTML";

inline std::string add_console_page() {
    std::string page;
    page.reserve(kAddConsolePageHead.size() + kAddConsolePageForm.size() +
                 kAddConsoleLogicJs.size() + kAddConsoleAppJs.size() +
                 kAddConsoleAppInitJs.size() + kAddConsolePageTail.size());
    page.append(kAddConsolePageHead);
    page.append(kAddConsolePageForm);
    page.append(kAddConsoleLogicJs);
    page.append(kAddConsoleAppJs);
    page.append(kAddConsoleAppInitJs);
    page.append(kAddConsolePageTail);
    return page;
}

} // namespace lanplay
