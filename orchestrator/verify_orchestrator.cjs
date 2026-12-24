#!/usr/bin/env node
// SPDX-License-Identifier: MIT
// End-to-end verification suite for the MIT multi-version MuseScore Wasm orchestrator.
'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const { spawn } = require('node:child_process');

const ORCHESTRATOR = path.join(__dirname, 'mscore-daemon');
const SOCK = `/tmp/mscore-orchestrator-verify-${process.pid}.sock`;
const SCORE_MS3 = path.resolve(__dirname, '../test-fixtures/MuseScore_3.6.2.mscz');
const SCORE_MS4 = path.resolve(__dirname, '../test-fixtures/MuseScore_4.5.2.mscz');

function compareSemver(a, b) {
  const pa = String(a).split('.').map(Number);
  const pb = String(b).split('.').map(Number);
  for (let i = 0; i < Math.max(pa.length, pb.length); i++) {
    const diff = (pa[i] || 0) - (pb[i] || 0);
    if (diff !== 0) return diff;
  }
  return 0;
}

function resolveConfigPath(argv) {
  let cfgPath = null;
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--config' && argv[i + 1]) {
      cfgPath = path.resolve(argv[++i]);
    } else if (argv[i] === '-h' || argv[i] === '--help') {
      console.log('Usage: node verify_orchestrator.cjs [--config /path/to/engines.json]');
      process.exit(0);
    } else if (!argv[i].startsWith('-')) {
      cfgPath = path.resolve(argv[i]);
    }
  }
  if (cfgPath) {
    const manifest = JSON.parse(fs.readFileSync(cfgPath, 'utf8'));
    return { configPath: cfgPath, manifest, tempConfig: false };
  }

  const versionsDir = path.resolve(__dirname, '../versions');
  const engines = {};
  const found = [];
  for (const entry of fs.readdirSync(versionsDir, { withFileTypes: true })) {
    if (!entry.isDirectory()) continue;
    const vj = path.join(versionsDir, entry.name, 'version.json');
    if (!fs.existsSync(vj)) continue;
    const meta = JSON.parse(fs.readFileSync(vj, 'utf8'));
    const cliSub = (meta.outputs && meta.outputs.cli) || 'out-cli';
    engines[meta.version] = { dir: path.resolve(__dirname, `../build/${meta.version}/${cliSub}`) };
    found.push(meta.version);
  }
  found.sort(compareSemver);
  assert.ok(found.length > 0, 'No versions found under versions/*/version.json');

  const manifest = {
    default_engine: found[found.length - 1],
    engines,
  };
  const tmpCfg = `/tmp/mscore-orchestrator-verify-${process.pid}.json`;
  fs.writeFileSync(tmpCfg, JSON.stringify(manifest, null, 2) + '\n');
  return { configPath: tmpCfg, manifest, tempConfig: true };
}

function httpReq(socketPath, method, reqPath, bodyBuf = null, extraHeaders = {}) {
  return new Promise((resolve, reject) => {
    const headers = { ...extraHeaders };
    if (bodyBuf) headers['Content-Length'] = bodyBuf.byteLength;
    const req = http.request({ socketPath, method, path: reqPath, headers }, (res) => {
      const chunks = [];
      res.on('data', (c) => chunks.push(c));
      res.on('end', () => resolve({ status: res.statusCode, headers: res.headers, body: Buffer.concat(chunks) }));
    });
    req.on('error', reject);
    if (bodyBuf) req.write(bodyBuf);
    req.end();
  });
}

function parseTar(buf) {
  const entries = [];
  let off = 0;
  let paxPath = null;
  while (off + 512 <= buf.length) {
    const hdr = buf.subarray(off, off + 512);
    if (hdr.every((b) => b === 0)) break;
    const rawName = hdr.subarray(0, 100).toString('utf8').replace(/\0.*$/, '');
    const size = parseInt(hdr.subarray(124, 136).toString('ascii').replace(/\0.*$/, '').trim() || '0', 8);
    const typeFlag = String.fromCharCode(hdr[156]);
    off += 512;
    const data = buf.subarray(off, off + size);
    off += (size + 511) & ~511;
    if (typeFlag === 'x') {
      const m = data.toString('utf8').match(/\d+ path=(.*)\n/);
      if (m) paxPath = m[1];
      continue;
    }
    entries.push({ name: paxPath || rawName, data });
    paxPath = null;
  }
  return entries;
}

function readPssKb(pid) {
  try {
    const txt = fs.readFileSync(`/proc/${pid}/smaps_rollup`, 'utf8');
    const m = txt.match(/^Pss:\s+(\d+)\s+kB/m);
    return m ? Number(m[1]) : null;
  } catch (_) {
    return null;
  }
}

async function waitForHealth(sock, timeoutMs = 10000) {
  const end = Date.now() + timeoutMs;
  while (Date.now() < end) {
    try {
      const r = await httpReq(sock, 'GET', '/status');
      if (r.status === 200) return JSON.parse(r.body.toString('utf8'));
    } catch (_) {}
    await new Promise((r) => setTimeout(r, 100));
  }
  throw new Error('Orchestrator did not become healthy');
}

(async () => {
  const { configPath, manifest, tempConfig } = resolveConfigPath(process.argv.slice(2));
  const engineList = Object.keys(manifest.engines || {}).sort(compareSemver);
  assert.ok(engineList.length > 0, 'Config must define at least one engine');
  const expectedDefault = manifest.default_engine || engineList[0];

  const daemon = spawn(process.execPath, [
    ORCHESTRATOR,
    '--unix-socket', SOCK,
    '--config', configPath,
    '--workers', '1',
    '--min-workers', '0',
    '--idle-timeout-s', '4',
  ], { stdio: ['ignore', 'pipe', 'pipe'] });

  let stderrBuf = '';
  daemon.stdout.on('data', () => {});
  daemon.stderr.on('data', (c) => { stderrBuf += c.toString('utf8'); });

  try {
    // 1. Scale-to-zero startup & /engines registry
    const h0 = await waitForHealth(SOCK);
    assert.equal(h0.ok, true);
    assert.equal(h0.scaled_to_zero, true);
    assert.equal(h0.workers_total, 0);
    assert.equal(h0.default_engine, expectedDefault);

    const engResp = await httpReq(SOCK, 'GET', '/engines');
    assert.equal(engResp.status, 200);
    const engData = JSON.parse(engResp.body.toString('utf8'));
    assert.deepEqual(Object.keys(engData.engines).sort(compareSemver), engineList);
    const idlePssMb = (readPssKb(daemon.pid) || 0) / 1024;
    console.log(`[PASS] Scale-to-zero startup: engines=[${engineList.join(', ')}], default=${expectedDefault}, idle coordinator Pss=${idlePssMb.toFixed(1)} MB`);

    const ms3Buf = fs.readFileSync(SCORE_MS3);
    const ms4Buf = fs.readFileSync(SCORE_MS4);
    const ms3Engines = engineList.filter((v) => v.startsWith('3.'));
    const ms4Engines = engineList.filter((v) => v.startsWith('4.'));
    const lastMs4 = ms4Engines[ms4Engines.length - 1] || null;
    let jobsRun = 0;

    // 2. Render against every configured engine, rotating query/path/header routing styles
    for (let i = 0; i < engineList.length; i++) {
      const ver = engineList[i];
      const isMs3 = ver.startsWith('3.');
      const buf = isMs3 ? ms3Buf : ms4Buf;
      const scope = (ver === lastMs4) ? 'parts' : 'full';
      const formats = isMs3 ? 'png,pdf' : 'png,pdf,metajson';
      const query = `formats=${formats}&dpi=144&grayscale=1&scope=${scope}`;

      let reqPath = `/render?engine=${encodeURIComponent(ver)}&${query}`;
      let extraHeaders = {};
      if (i % 3 === 1) {
        reqPath = `/render/${encodeURIComponent(ver)}?${query}`;
      } else if (i % 3 === 2) {
        reqPath = `/render?${query}`;
        extraHeaders = { 'X-Render-Engine': ver };
      }

      const r = await httpReq(SOCK, 'POST', reqPath, buf, extraHeaders);
      assert.equal(r.status, 200, `${ver} render failed: ${r.body.toString('utf8').slice(0, 300)}`);
      assert.equal(r.headers['x-render-engine'], ver);
      const entries = parseTar(r.body);
      const pngs = entries.filter((e) => e.name.endsWith('.png'));
      const pdfs = entries.filter((e) => e.name.endsWith('.pdf'));
      if (scope === 'parts') {
        assert.equal(pdfs.length, 8, `Expected 8 part PDFs from ${ver}, got ${pdfs.length}`);
        assert.ok(pngs.length >= 8, `Expected >=8 part PNGs from ${ver}, got ${pngs.length}`);
      } else {
        assert.ok(pngs.length >= 1 && pdfs.length === 1, `Expected >=1 PNG and 1 PDF from ${ver}`);
      }
      assert.equal(pngs[0].data[25], 0, `${ver} PNG expected color_type=0`);
      assert.equal(pdfs[0].data.subarray(0, 5).toString('ascii'), '%PDF-');
      jobsRun++;

      let lruNote = '';
      if (i === 1) {
        const hAfter = JSON.parse((await httpReq(SOCK, 'GET', '/status')).body.toString('utf8'));
        assert.equal(hAfter.workers_total, 1, 'Global --workers 1 cap must be respected');
        assert.ok(hAfter.workers_evicted_lru >= 1, 'Expected LRU eviction of previous idle worker');
        lruNote = `, lru_evicted=${hAfter.workers_evicted_lru}`;
      }
      console.log(`[PASS] ${ver} (${scope}): ${pngs.length} PNG(ct=0), ${pdfs.length} PDF${lruNote} (${r.headers['x-render-elapsed-ms']} ms)`);
    }

    // 3. Auto-detection routing (?engine=auto) for available 3.x and 4.x engines
    if (ms3Engines.length > 0) {
      const rAuto3 = await httpReq(SOCK, 'POST', '/render?engine=auto&formats=png&dpi=144&grayscale=1&scope=full', ms3Buf);
      assert.equal(rAuto3.status, 200, `engine=auto (3.x) failed: ${rAuto3.body.toString('utf8').slice(0, 300)}`);
      assert.ok(ms3Engines.includes(rAuto3.headers['x-render-engine']), `Expected 3.x engine, got ${rAuto3.headers['x-render-engine']}`);
      assert.ok(rAuto3.headers['x-render-detected-version'], 'Expected X-Render-Detected-Version header');
      jobsRun++;
      console.log(`[PASS] engine=auto (MS3): detected=${rAuto3.headers['x-render-detected-version']} -> routed to ${rAuto3.headers['x-render-engine']}`);
    }

    if (ms4Engines.length > 0) {
      const rAuto4 = await httpReq(SOCK, 'POST', '/render?engine=auto&formats=png&dpi=144&grayscale=1&scope=full', ms4Buf);
      assert.equal(rAuto4.status, 200, `engine=auto (4.x) failed: ${rAuto4.body.toString('utf8').slice(0, 300)}`);
      assert.ok(ms4Engines.includes(rAuto4.headers['x-render-engine']), `Expected 4.x engine, got ${rAuto4.headers['x-render-engine']}`);
      assert.ok(rAuto4.headers['x-render-detected-version'], 'Expected X-Render-Detected-Version header');
      jobsRun++;
      console.log(`[PASS] engine=auto (MS4): detected=${rAuto4.headers['x-render-detected-version']} -> routed to ${rAuto4.headers['x-render-engine']}`);
    }

    // 4. Unknown engine & out_dir rejected cleanly
    const rUnk = await httpReq(SOCK, 'POST', '/render?engine=9.9.9', ms4Buf);
    assert.equal(rUnk.status, 400);
    const rDisk = await httpReq(SOCK, 'POST', '/render?out_dir=/tmp/nope', ms4Buf);
    assert.equal(rDisk.status, 400);
    console.log(`[PASS] Rejected unknown engine (400) and out_dir (400)`);

    // 5. Scale-to-zero idle eviction
    await new Promise((r) => setTimeout(r, 5200));
    const hIdle = JSON.parse((await httpReq(SOCK, 'GET', '/status')).body.toString('utf8'));
    assert.equal(hIdle.scaled_to_zero, true, `Expected scaled_to_zero=true, got ${JSON.stringify(hIdle)}`);
    assert.equal(hIdle.workers_total, 0);
    assert.ok(hIdle.workers_evicted_idle >= 1);
    assert.equal(hIdle.jobs_completed, jobsRun);
    console.log(`[PASS] Idle scale-to-zero eviction: evicted_idle=${hIdle.workers_evicted_idle}, evicted_lru=${hIdle.workers_evicted_lru}, total_jobs=${hIdle.jobs_completed}`);

    console.log('ALL MULTI-VERSION ORCHESTRATOR CHECKS PASSED!');
  } finally {
    daemon.kill('SIGTERM');
    await new Promise((r) => daemon.once('exit', r));
    if (fs.existsSync(SOCK)) {
      try { fs.unlinkSync(SOCK); } catch (_) {}
    }
    if (tempConfig && fs.existsSync(configPath)) {
      try { fs.unlinkSync(configPath); } catch (_) {}
    }
    if (stderrBuf.trim()) {
      process.stderr.write(`[orchestrator stderr]\n${stderrBuf}\n`);
    }
  }
})().catch((err) => {
  console.error('ORCHESTRATOR VERIFY FAILED:', err);
  process.exit(1);
});
