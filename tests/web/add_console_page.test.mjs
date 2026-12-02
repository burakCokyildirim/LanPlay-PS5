// SPDX-License-Identifier: GPL-3.0-or-later
// Runs the in-browser chiaki-ng .ini decoder from include/add_console_page.hpp
// in Node and compares it with tools/lan/chiaki-ini-to-hosts.py on synthetic
// exports with fake keys. Also checks the page's CSP script hash, its wiring,
// and the PSN sign-in ("Play over PSN") against a fake PS5.
//
//   node tests/web/add_console_page.test.mjs      (or: make web-test)

import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const header = readFileSync(join(root, 'include/add_console_page.hpp'), 'utf8');
const script = join(root, 'tools/lan/chiaki-ini-to-hosts.py');

// ---- page pieces ---------------------------------------------------------

const parts = [...header.matchAll(/std::string_view (\w+) = R"(LANPLAY_\w+)\(([\s\S]*?)\)\2"/g)]
  .map((m) => ({ name: m[1], delimiter: m[2], text: m[3] }));
assert.deepEqual(parts.map((p) => p.name),
  ['kAddConsolePageHead', 'kAddConsolePageForm', 'kAddConsoleLogicJs', 'kAddConsoleAppJs',
    'kAddConsoleAppInitJs', 'kAddConsolePageTail']);
const piece = Object.fromEntries(parts.map((p) => [p.name, p]));
// One page for every build: the PSN part is there, hidden until the PS5 says
// "Play over PSN" is on.
const markup = piece.kAddConsolePageHead.text + piece.kAddConsolePageForm.text;
const logicJs = piece.kAddConsoleLogicJs.text;
const appJs = piece.kAddConsoleAppJs.text + piece.kAddConsoleAppInitJs.text;
const scriptText = logicJs + appJs;
const page = markup + scriptText + piece.kAddConsolePageTail.text;
const head = piece.kAddConsolePageHead.text;

function checkPage() {
  const tail = piece.kAddConsolePageTail.text;
  assert.ok(piece.kAddConsolePageForm.text.endsWith('<script>') && tail.startsWith('</script>'), 'one inline script');
  const csp = /script-src ((?:'sha256-[^']+' ?)+);/.exec(head);
  assert.ok(csp, 'CSP meta with script hashes');
  const listed = [...csp[1].matchAll(/'sha256-([^']+)'/g)].map((m) => m[1]);
  const hash = createHash('sha256').update(scriptText, 'utf8').digest('base64');
  assert.deepEqual(listed, [hash], `CSP script hash is stale: set script-src 'sha256-${hash}' in kAddConsolePageHead`);
  assert.ok(!/https?:\/\//.test(page), 'page loads nothing from other hosts');
  assert.ok(!/innerHTML|outerHTML|insertAdjacentHTML|document\.write|eval\(|new Function/.test(scriptText),
    'no HTML injection sinks');
  assert.ok(!/\son[a-z]+=/.test(markup), 'no inline event handlers (blocked by the CSP)');
  for (const [, id] of appJs.matchAll(/\$\('([a-z-]+)'\)/g))
    assert.ok(markup.includes(`id="${id}"`), `element #${id} exists`);
  for (const path of ['/consoles', '/regist', '/regist/status', '/hosts/import', '/account/status',
    '/account/login', '/account/signin', '/account/signout'])
    assert.ok(appJs.includes(`'${path}'`), `page uses ${path}`);
  assert.ok(/<section[^>]*id="psn"[^>]*hidden/.test(markup), 'the PSN part starts hidden');
  assert.ok(Buffer.byteLength(page) < 56 * 1024, 'page stays small');
}

// ---- decoder under test --------------------------------------------------

const { ChiakiIni, AddConsoleInput, SigninInput } =
  vm.runInThisContext(logicJs + '\n;({ ChiakiIni, AddConsoleInput, SigninInput });', { filename: 'logic.js' });
const plain = (value) => JSON.parse(JSON.stringify(value));

// ---- Qt INI writer (QSettingsPrivate::iniEscapedString) for fixtures -----

function qtEscape(text) {
  const useCodec = !(text.startsWith('@ByteArray(') || text.startsWith('@Variant('));
  const out = [];
  const push = (s) => { for (const ch of s) out.push(ch.charCodeAt(0)); };
  const isHex = (c) => (c >= 0x30 && c <= 0x39) || (c >= 0x41 && c <= 0x46) || (c >= 0x61 && c <= 0x66);
  let needsQuotes = false;
  let escapeNextIfDigit = false;
  for (const ch of text) {
    const c = ch.codePointAt(0);
    if (c === 0x3b || c === 0x2c || c === 0x3d) needsQuotes = true;
    if (escapeNextIfDigit && isHex(c)) {
      push('\\x' + c.toString(16));
      continue;
    }
    escapeNextIfDigit = false;
    const simple = { 7: '\\a', 8: '\\b', 0xc: '\\f', 0xa: '\\n', 0xd: '\\r', 9: '\\t', 0xb: '\\v' };
    if (c === 0) {
      push('\\0');
      escapeNextIfDigit = true;
    } else if (simple[c]) {
      push(simple[c]);
    } else if (c === 0x22 || c === 0x5c) {
      push('\\' + ch);
    } else if (c <= 0x1f || (c >= 0x7f && !useCodec)) {
      push('\\x' + c.toString(16));
      escapeNextIfDigit = true;
    } else if (useCodec) {
      out.push(...Buffer.from(ch, 'utf8'));
    } else {
      out.push(c);
    }
  }
  if (needsQuotes || (out.length && (out[0] === 0x20 || out[out.length - 1] === 0x20))) {
    out.unshift(0x22);
    out.push(0x22);
  }
  return Buffer.from(out);
}

const byteArray = (bytes) => '@ByteArray(' + String.fromCharCode(...bytes) + ')';

function rng(seed) {
  let state = seed >>> 0;
  return () => {
    state = (state + 0x6d2b79f5) >>> 0;
    let t = state;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

// Builds a chiaki-ng style export: [registered_hosts], [manual_hosts],
// [hidden_hosts] and [settings] with fake secrets that must never come out.
function buildExport(seed, eol) {
  const random = rng(seed);
  const byte = () => Math.floor(random() * 256);
  const bytes = (n) => Array.from({ length: n }, byte);
  const special = [0x00, 0x00, 0x31, 0x22, 0x5c, 0x2c, 0x3b, 0x3d, 0x20, 0x7f, 0x80, 0x9f, 0xff, 0x07, 0x0a, 0x0d];
  const nicknames = ['PS5-STOCK', 'PS4-123', 'Living "Room", 2', ' edge spaces ', 'Café', 'PS5 €', 'semi;colon=eq',
    'back\\slash', 'Line\u0085Break', 'nbsp ', 'tab\there', ''];
  const targets = [1000100, 1000100, 1000, 900, 800, 1000000];
  const lines = [];
  const raw = (text) => lines.push(Buffer.from(text, 'latin1'));
  const kv = (key, value) => lines.push(Buffer.concat([Buffer.from(key + '=', 'latin1'), qtEscape(value)]));
  const registered = [];
  const manual = [];

  raw('[General]');
  kv('settings_version', '3');
  raw('; exported by a test, not by chiaki-ng');
  raw('# a line without an equals sign');

  const count = 40;
  for (let i = 1; i <= count; i++) {
    const mac = bytes(6);
    const realisticKey = random() < 0.5;
    const registKey = realisticKey
      ? [...Buffer.from(bytes(4).map((b) => b.toString(16).padStart(2, '0')).join(''), 'latin1'), ...Array(8).fill(0)]
      : bytes(16);
    const rpKey = i % 5 === 0 ? special.slice() : bytes(16);
    const entry = { i, mac, registKey, rpKey, target: targets[i % targets.length], nickname: nicknames[i % nicknames.length] };
    if (i % 13 === 0) entry.rpKey = bytes(15);         // malformed: skipped by both
    if (i % 17 === 0) entry.mac = bytes(5);            // malformed MAC
    registered.push(entry);
    if (i % 2 === 0) manual.push({ mac, host: `192.168.${i}.${(i * 7) % 250 + 2}` });
    // chiaki-ng's manual remote connections: DDNS names and public IPs become
    // remote_host; local-only names and odd values stay the LAN host.
    if (i % 6 === 0) manual.push({ mac, host: ` Home${i}.Example.NET. ` });
    if (i % 10 === 0) manual.push({ mac, host: `198.51.100.${i}` });
    if (i % 7 === 0) manual.push({ mac, host: `ps5-${i}.local` });
    if (i % 9 === 0) manual.push({ mac, host: ['ps5box', '172.20.1.9', '1.2.3', 'bad_name.example.net'][i % 4] });
    if (i % 11 === 0) manual.push({ mac, host: `PS5-${i}.Fritz.Box` });
  }
  manual.push({ mac: bytes(6), host: '10.9.9.9' });   // matches nothing
  manual.push({ mac: bytes(6), host: 'lost.example.net' });  // remote, matches nothing
  manual.push({ mac: registered[2].mac, host: '' });  // empty host is ignored

  raw('[hidden_hosts]');
  kv('1\\server_mac', byteArray(bytes(6)));
  kv('1\\server_nickname', 'Hidden');
  raw('size=1');

  raw('[manual_hosts]');
  manual.forEach((m, index) => {
    const n = index + 1;
    kv(`${n}\\host`, m.host);
    kv(`${n}\\id`, String(index));
    kv(`${n}\\registered`, 'true');
    kv(`${n}\\registered_mac`, byteArray(m.mac));
  });
  raw(`size=${manual.length}`);

  raw('[registered_hosts]');
  for (const entry of registered) {
    const n = entry.i;
    kv(`${n}\\ap_bssid`, '');
    kv(`${n}\\ap_key`, '');
    kv(`${n}\\ap_name`, '');
    kv(`${n}\\ap_ssid`, '');
    kv(`${n}\\console_pin`, '');
    kv(`${n}\\rp_key`, byteArray(entry.rpKey));
    kv(`${n}\\rp_key_type`, n % 3 === 0 ? '1' : '0');
    kv(`${n}\\rp_regist_key`, byteArray(entry.registKey));
    if (n % 11 !== 0) kv(`${n}\\server_mac`, byteArray(entry.mac));  // some lack a MAC
    kv(`${n}\\server_nickname`, entry.nickname);
    kv(`${n}\\target`, String(entry.target));
  }
  // Hand-written escapes Qt itself would not produce: octal, upper-case \X,
  // overlong hex, unknown escapes, quotes, separators and padded numbers.
  raw('900\\server_mac=@ByteArray(\\x1\\x2\\x3\\x4\\x5\\x6)');
  raw('900\\rp_regist_key="@ByteArray(\\101\\102\\103\\x44\\X45\\x46\\x47\\x48\\x123456789abcdef0041\\q\\777\\"\\\\,;=)"');
  raw('900\\rp_key=@ByteArray(0123456789abcdef)');
  raw('900\\target=" 1_000_100 "');
  raw('900\\rp_key_type=+0');
  raw('900\\server_nickname=Caf\\xe9 \\"Q\\" \\101\\x');
  raw('902\\server_mac=@ByteArray(\\x10\\x20\\x30\\x40\\x50\\x60)');
  raw('902\\rp_regist_key=@ByteArray(\\1234567abcdefghijklmno)');  // octal wider than 16 bits
  raw('902\\rp_key=@ByteArray(0123456789abcdef)');
  raw('902\\target=1000100');
  raw('902\\server_nickname=\x1f padded by unit separators \x1f');  // Python strip() removes 0x1f
  raw('  0901\\target = 5  ');
  raw('0901\\server_nickname=only a target');
  raw(`size=${count}`);

  raw('[settings]');
  kv('psn_account_id', 'AQIDBAUGBwg=');
  kv('psn_refresh_token', 'FAKE-REFRESH-TOKEN-DO-NOT-EXPORT');
  kv('hw_decoder', 'auto');

  const overrides = [
    [registered[1].mac, '10.0.0.21'],   // has a manual host: override wins
    [registered[2].mac, '10.0.0.22'],   // only an empty manual host
    [[1, 2, 3, 4, 5, 6], '10.0.0.99'],  // the hand-written entry
  ].map(([mac, ip]) => [mac.map((b) => b.toString(16).padStart(2, '0')).join(':'), ip]);

  const newline = Buffer.from(eol, 'latin1');
  const file = Buffer.concat(lines.flatMap((line) => [line, newline]));
  return { file, overrides };
}

function runPython(file, overrides, dir, name) {
  const input = join(dir, `${name}.ini`);
  const output = join(dir, `${name}.json`);
  writeFileSync(input, file);
  const args = ['-I', script, input, '-o', output];
  for (const [mac, ip] of overrides) args.push('--ip', `${mac}=${ip}`);
  const result = spawnSync('python3', args, { encoding: 'utf8' });
  assert.equal(result.status, 0, `python failed: ${result.stderr}`);
  const skipped = (result.stderr.match(/skipping malformed registered host/g) || []).length;
  assert.ok(!/[0-9a-f]{32}/.test(result.stdout), 'script prints no keys');
  return { document: JSON.parse(readFileSync(output, 'utf8')), skipped };
}

function checkDecoder() {
  const dir = mkdtempSync(join(tmpdir(), 'lanplay-ini-'));
  try {
    let compared = 0;
    for (const [seed, eol] of [[1, '\n'], [2, '\r\n'], [3, '\n'], [4, '\r\n'], [5, '\r']]) {
      const { file, overrides } = buildExport(seed, eol);
      const expected = runPython(file, overrides, dir, `export-${seed}`);
      const actual = ChiakiIni.convert(new Uint8Array(file), overrides);
      assert.equal(actual.version, 1);
      assert.deepEqual(plain(actual.hosts), expected.document.hosts, `seed ${seed}: hosts match the script`);
      assert.equal(actual.skipped, expected.skipped, `seed ${seed}: skipped entries match`);
      assert.ok(actual.hosts.length >= 30 && actual.skipped >= 3, 'fixture covers both paths');
      const text = JSON.stringify(actual);
      assert.ok(!text.includes('FAKE-REFRESH-TOKEN') && !text.includes('AQIDBAUGBwg='), 'settings are not exported');
      const handWritten = actual.hosts.find((h) => h.mac === '01:02:03:04:05:06');
      assert.ok(handWritten && handWritten.target === 1000100 && handWritten.host === '10.0.0.99');
      const remotes = actual.hosts.filter((h) => 'remote_host' in h).map((h) => h.remote_host);
      assert.ok(remotes.length >= 4, 'fixture covers remote addresses');
      assert.ok(remotes.some((r) => /^home[0-9]+\.example\.net$/.test(r)), 'names lose case and trailing dot');
      assert.ok(remotes.some((r) => /^198\.51\.100\.[0-9]+$/.test(r)), 'public IPs');
      assert.ok(!remotes.some((r) => /local|ps5box|^172\.|^1\.2\.3$|bad_name|fritz/.test(r)), 'never a LAN name or address');
      compared += actual.hosts.length;
    }
    // The windows-1252 trap: raw bytes 0x80..0x9f must map 1:1, as in latin-1.
    const euro = ChiakiIni.convert(new Uint8Array(buildExport(1, '\n').file), []);
    assert.ok(euro.hosts.some((h) => h.nickname === 'PS5 â\u0082¬'));
    assert.deepEqual(plain(ChiakiIni.convert(new Uint8Array(0), [])), { version: 1, hosts: [], skipped: 0 });
    assert.throws(() => ChiakiIni.convert(new Uint8Array(Buffer.from(
      '[registered_hosts]\n1\\server_mac=@ByteArray(abcdef)\n1\\rp_regist_key=@ByteArray(0123456789abcdef)\n' +
      '1\\rp_key=@ByteArray(0123456789abcdef)\n1\\target=PS5\n')), []));
    return compared;
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

function checkInputs() {
  const { isLanIpv4, normalizeRemoteAddress, normalizePin, normalizeAccountId } = AddConsoleInput;
  for (const ok of ['192.168.1.50', '10.0.0.1', '172.16.255.254']) assert.ok(isLanIpv4(ok), ok);
  for (const bad of ['', '192.168.1', '192.168.1.50.1', '192.168.1.256', '192.168.01.50', '192.168..50',
    ' 192.168.1.50', 'ps5.local', '0.1.2.3', '127.0.0.1', '224.0.0.1', '255.255.255.255'])
    assert.ok(!isLanIpv4(bad), bad);
  // The same cases as tests/test_lan_hosts_edit.cpp (normalize_remote_address).
  const remoteOk = [['198.51.100.7', '198.51.100.7'], ['  203.0.113.20\n', '203.0.113.20'],
    ['10.8.0.5', '10.8.0.5'], ['home.example.net', 'home.example.net'],
    ['\tHome.Example.NET. ', 'home.example.net'], ['my-ps5.example.net', 'my-ps5.example.net'],
    ['1a.example.net', '1a.example.net'], ['xn--bcher-kva.example', 'xn--bcher-kva.example'],
    ['vpn-ps5', 'vpn-ps5']];
  for (const [text, expected] of remoteOk) assert.equal(normalizeRemoteAddress(text), expected, text);
  const longest = ['a'.repeat(63), 'b'.repeat(63), 'c'.repeat(63), 'd'.repeat(61)].join('.');
  assert.equal(longest.length, 253);
  assert.equal(normalizeRemoteAddress(longest), longest);
  assert.equal(normalizeRemoteAddress(longest + '.'), longest);
  assert.equal(normalizeRemoteAddress(longest + 'd'), null);
  assert.equal(normalizeRemoteAddress('a'.repeat(64) + '.example.net'), null);
  for (const bad of ['', '   ', '198.51.100', '198.51.100.7.1', '198.51.100.256', '198.051.100.7', '0.1.2.3',
    '127.0.0.1', '224.0.0.1', '255.255.255.255', '-home.example.net', 'home-.example.net', 'home..example.net',
    '.example.net', 'home.example.net..', 'home_ps5.example.net', 'home example.net', '2001:db8::7',
    '[2001:db8::7]', 'home.example.net:9295', 'http://home.example.net', 'localhost', 'LOCALHOST.',
    'home.example.123', 'café.example.net', 'home.example.net/ps5', 'home\0.example.net'])
    assert.equal(normalizeRemoteAddress(bad), null, JSON.stringify(bad));
  assert.equal(normalizePin('1234 5678'), '12345678');
  assert.equal(normalizePin('0123-4567'), '01234567');
  assert.equal(normalizePin('1234567'), null);
  assert.equal(normalizePin('123456789'), null);
  assert.equal(normalizeAccountId(' AQIDBAUGBwg= '), 'AQIDBAUGBwg=');
  assert.equal(normalizeAccountId('AQIDBAUGBwg'), 'AQIDBAUGBwg');
  assert.equal(normalizeAccountId('AQIDBAUGBwh='), null);  // trailing bits set
  assert.equal(normalizeAccountId('AQIDBAUG'), null);
  assert.equal(normalizeAccountId('18446744073709551616'), null);  // 2^64
  const random = rng(7);
  for (let i = 0; i < 200; i++) {
    const value = BigInt(Math.floor(random() * 2 ** 32)) << 32n | BigInt(Math.floor(random() * 2 ** 32));
    const digits = value.toString().padStart(12, '0');
    const buffer = Buffer.alloc(8);
    buffer.writeBigUInt64LE(BigInt(digits));
    assert.equal(normalizeAccountId(digits), buffer.toString('base64'), digits);
  }
}

function checkSignin() {
  const { normalizeRedirect, isLoginUrl } = SigninInput;
  const { registBody } = AddConsoleInput;
  const redirect = 'https://remoteplay.dl.playstation.net/remoteplay/redirect?code=v3.abc&cid=1';
  assert.equal(normalizeRedirect(`  ${redirect}\n`), redirect);
  // Only Sony's redirect page: that exact origin and path, with a code.
  for (const bad of ['', 'code=abc', 'https://remoteplay.dl.playstation.net/remoteplay/redirect',
    'https://remoteplay.dl.playstation.net/remoteplay/redirect?code=',
    'https://remoteplay.dl.playstation.net/remoteplay/redirect?error=login_required',
    'http://remoteplay.dl.playstation.net/remoteplay/redirect?code=abc',
    'https://remoteplay.dl.playstation.net.evil.test/remoteplay/redirect?code=abc',
    'https://evilremoteplay.dl.playstation.net/remoteplay/redirect?code=abc',
    'https://remoteplay.dl.playstation.net/other?code=abc',
    'https://remoteplay.dl.playstation.net/remoteplay/redirect/?code=abc',
    'https://remoteplay.dl.playstation.net/remoteplay/Redirect?code=abc',
    'https://remoteplay.dl.playstation.net:443/remoteplay/redirect?code=abc',
    'https://remoteplay.dl.playstation.net:8443/remoteplay/redirect?code=abc',
    'https://user@remoteplay.dl.playstation.net/remoteplay/redirect?code=abc',
    'https://remoteplay.dl.playstation.net/remoteplay/redirect#code=abc',
    'HTTPS://REMOTEPLAY.DL.PLAYSTATION.NET/remoteplay/redirect?code=abc',
    `${redirect} x`, `${redirect}${'a'.repeat(9000)}`, null, undefined, 42])
    assert.equal(normalizeRedirect(bad), null, String(bad).slice(0, 80));
  assert.ok(isLoginUrl('https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?x=1'));
  for (const bad of ['', 'javascript:alert(1)', 'http://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize',
    'https://auth.api.sonyentertainmentnetwork.com.evil.test/2.0/oauth/authorize',
    'https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token', '/consoles', null, undefined])
    assert.ok(!isLoginUrl(bad), String(bad));
  // The signed-in account is used by name only; its value never reaches the page.
  assert.deepEqual(plain(registBody('192.0.2.50', '12345678', null)),
    { host: '192.0.2.50', pin: '12345678', use_saved_account: true });
  assert.deepEqual(plain(registBody('192.0.2.50', '12345678', 'AQIDBAUGBwg=')),
    { host: '192.0.2.50', pin: '12345678', psn_account_id: 'AQIDBAUGBwg=' });
}

// ---- the whole page script against a minimal DOM and a fake PS5 ----------

class FakeElement {
  constructor(id = '') {
    Object.assign(this, { id, value: '', textContent: '', hidden: false, disabled: false, checked: false,
      href: '', open: false, dataset: {}, files: [], options: [], listeners: {}, attributes: {} });
  }
  addEventListener(type, fn) { this.listeners[type] = fn; }
  setAttribute(name, value) { this.attributes[name] = value; }
  removeAttribute(name) { this.attributes[name] = undefined; if (name === 'href') this.href = ''; }
  replaceChildren() { this.options = []; }
  append(...children) { this.options.push(...children); }
  focus() {}
  fire(type) { return this.listeners[type]({ preventDefault() {} }); }
}

function loadPage(server) {
  const elements = new Map();
  // Every start tag with an id, hidden when the markup says so.
  for (const [tag] of markup.matchAll(/<[a-z0-9]+\s[^>]*>/g)) {
    const id = /\sid="([a-z-]+)"/.exec(tag);
    if (!id) continue;
    const element = new FakeElement(id[1]);
    element.hidden = /\shidden(?=[\s>])/.test(tag);
    elements.set(id[1], element);
  }
  const calls = [];
  // Elements the script creates become reachable by id once it sets one.
  const createElement = () => new Proxy(new FakeElement(), {
    set(target, key, value) {
      target[key] = value;
      if (key === 'id' && value) elements.set(value, target);
      return true;
    },
  });
  const context = vm.createContext({
    URL, JSON, Date, Promise, Map, Set, BigInt, Number, String, Array, Object, Uint8Array, Error, RegExp,
    document: { getElementById: (id) => elements.get(id), createElement },
    sessionStorage: { getItem: () => null, setItem() {} },
    setTimeout: (fn) => setImmediate(fn),
    fetch: async (path, init) => {
      const body = init.body ? JSON.parse(init.body) : undefined;
      calls.push({ method: init.method, path, body });
      const { status, data } = server(init.method, path, body);
      return { ok: status >= 200 && status < 300, status, json: async () => data };
    },
  });
  vm.runInContext(scriptText, context, { filename: 'page.js' });
  return { $: (id) => elements.get(id), calls };
}

const settle = async () => { for (let i = 0; i < 60; i++) await new Promise((r) => setImmediate(r)); };

// A fake PS5 with the /account/* routes. `psn` is what GET /account/status
// says; the page only ever sees these booleans.
function fakePs5(psn) {
  const state = { psn, signinReply: { status: 202 }, outcome: { state: 'done', message: 'Signed in.', signed_in: true },
    regist: null, signouts: 0 };
  state.server = (method, path, body) => {
    const route = `${method} ${path}`;
    if (route === 'GET /consoles') return { status: 200, data: { registered: [], discovered: [
      { nickname: 'PS5-STOCK', mac: 'aa:bb:cc:dd:ee:01', host: '192.0.2.50', ps5: true, state: 'ready' }] } };
    if (route === 'GET /account/status') {
      if (state.psn.state === 'running') Object.assign(state.psn, state.outcome);
      return { status: 200, data: { ...state.psn } };
    }
    if (route === 'GET /account/login') {
      if (!state.psn.enabled) return { status: 409, data: { status: 'psn_off', message: 'Off.' } };
      return { status: 200, data: { url: 'https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?x=1' } };
    }
    if (route === 'POST /account/signin') {
      if (state.signinReply.status !== 202) return state.signinReply;
      state.psn.state = 'running';
      state.psn.attempt++;
      return { status: 202, data: { ...state.psn } };
    }
    if (route === 'POST /account/signout') {
      state.signouts++;
      Object.assign(state.psn, { state: 'idle', message: '', signed_in: false });
      return { status: 200, data: { ...state.psn } };
    }
    if (route === 'POST /regist') {
      state.regist = body;
      return { status: 202, data: { state: 'running', message: '', attempt: 1 } };
    }
    if (route === 'GET /regist/status') return { status: 200, data: { state: 'done', message: 'Console added', attempt: 1 } };
    throw new Error(`unexpected request ${route}`);
  };
  return state;
}

const offStatus = () => ({ enabled: false, signed_in: false, state: 'idle', message: '', attempt: 0 });
const onStatus = () => ({ enabled: true, signed_in: false, state: 'idle', message: '', attempt: 0 });

// "Play over PSN" off on the PS5: no sign-in on the page, a typed account ID,
// and no /account/* request besides the status.
async function checkPsnOffFlow() {
  const ps5 = fakePs5(offStatus());
  const { $, calls } = loadPage(ps5.server);
  await settle();
  assert.equal($('psn').hidden, true);
  assert.equal($('account-wrap').hidden, false);
  assert.equal($('saved-account').hidden, true);
  assert.equal($('use-saved').hidden, true);
  assert.equal($('login').href, '');
  $('console').value = '192.0.2.50';
  $('pin').value = '1234 5678';
  $('account').value = '';
  await $('pin-form').fire('submit');
  assert.equal(ps5.regist, null, 'no account ID, no request');
  assert.equal($('pin-status').dataset.kind, 'error');
  $('account').value = 'AQIDBAUGBwg=';
  await $('pin-form').fire('submit');
  assert.deepEqual(ps5.regist, { host: '192.0.2.50', pin: '12345678', psn_account_id: 'AQIDBAUGBwg=' });
  assert.deepEqual(calls.filter((c) => c.path.startsWith('/account/')).map((c) => c.path), ['/account/status']);
}

async function checkSigninFlow() {
  const ps5 = fakePs5(onStatus());
  const { $, calls } = loadPage(ps5.server);
  await settle();
  assert.equal($('psn').hidden, false);
  assert.equal($('psn-out').hidden, false);
  assert.equal($('psn-in').hidden, true);
  assert.equal($('login').href, 'https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?x=1');
  assert.equal($('account-wrap').hidden, false);

  // A wrong paste is refused without a request, and stays in the field.
  $('redirect').value = 'https://example.net/?code=abc';
  await $('signin').fire('click');
  assert.equal($('signin-status').dataset.kind, 'error');
  assert.equal($('redirect').value, 'https://example.net/?code=abc');
  assert.ok(!calls.some((c) => c.path === '/account/signin'));

  const redirect = 'https://remoteplay.dl.playstation.net/remoteplay/redirect?code=v3.abc';
  $('redirect').value = redirect;
  await $('signin').fire('click');
  assert.deepEqual(calls.find((c) => c.path === '/account/signin').body, { redirect_url: redirect });
  assert.equal($('signin-status').dataset.kind, 'ok');
  assert.equal($('redirect').value, '', 'the used address is cleared');
  assert.equal($('psn-out').hidden, true);
  assert.equal($('psn-in').hidden, false);
  assert.equal($('saved-account').hidden, false);
  assert.equal($('account-wrap').hidden, true);

  // Registration then names the signed-in account instead of sending one.
  $('console').value = '192.0.2.50';
  $('pin').value = '1234 5678';
  await $('pin-form').fire('submit');
  assert.deepEqual(ps5.regist, { host: '192.0.2.50', pin: '12345678', use_saved_account: true });

  // "Use another account ID" brings the field back and its value is sent.
  $('other-account').fire('click');
  assert.equal($('account-wrap').hidden, false);
  assert.equal($('use-saved').hidden, false);
  $('account').value = 'AQIDBAUGBwg=';
  $('pin').value = '12345678';
  $('console').value = '192.0.2.50';
  await $('pin-form').fire('submit');
  assert.deepEqual(ps5.regist, { host: '192.0.2.50', pin: '12345678', psn_account_id: 'AQIDBAUGBwg=' });
  $('use-saved').fire('click');
  assert.equal($('account-wrap').hidden, true);

  // Sign out: the page goes back to the sign-in and the typed account ID.
  await $('signout').fire('click');
  assert.equal(ps5.signouts, 1);
  assert.equal($('psn-in').hidden, true);
  assert.equal($('psn-out').hidden, false);
  assert.equal($('saved-account').hidden, true);
  assert.equal($('account-wrap').hidden, false);
}

async function checkSigninFailures() {
  const ps5 = fakePs5(onStatus());
  const { $ } = loadPage(ps5.server);
  await settle();
  const redirect = 'https://remoteplay.dl.playstation.net/remoteplay/redirect?code=v3.abc';

  // The PS5's own explanation is shown, e.g. a DNS block it could not get around.
  ps5.outcome = { state: 'failed', message: 'its DNS blocks it, and DNS-over-HTTPS failed too' };
  $('redirect').value = redirect;
  await $('signin').fire('click');
  assert.equal($('signin-status').dataset.kind, 'error');
  assert.equal($('signin-status').textContent, 'its DNS blocks it, and DNS-over-HTTPS failed too');
  assert.equal($('psn-in').hidden, true);

  ps5.signinReply = { status: 409, data: { status: 'busy', message: 'A sign-in is already running.' } };
  $('redirect').value = redirect;
  await $('signin').fire('click');
  assert.equal($('signin-status').textContent, 'A sign-in is already running.');

  // Switched off on the PS5 meanwhile: the page hides the sign-in.
  ps5.signinReply = { status: 409, data: { status: 'psn_off', message: 'Turn on Play over PSN first.' } };
  $('redirect').value = redirect;
  await $('signin').fire('click');
  assert.equal($('signin-status').textContent, 'Turn on Play over PSN first.');
  assert.equal($('psn').hidden, true);
  assert.equal($('account-wrap').hidden, false);
}

// A chiaki-ng export with one console: its LAN IP and a DDNS name as manual
// hosts (fake keys).
function remoteExport() {
  const lines = ['[manual_hosts]'];
  const kv = (key, value) => lines.push(Buffer.concat([Buffer.from(key + '=', 'latin1'), qtEscape(value)]).toString('latin1'));
  const mac = [0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x01];
  [['192.168.1.50', 1], ['Home.Example.NET', 2]].forEach(([host, n]) => {
    kv(`${n}\\host`, host);
    kv(`${n}\\registered`, 'true');
    kv(`${n}\\registered_mac`, byteArray(mac));
  });
  lines.push('size=2', '[registered_hosts]');
  kv('1\\server_mac', byteArray(mac));
  kv('1\\server_nickname', 'PS5-STOCK');
  kv('1\\target', '1000100');
  kv('1\\rp_regist_key', byteArray([...Buffer.from('1a2b3c4d', 'latin1'), ...Array(8).fill(0)]));
  kv('1\\rp_key', byteArray(Array.from({ length: 16 }, (_, i) => 0xa0 + i)));
  kv('1\\rp_key_type', '0');
  lines.push('size=1');
  return Buffer.from(lines.join('\n') + '\n', 'latin1');
}

// The import tab keeps chiaki-ng's remote address, lets it be edited or
// cleared, and never sends an invalid one.
async function checkImportFlow() {
  const imports = [];
  const { $, calls } = loadPage((method, path, body) => {
    const route = `${method} ${path}`;
    if (route === 'GET /consoles') return { status: 200, data: { registered: [], discovered: [] } };
    if (route === 'GET /account/status') return { status: 200, data: offStatus() };
    if (route === 'POST /hosts/import') {
      imports.push(body);
      return { status: 200, data: { status: 'imported', message: 'Added 1 console.' } };
    }
    throw new Error(`unexpected request ${route}`);
  });
  await settle();
  const file = remoteExport();
  const choose = async () => {
    $('ini').files = [{ size: file.length, arrayBuffer: async () => new Uint8Array(file).buffer }];
    await $('ini').fire('change');
    await settle();
  };
  await choose();
  assert.equal($('address-0').value, '192.168.1.50');
  assert.equal($('remote-0').value, 'home.example.net', 'prefilled from the manual remote host');

  $('remote-0').value = 'not a host';
  await $('import').fire('click');
  assert.equal($('import-status').dataset.kind, 'error');
  assert.equal(imports.length, 0, 'an invalid remote address is never sent');

  $('remote-0').value = ' Home.Example.NET. ';
  await $('import').fire('click');
  assert.equal(imports.length, 1);
  const sent = imports[0].hosts[0];
  assert.equal(sent.host, '192.168.1.50');
  assert.equal(sent.remote_host, 'home.example.net');
  assert.equal(sent.regist_key_hex, '31613262336334640000000000000000');

  await choose();
  $('remote-0').value = '  ';
  await $('import').fire('click');
  assert.equal(imports.length, 2);
  assert.ok(!('remote_host' in imports[1].hosts[0]), 'a cleared field sends none');
  assert.ok(calls.every((c) => !c.path.startsWith('/account/') || c.path === '/account/status'));
}

// Behaviour first, so a logic change reports its real failure before the hash.
const compared = checkDecoder();
checkInputs();
checkSignin();
await checkPsnOffFlow();
await checkSigninFlow();
await checkSigninFailures();
await checkImportFlow();
checkPage();
console.log(`add_console_page: ok (${compared} hosts matched chiaki-ini-to-hosts.py)`);
