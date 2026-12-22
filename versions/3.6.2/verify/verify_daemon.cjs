#!/usr/bin/env node
// SPDX-License-Identifier: MIT
//=============================================================================
//  End-to-End Verification, Adversarial Red-Team & Throughput Suite
//  for mscore-daemon (Pure MEMFS Stream-Only Architecture)
//
//  Verifies:
//    1. Warm worker_threads pool startup + GET /status over Unix Domain Socket
//    2. Live UDS socket hijack protection (second daemon fails EADDRINUSE without
//       unlinking the active daemon's socket)
//    3. Streamed ZIP_STORED .mscz in -> streamed POSIX/PAX .tar out (`application/x-tar`)
//       over UDS consumed live via Python 3 stdlib (`socket.AF_UNIX` + `http.client` +
//       `tarfile r|`), asserting parts-only output (color_type=0 PNGs + PDFs)
//    4. Stream-only enforcement (`?out_dir=...` -> HTTP 400), corrupt .mscz isolation
//       (HTTP 422), and TCP listener streaming
//    5. Adversarial edge cases:
//       - Duplicate part names (`Violin`, `Violin_2`) disambiguation without overwrite
//       - >100-byte UTF-8 CJK part names via POSIX.1-2001 PAX ('x') extended headers
//       - Colored element + `transparent=1&grayscale=1` -> 2-channel 8-bit
//         `PNG_COLOR_TYPE_GRAY_ALPHA` (`color_type = 4`)
//       - Oversized page dimensions (>64 MP) cleanly rejected without corrupting Wasm
//         address `0x0` or poisoning the worker
//    6. 25-job sequential warm-worker RSS profile proving flat C++ memory (no
//       `MasterScore::_movements` / `Score::_pages` leak)
//    7. Parallel 2-worker throughput benchmark + live `--max-jobs-per-worker` recycling
//=============================================================================
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const http = require('node:http');
const net = require('node:net');
const path = require('node:path');
const zlib = require('node:zlib');
const { spawn, execFileSync } = require('node:child_process');

const BUILD_DIR = process.env.MS3_BUILD_DIR || path.resolve(__dirname, '../../../build/3.6.2');
const DAEMON_BIN = path.resolve(__dirname, '../../../orchestrator/mscore-daemon');
const ENGINE_SPEC = `3.6.2=${path.join(BUILD_DIR, 'out')}`;
const CLI_BIN = path.join(BUILD_DIR, 'out', 'mscore-cli');
const SCORE_PATH = process.env.TEST_SCORE || path.resolve(__dirname, '../../../test-fixtures/MuseScore_3.6.2.mscz');
const TEST_ROOT = `/tmp/ms3-daemon-verify-${process.pid}`;
const SOCK_PATH = path.join(TEST_ROOT, 'mscore-wasm.sock');
const MEM_SOCK_PATH = path.join(TEST_ROOT, 'mscore-mem.sock');
const ZERO_SOCK_PATH = path.join(TEST_ROOT, 'mscore-zero.sock');

// Minimal CRC32 + ZIP_STORED builder & .mscz reader for crafting adversarial test archives
const CRC_TABLE = (() => {
  const t = new Uint32Array(256);
  for (let i = 0; i < 256; i++) {
    let c = i;
    for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
    t[i] = c >>> 0;
  }
  return t;
})();

function crc32(buf) {
  let c = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    c = CRC_TABLE[(c ^ buf[i]) & 0xff] ^ (c >>> 8);
  }
  return (c ^ 0xffffffff) >>> 0;
}

function buildZipStored(entries) {
  const localParts = [];
  const cdParts = [];
  let offset = 0;
  for (const { name, data } of entries) {
    const nameBuf = Buffer.from(name, 'utf8');
    const body = Buffer.isBuffer(data) ? data : Buffer.from(data);
    const sum = crc32(body);

    const lh = Buffer.alloc(30);
    lh.writeUInt32LE(0x04034b50, 0);
    lh.writeUInt16LE(20, 4);
    lh.writeUInt16LE(0x0800, 6); // UTF-8 flag
    lh.writeUInt16LE(0, 8);      // method 0 = STORED
    lh.writeUInt16LE(0, 10);
    lh.writeUInt16LE(0x0021, 12);
    lh.writeUInt32LE(sum, 14);
    lh.writeUInt32LE(body.length, 18);
    lh.writeUInt32LE(body.length, 22);
    lh.writeUInt16LE(nameBuf.length, 26);
    lh.writeUInt16LE(0, 28);

    localParts.push(lh, nameBuf, body);

    const cd = Buffer.alloc(46);
    cd.writeUInt32LE(0x02014b50, 0);
    cd.writeUInt16LE(20, 4);
    cd.writeUInt16LE(20, 6);
    cd.writeUInt16LE(0x0800, 8);
    cd.writeUInt16LE(0, 10);
    cd.writeUInt16LE(0, 12);
    cd.writeUInt16LE(0x0021, 14);
    cd.writeUInt32LE(sum, 16);
    cd.writeUInt32LE(body.length, 20);
    cd.writeUInt32LE(body.length, 24);
    cd.writeUInt16LE(nameBuf.length, 28);
    cd.writeUInt16LE(0, 30);
    cd.writeUInt16LE(0, 32);
    cd.writeUInt16LE(0, 34);
    cd.writeUInt16LE(0, 36);
    cd.writeUInt32LE(0, 38);
    cd.writeUInt32LE(offset, 42);
    cdParts.push(cd, nameBuf);

    offset += 30 + nameBuf.length + body.length;
  }
  const cdBuf = Buffer.concat(cdParts);
  const eocd = Buffer.alloc(22);
  eocd.writeUInt32LE(0x06054b50, 0);
  eocd.writeUInt16LE(0, 4);
  eocd.writeUInt16LE(0, 6);
  eocd.writeUInt16LE(entries.length, 8);
  eocd.writeUInt16LE(entries.length, 10);
  eocd.writeUInt32LE(cdBuf.length, 12);
  eocd.writeUInt32LE(offset, 16);
  eocd.writeUInt16LE(0, 20);
  return Buffer.concat([...localParts, cdBuf, eocd]);
}

function unpackZipEntries(zipBuf) {
  // Locate EOCD
  let eocdOff = -1;
  for (let i = zipBuf.length - 22; i >= Math.max(0, zipBuf.length - 65557); i--) {
    if (zipBuf.readUInt32LE(i) === 0x06054b50) {
      eocdOff = i;
      break;
    }
  }
  assert(eocdOff >= 0, 'Missing ZIP EOCD');
  const count = zipBuf.readUInt16LE(eocdOff + 10);
  let cdPos = zipBuf.readUInt32LE(eocdOff + 16);
  const entries = [];
  for (let i = 0; i < count; i++) {
    assert.strictEqual(zipBuf.readUInt32LE(cdPos), 0x02014b50);
    const method = zipBuf.readUInt16LE(cdPos + 10);
    const compSize = zipBuf.readUInt32LE(cdPos + 20);
    const fnLen = zipBuf.readUInt16LE(cdPos + 28);
    const extraLen = zipBuf.readUInt16LE(cdPos + 30);
    const commentLen = zipBuf.readUInt16LE(cdPos + 32);
    const localOff = zipBuf.readUInt32LE(cdPos + 42);
    const name = zipBuf.subarray(cdPos + 46, cdPos + 46 + fnLen).toString('utf8');

    const lFnLen = zipBuf.readUInt16LE(localOff + 26);
    const lExtraLen = zipBuf.readUInt16LE(localOff + 28);
    const dataStart = localOff + 30 + lFnLen + lExtraLen;
    const raw = zipBuf.subarray(dataStart, dataStart + compSize);
    const data = method === 0 ? Buffer.from(raw) : zlib.inflateRawSync(raw);
    entries.push({ name, data });
    cdPos += 46 + fnLen + extraLen + commentLen;
  }
  return entries;
}

function parseTarViaPython(tarBuf) {
  const py = `
import io, json, struct, sys, tarfile
raw = sys.stdin.buffer.read()
files = []
with tarfile.open(fileobj=io.BytesIO(raw), mode="r|*") as tf:
    for m in tf:
        if not m.isfile():
            continue
        data = tf.extractfile(m).read()
        e = {"name": m.name, "size": len(data)}
        if m.name.endswith(".png"):
            assert data[:8] == b"\\x89PNG\\r\\n\\x1a\\n", "Invalid PNG magic"
            w, h, bd, ct = struct.unpack(">IIBB", data[16:26])
            e.update({"width": w, "height": h, "bit_depth": bd, "color_type": ct})
        elif m.name.endswith(".pdf"):
            assert data[:7] == b"%PDF-1.", "Invalid PDF magic"
            import re
            e["pages"] = data.count(b"/Type /Page") - data.count(b"/Type /Pages")
            e["base_fonts"] = sorted({x.decode("latin1") for x in re.findall(rb"/BaseFont\\s*/([A-Za-z0-9+._-]+)", data)})
        files.append(e)
print(json.dumps(files))
`;
  const out = execFileSync('python3', ['-c', py], {
    input: tarBuf,
    maxBuffer: 64 * 1024 * 1024,
  });
  return JSON.parse(out.toString('utf8'));
}

function readProcessRssMb(pid) {
  let totalKb = 0;
  for (const entry of fs.readdirSync('/proc')) {
    if (!/^\d+$/.test(entry)) continue;
    try {
      const status = fs.readFileSync(`/proc/${entry}/status`, 'utf8');
      const p = Number(entry);
      const ppidMatch = status.match(/^PPid:\s+(\d+)/m);
      const ppid = ppidMatch ? Number(ppidMatch[1]) : -1;
      if (p === pid || ppid === pid) {
        // Prefer smaps_rollup Pss so shared /usr/bin/node executable pages are not double-counted
        try {
          const smaps = fs.readFileSync(`/proc/${entry}/smaps_rollup`, 'utf8');
          const pm = smaps.match(/^Pss:\s+(\d+)\s+kB/m);
          if (pm) {
            totalKb += Number(pm[1]);
            continue;
          }
        } catch (_) {}
        const m = status.match(/^VmRSS:\s+(\d+)\s+kB/m);
        if (m) totalKb += Number(m[1]);
      }
    } catch (_) {}
  }
  return totalKb / 1024;
}

function getFreeTcpPort() {
  return new Promise((resolve, reject) => {
    const srv = net.createServer();
    srv.once('error', reject);
    srv.listen(0, '127.0.0.1', () => {
      const { port } = srv.address();
      srv.close(() => resolve(port));
    });
  });
}

function httpRequest(opts, bodyBuf = null) {
  return new Promise((resolve, reject) => {
    const req = http.request(opts, (res) => {
      const chunks = [];
      res.on('data', (c) => chunks.push(c));
      res.on('end', () => {
        resolve({
          status: res.statusCode,
          headers: res.headers,
          body: Buffer.concat(chunks),
        });
      });
    });
    req.once('error', reject);
    if (bodyBuf) {
      const mid = Math.floor(bodyBuf.length / 2);
      req.write(bodyBuf.subarray(0, mid));
      req.end(bodyBuf.subarray(mid));
    } else {
      req.end();
    }
  });
}

async function waitForStatus(socketPath, timeoutMs = 15000, requireIdle = 1) {
  const deadline = Date.now() + timeoutMs;
  let lastErr = null;
  while (Date.now() < deadline) {
    if (fs.existsSync(socketPath)) {
      try {
        const res = await httpRequest({
          socketPath,
          path: '/status',
          method: 'GET',
        });
        if (res.status === 200) {
          const json = JSON.parse(res.body.toString('utf8'));
          if (json.ok && json.workers_idle >= requireIdle) return json;
        }
      } catch (err) {
        lastErr = err;
      }
    }
    await new Promise((r) => setTimeout(r, 50));
  }
  throw new Error(`Daemon did not become healthy within ${timeoutMs} ms (${lastErr})`);
}

async function main() {
  assert(fs.existsSync(DAEMON_BIN), `Missing daemon script: ${DAEMON_BIN}`);
  assert(fs.existsSync(SCORE_PATH), `Missing sample score: ${SCORE_PATH}`);
  fs.mkdirSync(TEST_ROOT, { recursive: true });

  console.log('=== 0. One-shot mscore-cli regression check ===');
  const cliVer = execFileSync(CLI_BIN, ['--version'], { encoding: 'utf8' }).trim();
  console.log(`  mscore-cli --version -> ${cliVer}`);
  assert(cliVer.includes('3.6.2'), `Unexpected CLI version: ${cliVer}`);

  const baseZipEntries = unpackZipEntries(fs.readFileSync(SCORE_PATH));
  const storedMsczBuf = buildZipStored(baseZipEntries);

  const tcpPort = await getFreeTcpPort();
  const spawnT0 = process.hrtime.bigint();
  const daemonProc = spawn(
    process.execPath,
    [
      DAEMON_BIN,
      '--engine', ENGINE_SPEC,
      '--unix-socket', SOCK_PATH,
      '--listen', `127.0.0.1:${tcpPort}`,
      '--workers', '2',
      '--min-workers', '2',
      '--max-jobs-per-worker', '5',
    ],
    { stdio: ['ignore', 'pipe', 'pipe'] }
  );

  let daemonLogs = '';
  daemonProc.stdout.on('data', (d) => { daemonLogs += d.toString(); });
  daemonProc.stderr.on('data', (d) => { daemonLogs += d.toString(); });

  try {
    console.log('\n=== 1. Warm Pool Boot & GET /status over Unix Domain Socket ===');
    const health = await waitForStatus(SOCK_PATH);
    const readyMs = Number(process.hrtime.bigint() - spawnT0) / 1e6;
    console.log(
      `  Daemon ready in ${readyMs.toFixed(1)} ms ` +
      `(mode=${health.mode}, wasm_compile=${health.engines['3.6.2'].wasm_compile_ms} ms, workers=${health.workers_total}, ` +
      `worker_heaps=${health.workers.map((w) => w.heap_mb + 'MB').join(', ')})`
    );
    assert.strictEqual(health.mode, 'stream-only');
    assert.strictEqual(health.workers_total, 2);
    assert.strictEqual(health.workers_idle, 2);

    console.log('\n=== 2. Live UDS Socket Hijack Protection (EADDRINUSE) ===');
    const dupRes = await new Promise((resolve) => {
      const dup = spawn(
        process.execPath,
        [DAEMON_BIN, '--engine', ENGINE_SPEC, '--unix-socket', SOCK_PATH, '--workers', '1'],
        { stdio: ['ignore', 'pipe', 'pipe'] }
      );
      let out = '';
      dup.stdout.on('data', (d) => { out += d.toString(); });
      dup.stderr.on('data', (d) => { out += d.toString(); });
      dup.on('close', (code) => resolve({ code, out }));
    });
    assert.notStrictEqual(dupRes.code, 0, 'Duplicate daemon on live UDS must fail non-zero');
    assert(/EADDRINUSE|already in use/i.test(dupRes.out), `Expected EADDRINUSE message, got: ${dupRes.out}`);
    const afterDupHealth = await waitForStatus(SOCK_PATH);
    assert.strictEqual(afterDupHealth.ok, true, 'Primary daemon UDS must remain alive after duplicate bind attempt');
    console.log('  Duplicate daemon cleanly rejected with EADDRINUSE; active UDS untouched.');

    console.log('\n=== 3. Python Stdlib UDS Client: Stream ZIP_STORED .mscz In -> Stream .tar Out ===');
    const storedPath = path.join(TEST_ROOT, 'Sample_Stored.mscz');
    fs.writeFileSync(storedPath, storedMsczBuf);
    const pyScript = `
import http.client, json, socket, struct, sys, tarfile, time

sock_path, score_path = sys.argv[1], sys.argv[2]
with open(score_path, "rb") as f:
    mscz_bytes = f.read()

class UDSHTTPConnection(http.client.HTTPConnection):
    def __init__(self, path):
        super().__init__("localhost")
        self.unix_path = path
    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect(self.unix_path)

def chunk_gen(buf, step=16384):
    for off in range(0, len(buf), step):
        yield buf[off:off + step]

t0 = time.perf_counter()
conn = UDSHTTPConnection(sock_path)
conn.request(
    "POST",
    "/render?formats=png,pdf&dpi=144&grayscale=1",
    body=chunk_gen(mscz_bytes),
    headers={"Content-Type": "application/octet-stream", "Transfer-Encoding": "chunked"},
    encode_chunked=True,
)
resp = conn.getresponse()
assert resp.status == 200, f"Expected 200, got {resp.status}: {resp.read()}"
assert resp.getheader("Content-Type") == "application/x-tar"

files = []
with tarfile.open(fileobj=resp, mode="r|*") as tf:
    for member in tf:
        if not member.isfile():
            continue
        data = tf.extractfile(member).read()
        entry = {"name": member.name, "size": len(data)}
        if member.name.endswith(".png"):
            assert data[:8] == b"\\x89PNG\\r\\n\\x1a\\n", "Bad PNG magic"
            w, h, bit_depth, color_type = struct.unpack(">IIBB", data[16:26])
            entry.update({"width": w, "height": h, "bit_depth": bit_depth, "color_type": color_type})
        elif member.name.endswith(".pdf"):
            assert data[:7] == b"%PDF-1.", "Bad PDF header"
            entry["pages"] = data.count(b"/Type /Page") - data.count(b"/Type /Pages")
        files.append(entry)

elapsed_ms = (time.perf_counter() - t0) * 1000.0
print(json.dumps({
    "client_elapsed_ms": round(elapsed_ms, 1),
    "server_elapsed_ms": float(resp.getheader("X-Render-Elapsed-Ms")),
    "part_count": int(resp.getheader("X-Render-Part-Count")),
    "files": files,
}))
conn.close()
`;
    const pyOut = execFileSync('python3', ['-c', pyScript, SOCK_PATH, storedPath], {
      encoding: 'utf8',
    });
    const streamRes = JSON.parse(pyOut);
    console.log(
      `  Streamed tar over UDS (ZIP_STORED input): ${streamRes.files.length} part files ` +
      `(part_count=${streamRes.part_count}) in ${streamRes.client_elapsed_ms} ms ` +
      `(worker render=${streamRes.server_elapsed_ms} ms)`
    );
    const streamedNames = streamRes.files.map((f) => f.name);
    console.log(`  Files: ${streamedNames.join(', ')}`);

    const expectedParts = streamRes.part_count;
    const expectedPngCount = streamRes.files.filter((f) => f.name.endsWith('.png')).length;
    const expectedPdfCount = streamRes.files.filter((f) => f.name.endsWith('.pdf')).length;
    assert(expectedParts >= 3, `Expected >=3 parts in test score, got ${expectedParts}`);
    assert.strictEqual(expectedPdfCount, expectedParts, 'Expected 1 PDF per part');
    assert(expectedPngCount >= expectedParts, 'Expected >=1 PNG per part');
    assert(!streamedNames.some((n) => /^Score/i.test(n)), 'Full score must NOT be rendered in parts scope');
    for (const f of streamRes.files) {
      if (f.name.endsWith('.png')) {
        assert.strictEqual(f.bit_depth, 8);
        assert.strictEqual(f.color_type, 0, `${f.name}: expected native color_type=0`);
      } else if (f.name.endsWith('.pdf')) {
        assert(f.pages >= 1, `${f.name}: expected >=1 page in part PDF`);
      }
    }

    console.log('\n=== 4. Stream-Only Policy Enforcement, TCP Streaming & Corrupt Input Isolation ===');
    const outDirHttp = await httpRequest(
      {
        socketPath: SOCK_PATH,
        path: `/render?formats=png&out_dir=${encodeURIComponent('/tmp/should-be-rejected')}`,
        method: 'POST',
      },
      storedMsczBuf
    );
    assert.strictEqual(outDirHttp.status, 400, `Expected HTTP 400 for out_dir in stream-only mode, got ${outDirHttp.status}`);
    console.log(`  out_dir parameter rejected in stream-only mode -> HTTP ${outDirHttp.status}`);

    const tcpHttp = await httpRequest(
      {
        host: '127.0.0.1',
        port: tcpPort,
        path: '/render?formats=pdf&grayscale=1',
        method: 'POST',
        headers: { 'Content-Type': 'application/octet-stream' },
      },
      storedMsczBuf
    );
    assert.strictEqual(tcpHttp.status, 200, `TCP stream failed: ${tcpHttp.body}`);
    const tcpFiles = parseTarViaPython(tcpHttp.body);
    assert.strictEqual(tcpFiles.length, expectedParts, `Expected ${expectedParts} part PDFs over TCP stream`);
    console.log(`  TCP listener streamed ${tcpFiles.length} part PDFs cleanly.`);

    const corruptHttp = await httpRequest(
      {
        socketPath: SOCK_PATH,
        path: '/render?formats=png',
        method: 'POST',
      },
      Buffer.from('NOT_A_VALID_MSCZ_ARCHIVE')
    );
    assert.strictEqual(corruptHttp.status, 422, `Expected 422 for corrupt .mscz, got ${corruptHttp.status}`);
    console.log(`  Corrupt .mscz cleanly isolated -> HTTP ${corruptHttp.status}`);

    console.log('\n=== 5. Adversarial Edge Cases (Duplicate Parts, PAX UTF-8 >100B, Gray+Alpha color_type=4, >64MP Guard) ===');
    const mscxEntry = baseZipEntries.find((e) => e.name.endsWith('.mscx'));
    assert(mscxEntry, 'Expected .mscx inside sample .mscz');
    const origMscx = mscxEntry.data.toString('utf8');

    // 5a & 5b: Duplicate part titles ("Violin", "Violin") + >100-byte UTF-8 CJK part title
    const longCjkTitle = '日本語パート名テスト_' + 'ヴァイオリン第一パート長名検証_'.repeat(3) + '終';
    assert(Buffer.byteLength(longCjkTitle, 'utf8') > 115, 'Expected >115 UTF-8 bytes in CJK title');
    let excerptIdx = 0;
    const dupCjkMscx = origMscx.replace(/<name>([^<]+)<\/name>(\s*<\/Score>)/g, (m, _oldName, suffix) => {
      excerptIdx++;
      if (excerptIdx === 1 || excerptIdx === 2) {
        return `<name>Violin</name>${suffix}`;
      }
      if (excerptIdx === 3) {
        return `<name>${longCjkTitle}</name>${suffix}`;
      }
      return m;
    });
    assert(excerptIdx >= 3, 'Expected >=3 <name>...</name></Score> blocks in test score');
    const dupCjkZip = buildZipStored(
      baseZipEntries.map((e) => (e.name === mscxEntry.name ? { name: e.name, data: Buffer.from(dupCjkMscx, 'utf8') } : e))
    );
    const dupCjkRes = await httpRequest(
      {
        socketPath: SOCK_PATH,
        path: '/render?formats=png,pdf&dpi=72&grayscale=1',
        method: 'POST',
      },
      dupCjkZip
    );
    assert.strictEqual(dupCjkRes.status, 200, `Duplicate/CJK render failed: ${dupCjkRes.body}`);
    const dupCjkFiles = parseTarViaPython(dupCjkRes.body);
    const dupPdfNames = dupCjkFiles.filter((f) => f.name.endsWith('.pdf')).map((f) => f.name);
    console.log(`  Disambiguated + PAX part PDFs (${dupPdfNames.length}): ${dupPdfNames.join(' | ')}`);
    assert.strictEqual(dupPdfNames.length, expectedParts, `All ${expectedParts} parts must survive duplicate + CJK naming without overwrite`);
    assert(dupPdfNames.includes('Violin.pdf'), 'Missing Violin.pdf');
    assert(dupPdfNames.includes('Violin_2.pdf'), 'Missing disambiguated Violin_2.pdf');
    assert(
      dupPdfNames.some((n) => n.startsWith('日本語パート名テスト_') && Buffer.byteLength(n, 'utf8') > 110),
      `Expected >110-byte UTF-8 CJK PDF name via PAX header, got: ${dupPdfNames.join(', ')}`
    );

    // 5c: Colored element + transparent=1 + grayscale=1 -> 2-channel 8-bit PNG_COLOR_TYPE_GRAY_ALPHA (color_type = 4)
    const coloredMscx = origMscx.replace(
      /<Note>/g,
      '<Note><color r="220" g="40" b="30" a="255"/>'
    );
    const coloredZip = buildZipStored(
      baseZipEntries.map((e) => (e.name === mscxEntry.name ? { name: e.name, data: Buffer.from(coloredMscx, 'utf8') } : e))
    );
    const grayAlphaRes = await httpRequest(
      {
        socketPath: SOCK_PATH,
        path: '/render?formats=png&dpi=72&grayscale=1&transparent=1',
        method: 'POST',
      },
      coloredZip
    );
    assert.strictEqual(grayAlphaRes.status, 200, `Gray+Alpha render failed: ${grayAlphaRes.body}`);
    const grayAlphaFiles = parseTarViaPython(grayAlphaRes.body);
    const colorTypes = [...new Set(grayAlphaFiles.map((f) => f.color_type))].sort();
    console.log(`  Transparent + Grayscale colored score PNG color_types: ${colorTypes.join(', ')}`);
    assert(
      grayAlphaFiles.some((f) => f.color_type === 4 && f.bit_depth === 8),
      `Expected >=1 part with colored note to emit 8-bit Gray+Alpha (color_type=4), got ${JSON.stringify(grayAlphaFiles)}`
    );
    assert(
      !grayAlphaFiles.some((f) => f.color_type === 6 || f.color_type === 2),
      'Transparent grayscale export must NEVER fall back to 4-channel RGBA (color_type=6) or RGB (color_type=2)'
    );

    // 5d: Oversized page dimensions (>64 MP) guard
    const hugePageMscx = origMscx
      .replace(/<pageHeight>[^<]+<\/pageHeight>/g, '<pageHeight>300</pageHeight>')
      .replace(/<pageWidth>[^<]+<\/pageWidth>/g, '<pageWidth>300</pageWidth>');
    const hugeZip = buildZipStored(
      baseZipEntries.map((e) => (e.name === mscxEntry.name ? { name: e.name, data: Buffer.from(hugePageMscx, 'utf8') } : e))
    );
    const hugeRes = await httpRequest(
      {
        socketPath: SOCK_PATH,
        path: '/render?formats=png&dpi=300',
        method: 'POST',
      },
      hugeZip
    );
    assert(hugeRes.status === 422 || hugeRes.status === 500, `Expected 422/500 on >64MP page, got ${hugeRes.status}`);
    console.log(`  Oversized 90000x90000 (>64 MP) page cleanly rejected -> HTTP ${hugeRes.status}`);

    // 5e: Lazy SharedArrayBuffer MEMFS font loading (Emmentaler mscore.ttf + FreeSerif R/B/I/BI + FreeSans)
    const allFontsMscx = origMscx
      .replace(/<musicalSymbolFont>MuseJazz<\/musicalSymbolFont>/g, '<musicalSymbolFont>Emmentaler</musicalSymbolFont>')
      .replace(/<musicalTextFont>MuseJazz Text<\/musicalTextFont>/g, '<musicalTextFont>MScore Text</musicalTextFont>')
      .replace(
        /<style>Title<\/style>(\s*)<text>[^<]+<\/text>/g,
        '<style>Title</style>$1<text><font face="FreeSerif"/>SerifReg <b>SerifBold</b> <i>SerifItal</i> <b><i>SerifBI</i></b> <font face="FreeSans"/>SansReg</text>'
      );
    const allFontsZip = buildZipStored(
      baseZipEntries.map((e) => (e.name === mscxEntry.name ? { name: e.name, data: Buffer.from(allFontsMscx, 'utf8') } : e))
    );
    for (let pass = 1; pass <= 2; pass++) {
      const fontRes = await httpRequest(
        {
          socketPath: SOCK_PATH,
          path: '/render?formats=png,pdf&dpi=100&grayscale=1',
          method: 'POST',
        },
        allFontsZip
      );
      assert.strictEqual(fontRes.status, 200, `Lazy font render pass ${pass} failed: ${fontRes.body}`);
      const fontFiles = parseTarViaPython(fontRes.body);
      const cPdf = fontFiles.find((f) => f.name === 'C.pdf');
      assert(cPdf, 'Missing C.pdf in lazy-font render');
      const bfJoined = (cPdf.base_fonts || []).join(',');
      if (pass === 1) {
        console.log(`  Lazy SharedArrayBuffer font PDF /BaseFont set: ${bfJoined}`);
      }
      for (const expectedFont of ['MScore', 'FreeSerif', 'FreeSerifBold', 'FreeSerifItalic', 'FreeSerifBoldItalic', 'FreeSans']) {
        assert(
          cPdf.base_fonts.some((bf) => bf.endsWith('+' + expectedFont) || bf === expectedFont),
          `Expected ${expectedFont} embedded in C.pdf (pass ${pass}), got: ${bfJoined}`
        );
      }
    }

    console.log('\n=== 6. Parallel 2-Worker Throughput & Live Worker Recycling Benchmark ===');
    const batchCount = 8;
    const batchT0 = process.hrtime.bigint();
    const batchPromises = Array.from({ length: batchCount }, (_, idx) =>
      httpRequest(
        {
          socketPath: SOCK_PATH,
          path: '/render?formats=png&dpi=144&grayscale=1',
          method: 'POST',
        },
        storedMsczBuf
      ).then((res) => {
        assert.strictEqual(res.status, 200, `Parallel job ${idx} failed: ${res.body}`);
        assert.strictEqual(res.headers['x-render-file-count'], String(expectedPngCount));
        return Number(res.headers['x-render-elapsed-ms']);
      })
    );
    const perJobMs = await Promise.all(batchPromises);
    const batchWallMs = Number(process.hrtime.bigint() - batchT0) / 1e6;
    const totalPages = batchCount * expectedPngCount;
    console.log(
      `  Rendered ${batchCount} multi-part scores (${totalPages} 144-DPI grayscale part PNGs) in ` +
      `${batchWallMs.toFixed(1)} ms wall-clock (${(batchWallMs / batchCount).toFixed(1)} ms/score, ` +
      `${(batchWallMs / totalPages).toFixed(1)} ms/page, min=${Math.min(...perJobMs).toFixed(1)} ms)`
    );

    await new Promise((r) => setTimeout(r, 350));
    const finalHealth = await waitForStatus(SOCK_PATH);
    console.log(
      `  Final /status: completed=${finalHealth.jobs_completed}, failed=${finalHealth.jobs_failed}, ` +
      `recycled=${finalHealth.workers_recycled}, idle=${finalHealth.workers_idle}/${finalHealth.workers_total}, ` +
      `heaps=${finalHealth.workers.map((w) => w.heap_mb + 'MB').join(', ')}`
    );
    assert(finalHealth.jobs_completed >= 10, `Expected >=10 completed jobs, got ${finalHealth.jobs_completed}`);
    assert(finalHealth.workers_recycled >= 1, 'Expected >=1 automatic worker recycle at --max-jobs-per-worker=5');
    assert.strictEqual(finalHealth.workers_idle, 2, 'Expected all 2 workers back to idle after recycling');

    console.log('\n=== 7. 25-Job Sequential Warm-Worker Memory Leak Regression Check (H-1) ===');
    const memDaemon = spawn(
      process.execPath,
      [
        DAEMON_BIN,
        '--engine', ENGINE_SPEC,
        '--unix-socket', MEM_SOCK_PATH,
        '--workers', '1',
        '--min-workers', '1',
        '--max-jobs-per-worker', '200',
      ],
      { stdio: ['ignore', 'pipe', 'pipe'] }
    );
    try {
      await waitForStatus(MEM_SOCK_PATH);
      let rssAt5 = 0;
      let rssAt25 = 0;
      let heapAt5 = 0;
      let heapAt25 = 0;
      for (let j = 1; j <= 25; j++) {
        const r = await httpRequest(
          {
            socketPath: MEM_SOCK_PATH,
            path: '/render?formats=png,pdf&dpi=100&grayscale=1',
            method: 'POST',
          },
          storedMsczBuf
        );
        assert.strictEqual(r.status, 200, `Sequential memory check job ${j} failed`);
        if (j === 5 || j === 25) {
          const h = await waitForStatus(MEM_SOCK_PATH);
          const rss = readProcessRssMb(memDaemon.pid);
          if (j === 5) {
            rssAt5 = rss;
            heapAt5 = h.workers[0].heap_mb;
          } else {
            rssAt25 = rss;
            heapAt25 = h.workers[0].heap_mb;
          }
        }
      }
      const rssDelta = rssAt25 - rssAt5;
      const heapDelta = heapAt25 - heapAt5;
      console.log(
        `  1-worker no-recycle profile: job 5 -> job 25 (20 full 7-part PNG+PDF scores): ` +
        `Wasm heap ${heapAt5.toFixed(1)} MB -> ${heapAt25.toFixed(1)} MB (delta=${heapDelta >= 0 ? '+' : ''}${heapDelta.toFixed(1)} MB), ` +
        `VmRSS ${rssAt5.toFixed(1)} MB -> ${rssAt25.toFixed(1)} MB (delta=${rssDelta >= 0 ? '+' : ''}${rssDelta.toFixed(1)} MB)`
      );
      assert(
        heapDelta <= 4 && rssDelta <= 40,
        `Unexpected C++ memory growth over 20 warm jobs: heapDelta=${heapDelta.toFixed(1)} MB, rssDelta=${rssDelta.toFixed(1)} MB`
      );
    } finally {
      memDaemon.kill('SIGTERM');
    }

    console.log('\n=== 8. Scale-to-Zero Lifecycle & Small-Linode RAM Profile (0 -> 1 -> 2 -> 0 Workers) ===');
    const zeroDaemon = spawn(
      process.execPath,
      [
        DAEMON_BIN,
        '--engine', ENGINE_SPEC,
        '--unix-socket', ZERO_SOCK_PATH,
        '--workers', '2',
        '--min-workers', '0',
        '--idle-timeout-s', '0.8',
      ],
      { stdio: ['ignore', 'pipe', 'pipe'] }
    );
    try {
      const hCold = await waitForStatus(ZERO_SOCK_PATH, 10000, 0);
      const rssCold = readProcessRssMb(zeroDaemon.pid);
      console.log(
        `  Cold scale-to-zero boot: workers=${hCold.workers_total}, scaled_to_zero=${hCold.scaled_to_zero}, ` +
        `isolation=${hCold.isolation}, treeVmRSS=${rssCold.toFixed(1)} MB`
      );
      assert.strictEqual(hCold.workers_total, 0, 'Expected 0 workers on cold scale-to-zero startup');
      assert.strictEqual(hCold.scaled_to_zero, true);
      assert(rssCold < 80, `Expected cold 0-worker tree VmRSS < 80 MB, got ${rssCold.toFixed(1)} MB`);

      // Single request should wake ONLY 1 worker (not 2) and render all 6 lazy/shared fonts cleanly
      const wakeT0 = process.hrtime.bigint();
      const wakeRes = await httpRequest(
        {
          socketPath: ZERO_SOCK_PATH,
          path: '/render?formats=png,pdf&dpi=144&grayscale=1',
          method: 'POST',
        },
        allFontsZip
      );
      const wakeMs = Number(process.hrtime.bigint() - wakeT0) / 1e6;
      assert.strictEqual(wakeRes.status, 200, `Wake-from-zero render failed: ${wakeRes.body}`);
      const h1 = await waitForStatus(ZERO_SOCK_PATH, 5000, 0);
      const rss1 = readProcessRssMb(zeroDaemon.pid);
      console.log(
        `  1-request wake-up (${wakeMs.toFixed(1)} ms): workers=${h1.workers_total}/${h1.max_workers}, ` +
        `worker_heap=${h1.workers[0].heap_mb} MB, treeVmRSS=${rss1.toFixed(1)} MB`
      );
      assert.strictEqual(h1.workers_total, 1, 'Single request should scale up to 1 worker, not max_workers=2');
      assert(h1.workers[0].heap_mb <= 96, `Expected 144-DPI worker Wasm heap <= 96 MB, got ${h1.workers[0].heap_mb} MB`);

      // Two concurrent requests should scale up to 2 workers
      await Promise.all([
        httpRequest({ socketPath: ZERO_SOCK_PATH, path: '/render?formats=png&dpi=144&grayscale=1', method: 'POST' }, storedMsczBuf),
        httpRequest({ socketPath: ZERO_SOCK_PATH, path: '/render?formats=png&dpi=144&grayscale=1', method: 'POST' }, storedMsczBuf),
      ]);
      const h2 = await waitForStatus(ZERO_SOCK_PATH, 5000, 0);
      const rss2 = readProcessRssMb(zeroDaemon.pid);
      console.log(`  2-request burst: workers=${h2.workers_total}/${h2.max_workers}, treeVmRSS=${rss2.toFixed(1)} MB`);
      assert.strictEqual(h2.workers_total, 2, 'Concurrent burst should scale up to 2 workers');

      // Wait past idle-timeout-s (0.8s) and verify 100% OS-level worker memory reclamation!
      await new Promise((r) => setTimeout(r, 1500));
      const hEvicted = await waitForStatus(ZERO_SOCK_PATH, 5000, 0);
      const rssEvicted = readProcessRssMb(zeroDaemon.pid);
      console.log(
        `  Post-idle eviction: workers=${hEvicted.workers_total}, scaled_to_zero=${hEvicted.scaled_to_zero}, ` +
        `evicted_idle=${hEvicted.workers_evicted_idle}, treeVmRSS=${rssEvicted.toFixed(1)} MB`
      );
      assert.strictEqual(hEvicted.workers_total, 0, 'Expected idle workers evicted back to 0');
      assert.strictEqual(hEvicted.scaled_to_zero, true);
      assert(hEvicted.workers_evicted_idle >= 2, 'Expected >=2 idle worker evictions');
      assert(
        rssEvicted < 80,
        `Expected post-eviction tree VmRSS < 80 MB (100% worker RAM reclaimed by Linux kernel), got ${rssEvicted.toFixed(1)} MB`
      );

      // Verify clean re-wake after full worker eviction
      const rewakeRes = await httpRequest(
        {
          socketPath: ZERO_SOCK_PATH,
          path: '/render?formats=pdf&grayscale=1',
          method: 'POST',
        },
        allFontsZip
      );
      assert.strictEqual(rewakeRes.status, 200, 'Re-wake render after worker eviction failed');
      console.log('  Re-wake render after full OS worker eviction succeeded (HTTP 200).');
    } finally {
      zeroDaemon.kill('SIGTERM');
    }

    console.log('\nPASS: All mscore-daemon stream-only, adversarial, memory, and throughput checks succeeded.');
  } catch (err) {
    console.error('\nDaemon logs:\n' + daemonLogs);
    throw err;
  } finally {
    daemonProc.kill('SIGTERM');
    fs.rmSync(TEST_ROOT, { recursive: true, force: true });
  }
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
