// SPDX-License-Identifier: GPL-3.0-or-later
// Runs the in-browser chiaki-ng .ini decoder from include/add_console_page.hpp
// in Node and compares it with tools/lan/chiaki-ini-to-hosts.py on synthetic
// exports with fake keys. Also checks the page's CSP script hash and wiring.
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
  .map((m) => ({ name: m[1], text: m[3] }));
assert.deepEqual(parts.map((p) => p.name),
  ['kAddConsolePageHead', 'kAddConsoleLogicJs', 'kAddConsoleAppJs', 'kAddConsolePageTail']);
const [head, logicJs, appJs, tail] = parts.map((p) => p.text);
const page = head + logicJs + appJs + tail;

function checkPage() {
  assert.ok(head.endsWith('<script>') && tail.startsWith('</script>'), 'one inline script');
  const scriptText = logicJs + appJs;
  const hash = createHash('sha256').update(scriptText, 'utf8').digest('base64');
  const csp = /script-src 'sha256-([^']+)'/.exec(head);
  assert.ok(csp, 'CSP meta with a script hash');
  assert.equal(csp[1], hash,
    `CSP script hash is stale: set 'sha256-${hash}' in kAddConsolePageHead`);
  assert.ok(!/https?:\/\//.test(page), 'page loads nothing from other hosts');
  assert.ok(!/innerHTML|outerHTML|insertAdjacentHTML|document\.write|eval\(|new Function/.test(scriptText),
    'no HTML injection sinks');
  assert.ok(!/\son[a-z]+=/.test(head), 'no inline event handlers (blocked by the CSP)');
  for (const [, id] of appJs.matchAll(/\$\('([a-z-]+)'\)/g))
    assert.ok(head.includes(`id="${id}"`), `element #${id} exists`);
  for (const path of ['/consoles', '/regist', '/regist/status', '/hosts/import'])
    assert.ok(appJs.includes(`'${path}'`), `page uses ${path}`);
  assert.ok(Buffer.byteLength(page) < 48 * 1024, 'page stays small');
}

// ---- decoder under test --------------------------------------------------

const { ChiakiIni, AddConsoleInput } =
  vm.runInThisContext(logicJs + '\n;({ ChiakiIni, AddConsoleInput });', { filename: 'logic.js' });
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
  }
  manual.push({ mac: bytes(6), host: '10.9.9.9' });   // matches nothing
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
  const { isLanIpv4, normalizePin, normalizeAccountId } = AddConsoleInput;
  for (const ok of ['192.168.1.50', '10.0.0.1', '172.16.255.254']) assert.ok(isLanIpv4(ok), ok);
  for (const bad of ['', '192.168.1', '192.168.1.50.1', '192.168.1.256', '192.168.01.50', '192.168..50',
    ' 192.168.1.50', 'ps5.local', '0.1.2.3', '127.0.0.1', '224.0.0.1', '255.255.255.255'])
    assert.ok(!isLanIpv4(bad), bad);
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

// Behaviour first, so a logic change reports its real failure before the hash.
const compared = checkDecoder();
checkInputs();
checkPage();
console.log(`add_console_page: ok (${compared} hosts matched chiaki-ini-to-hosts.py)`);
