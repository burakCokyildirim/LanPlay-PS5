// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The "Add console" phone page served by the setup HTTP server (GET /).
// Fully static: console lists and results come from the JSON endpoints
// documented in docs/ARCHITECTURE.md ("Setup page endpoints").
//
// The page is the concatenation of the raw strings below, in file order. The
// LANPLAY_NET_* pieces (PSN sign-in) are left out unless the build has
// LANPLAY_ENABLE_INTERNET=1. tests/web/add_console_page.test.mjs relies on
// that: it rebuilds both pages, runs the logic in Node against
// tools/lan/chiaki-ini-to-hosts.py and checks the CSP, which lists the hash of
// each page's one inline script (LAN-only first). After editing any script
// piece, run `make web-test` and update the sha256 values it prints.

#include <string>
#include <string_view>

namespace lanplay {

inline constexpr std::string_view kAddConsolePageHead = R"LANPLAY_HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'sha256-qjfvgiUkyUfF+Hb1bAA6gqoruaAOxyCjsTF1OXxISII=' 'sha256-aIHLbSkCKnzYslgH3k6t39YDCFWv+iBC2Ztj2QZMkDs='; style-src 'unsafe-inline'; connect-src 'self'; img-src data:; base-uri 'none'; form-action 'none'">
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
)LANPLAY_HTML";

// Only with LANPLAY_ENABLE_INTERNET=1: the PSN sign-in that fills in the account ID.
inline constexpr std::string_view kAddConsoleSigninHtml = R"LANPLAY_NET_HTML(<style>.signin{margin-top:14px;padding:12px 14px;border:1px solid var(--line);border-radius:13px}
.signin summary{cursor:pointer;color:var(--accent);font-weight:650}</style>
<div id="saved-account" hidden><p class="label">PSN account</p>
<p class="hint" id="saved-text"></p>
<button type="button" class="link" id="other-account">Use another account ID</button>
<button type="button" class="link" id="forget">Forget this account</button></div>
<button type="button" class="link" id="use-saved" hidden>Use the account kept on the PS5</button>
<details class="signin"><summary>Get the account ID by signing in to PSN</summary>
<p class="hint">Sign in on Sony's own page with the account of the console you add. Your password goes to Sony only. The PS5 asks Sony for the account ID once and keeps nothing else.</p>
<a class="button" id="login" target="_blank" rel="noopener noreferrer">1. Sign in to PSN</a>
<label for="redirect">2. Paste the address of the last page</label>
<textarea id="redirect" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="remoteplay.dl.playstation.net/remoteplay/redirect?code=…"></textarea>
<p class="hint">After signing in, the page only says “redirect”. Copy its whole address. It works once, for a few minutes.</p>
<label class="check"><input type="checkbox" id="remember"><span>Remember the account ID on the PS5</span></label>
<button type="button" class="button" id="signin">3. Get account ID</button>
<p class="status" id="signin-status" role="status" aria-live="polite"></p>
</details>
)LANPLAY_NET_HTML";

inline constexpr std::string_view kAddConsolePageForm = R"LANPLAY_HTML(<button class="primary" id="register" type="submit">Register console</button>
<p class="status" id="pin-status" role="status" aria-live="polite"></p>
</form>
</section>
<section class="card" id="panel-import" role="tabpanel" aria-labelledby="tab-import" hidden>
<p class="hint first">On your computer, in chiaki-ng: Settings › Export Settings. Open that .ini file here. It is read on this device; only the consoles you pick are sent to the PS5.</p>
<label for="ini">chiaki-ng settings file</label>
<input id="ini" type="file" accept=".ini,text/plain">
<div id="import-list"></div>
<button class="primary" id="import" type="button" disabled>Import selected</button>
<p class="status" id="import-status" role="status" aria-live="polite"></p>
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

  // build_hosts(); ipOverrides maps a lower-case "aa:bb:..." MAC to an IP and
  // wins over [manual_hosts], like --ip. Also returns the skipped entries.
  function buildHosts(registered, manual, ipOverrides) {
    const ipByMac = new Map();
    for (const entry of manual) {
      const mac = asBytes(entry.get('registered_mac'));
      const host = entry.get('host');
      if (mac.length === MAC_SIZE && typeof host === 'string' && host) ipByMac.set(fmtMac(mac), host);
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
      hosts.push({
        nickname: pyStr(field(entry, 'server_nickname', '')),
        mac: macText,
        target,
        ps5: target >= PS5_TARGET_MIN,
        host: ipByMac.has(macText) ? ipByMac.get(macText) : '',
        regist_key_hex: hex(registKey),
        rp_key_hex: hex(rpKey),
        rp_key_type: intField(entry, 'rp_key_type'),
      });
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

  return { isLanIpv4, normalizePin, normalizeAccountId, registBody };
})();
)LANPLAY_JS";

// Only with LANPLAY_ENABLE_INTERNET=1: checks for the PSN sign-in addresses.
inline constexpr std::string_view kAddConsoleSigninLogicJs = R"LANPLAY_NET_JS(
const SigninInput = (() => {
  'use strict';
  const REDIRECT_MAX = 8192;
  const REDIRECT_HOST = 'remoteplay.dl.playstation.net';
  const LOGIN_HOST = 'auth.api.sonyentertainmentnetwork.com';

  function parseHttps(text) {
    try {
      const url = new URL(text);
      return url.protocol === 'https:' && !url.username && !url.password && !url.port ? url : null;
    } catch (error) { return null; }
  }

  // The address Sony redirects to after signing in, or null. The PS5 checks it again.
  function normalizeRedirect(text) {
    const value = String(text).trim();
    if (value.length > REDIRECT_MAX || /\s/.test(value)) return null;
    const url = parseHttps(value);
    if (!url || url.hostname !== REDIRECT_HOST || url.pathname !== '/remoteplay/redirect') return null;
    return url.searchParams.get('code') ? value : null;
  }

  function isLoginUrl(text) {
    const url = typeof text === 'string' ? parseHttps(text) : null;
    return !!url && url.hostname === LOGIN_HOST;
  }

  return { normalizeRedirect, isLoginUrl };
})();
)LANPLAY_NET_JS";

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
  let usesSavedAccount = () => false;  // replaced where the PS5 can keep an account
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
      const text = document.createElement('div');
      text.append(name, meta);
      row.append(pick, text, address);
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
      hosts.push(Object.assign({}, pending[i], { host: address }));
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

)LANPLAY_JS";

// Only with LANPLAY_ENABLE_INTERNET=1: the sign-in and the account kept on the PS5.
inline constexpr std::string_view kAddConsoleSigninAppJs = R"LANPLAY_NET_JS(
  const SIGNIN_LIMIT_MS = 150000;  // two HTTPS requests with 30 s each, and slow DNS
  let account = { available: false, remembered: false };  // what the PS5 keeps, never its value
  let useSaved = false;
  usesSavedAccount = () => account.available && useSaved;

  function renderAccount() {
    const saved = account.available && useSaved;
    $('saved-account').hidden = !saved;
    $('account-wrap').hidden = saved;
    $('use-saved').hidden = !account.available;
    $('saved-text').textContent = account.remembered
      ? 'Uses the account ID remembered on the PS5.'
      : 'Uses the account ID from your sign-in, until LanPlay is closed.';
  }

  // An account that appears (or changes) becomes the default again.
  function setAccount(data) {
    account = { available: data.available === true, remembered: data.remembered === true };
    useSaved = account.available;
    renderAccount();
  }

  async function loadAccount() {
    try {
      const reply = await request('GET', '/account/status');
      if (reply.ok) setAccount(reply.data);
      const login = await request('GET', '/account/login');
      if (login.ok && SigninInput.isLoginUrl(login.data.url)) $('login').href = login.data.url;
      else show($('signin-status'), 'Signing in is not available. Enter the account ID instead.', 'error');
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
      if (reply.data.state === 'done') {
        setAccount(reply.data);
        return show(status, reply.data.message, 'ok');
      }
      return show(status, reply.data.message || 'The sign-in did not finish. Try again.', 'error');
    }
    show(status, 'No answer from the PS5. Check that LanPlay is still open.', 'error');
  }

  async function signin() {
    const status = $('signin-status');
    const redirect = SigninInput.normalizeRedirect($('redirect').value);
    if (!redirect)
      return show(status, 'Paste the whole address of the page that says “redirect”. It contains code=.', 'error');
    $('signin').disabled = true;
    show(status, 'Sending to the PS5…', 'busy');
    try {
      const reply = await request('POST', '/account/signin', { redirect_url: redirect, remember: $('remember').checked });
      if (reply.ok) {
        $('redirect').value = '';  // the code works only once
        await pollSignin(status, reply.data.attempt);
      } else {
        show(status, reply.data.message || 'The PS5 refused the sign-in (HTTP ' + reply.status + ').', 'error');
      }
    } catch (error) {
      show(status, 'Could not reach the PS5. Is LanPlay still open?', 'error');
    } finally {
      $('signin').disabled = false;
    }
  }

  async function forget() {
    const status = $('pin-status');
    try {
      const reply = await request('POST', '/account/forget', {});
      if (!reply.ok) return show(status, reply.data.message || 'The PS5 could not forget the account.', 'error');
      setAccount(reply.data);
      show(status, 'The PS5 no longer keeps the account ID.', 'ok');
    } catch (error) {
      show(status, 'Could not reach the PS5. Is LanPlay still open?', 'error');
    }
  }

  function initAccount() {
    $('signin').addEventListener('click', signin);
    $('forget').addEventListener('click', forget);
    $('other-account').addEventListener('click', () => { useSaved = false; renderAccount(); });
    $('use-saved').addEventListener('click', () => { useSaved = true; renderAccount(); });
    renderAccount();
    loadAccount();
  }
)LANPLAY_NET_JS";

inline constexpr std::string_view kAddConsoleAppInitJs = R"LANPLAY_JS(
  for (const [tab] of tabs) $(tab).addEventListener('click', () => selectTab(tab));
  $('console').addEventListener('change', () => { $('manual-wrap').hidden = $('console').value !== MANUAL; });
  $('refresh').addEventListener('click', loadConsoles);
  $('pin-form').addEventListener('submit', register);
  $('ini').addEventListener('change', readFile);
  $('import').addEventListener('click', importSelected);
  $('account').value = recall();
  selectTab('tab-pin');
  renderConsoles();
  loadConsoles();
  if (typeof initAccount === 'function') initAccount();
})();
)LANPLAY_JS";

inline constexpr std::string_view kAddConsolePageTail = R"LANPLAY_HTML(</script></body></html>
)LANPLAY_HTML";

// `psn_signin` adds the kAddConsoleSignin* pieces (LANPLAY_ENABLE_INTERNET=1).
// Without them the page never mentions PSN sign-in nor calls /account/*.
inline std::string add_console_page(bool psn_signin = false) {
    std::string page;
    page.reserve(kAddConsolePageHead.size() + kAddConsoleSigninHtml.size() +
                 kAddConsolePageForm.size() + kAddConsoleLogicJs.size() +
                 kAddConsoleSigninLogicJs.size() + kAddConsoleAppJs.size() +
                 kAddConsoleSigninAppJs.size() + kAddConsoleAppInitJs.size() +
                 kAddConsolePageTail.size());
    page.append(kAddConsolePageHead);
    if (psn_signin) page.append(kAddConsoleSigninHtml);
    page.append(kAddConsolePageForm);
    page.append(kAddConsoleLogicJs);
    if (psn_signin) page.append(kAddConsoleSigninLogicJs);
    page.append(kAddConsoleAppJs);
    if (psn_signin) page.append(kAddConsoleSigninAppJs);
    page.append(kAddConsoleAppInitJs);
    page.append(kAddConsolePageTail);
    return page;
}

} // namespace lanplay
