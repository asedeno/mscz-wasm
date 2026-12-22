#!/usr/bin/env node
// SPDX-License-Identifier: MIT
// End-to-end verification suite for the MIT multi-version MuseScore Wasm orchestrator
// across 3.6.2 (GPL-2.0-only), 4.5.2 (GPL-3.0-only), and 4.7.8 (GPL-3.0-only).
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
  if (cfgPath) return { configPath: cfgPath, tempConfig: false };

  const tmpCfg = `/tmp/mscore-orchestrator-verify-${process.pid}.json`;
  const manifest = {
    default_engine: '4.7.8',
    engines: {
      '3.6.2': { dir: path.resolve(__dirname, '../build/3.6.2/out') },
      '4.5.2': { dir: path.resolve(__dirname, '../build/4.5.2/out-cli') },
      '4.7.8': { dir: path.resolve(__dirname, '../build/4.7.8/out-cli') },
    },
  };
  fs.writeFileSync(tmpCfg, JSON.stringify(manifest, null, 2) + '\n');
  return { configPath: tmpCfg, tempConfig: true };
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
  const { configPath, tempConfig } = resolveConfigPath(process.argv.slice(2));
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
    assert.equal(h0.default_engine, '4.7.8');

    const engResp = await httpReq(SOCK, 'GET', '/engines');
    assert.equal(engResp.status, 200);
    const engData = JSON.parse(engResp.body.toString('utf8'));
    assert.deepEqual(Object.keys(engData.engines).sort(), ['3.6.2', '4.5.2', '4.7.8']);
    const idlePssMb = (readPssKb(daemon.pid) || 0) / 1024;
    console.log(`[PASS] Scale-to-zero startup: engines=[3.6.2, 4.5.2, 4.7.8], idle coordinator Pss=${idlePssMb.toFixed(1)} MB`);

    const ms3Buf = fs.readFileSync(SCORE_MS3);
    const ms4Buf = fs.readFileSync(SCORE_MS4);

    // 2. Render MS3 score via 3.6.2 (GPL-2.0-only) using query param ?engine=3.6.2
    const r362 = await httpReq(SOCK, 'POST', '/render?engine=3.6.2&formats=png,pdf&dpi=144&grayscale=1&scope=full', ms3Buf);
    assert.equal(r362.status, 200, `3.6.2 render failed: ${r362.body.toString('utf8').slice(0, 300)}`);
    assert.equal(r362.headers['x-render-engine'], '3.6.2');
    const e362 = parseTar(r362.body);
    const png362 = e362.filter((e) => e.name.endsWith('.png'));
    const pdf362 = e362.filter((e) => e.name.endsWith('.pdf'));
    assert.ok(png362.length >= 1 && pdf362.length === 1);
    assert.equal(png362[0].data[25], 0, '3.6.2 PNG expected color_type=0');
    assert.equal(pdf362[0].data.subarray(0, 5).toString('ascii'), '%PDF-');
    console.log(`[PASS] 3.6.2 (GPL-2.0-only): ${png362.length} PNG(ct=0), ${pdf362.length} PDF (${r362.headers['x-render-elapsed-ms']} ms)`);

    // 3. Render MS4 score via 4.5.2 (GPL-3.0-only) using path /render/4.5.2 -> triggers LRU eviction of 3.6.2 worker!
    const r452 = await httpReq(SOCK, 'POST', '/render/4.5.2?formats=png,pdf,metajson&dpi=144&grayscale=1&scope=full', ms4Buf);
    assert.equal(r452.status, 200, `4.5.2 render failed: ${r452.body.toString('utf8').slice(0, 300)}`);
    assert.equal(r452.headers['x-render-engine'], '4.5.2');
    const e452 = parseTar(r452.body);
    const png452 = e452.filter((e) => e.name.endsWith('.png'));
    const pdf452 = e452.filter((e) => e.name.endsWith('.pdf'));
    assert.ok(png452.length >= 1 && pdf452.length === 1);
    assert.equal(png452[0].data[25], 0, '4.5.2 PNG expected color_type=0');
    const hAfter452 = JSON.parse((await httpReq(SOCK, 'GET', '/status')).body.toString('utf8'));
    assert.equal(hAfter452.workers_total, 1, 'Global --workers 1 cap must be respected');
    assert.ok(hAfter452.workers_evicted_lru >= 1, 'Expected LRU eviction of idle 3.6.2 worker');
    console.log(`[PASS] 4.5.2 (GPL-3.0-only): ${png452.length} PNG(ct=0), ${pdf452.length} PDF, lru_evicted=${hAfter452.workers_evicted_lru} (${r452.headers['x-render-elapsed-ms']} ms)`);

    // 4. Render MS4 score via 4.7.8 (GPL-3.0-only) using X-Render-Engine header -> triggers LRU eviction of 4.5.2 worker!
    const r478 = await httpReq(SOCK, 'POST', '/render?formats=png,pdf,metajson&dpi=144&grayscale=1&scope=parts', ms4Buf, { 'X-Render-Engine': '4.7.8' });
    assert.equal(r478.status, 200, `4.7.8 render failed: ${r478.body.toString('utf8').slice(0, 300)}`);
    assert.equal(r478.headers['x-render-engine'], '4.7.8');
    const e478 = parseTar(r478.body);
    const png478 = e478.filter((e) => e.name.endsWith('.png'));
    const pdf478 = e478.filter((e) => e.name.endsWith('.pdf'));
    assert.equal(pdf478.length, 8, `Expected 8 part PDFs from 4.7.8, got ${pdf478.length}`);
    assert.ok(png478.length >= 8, `Expected >=8 part PNGs from 4.7.8, got ${png478.length}`);
    assert.equal(png478[0].data[25], 0, '4.7.8 PNG expected color_type=0');
    console.log(`[PASS] 4.7.8 (GPL-3.0-only): ${png478.length} part PNG(ct=0), ${pdf478.length} part PDF (${r478.headers['x-render-elapsed-ms']} ms)`);

    // 5. Auto-detection routing (?engine=auto) for both 3.x and 4.x scores
    const rAuto3 = await httpReq(SOCK, 'POST', '/render?engine=auto&formats=png&dpi=144&grayscale=1&scope=full', ms3Buf);
    assert.equal(rAuto3.status, 200, `engine=auto (3.x) failed: ${rAuto3.body.toString('utf8').slice(0, 300)}`);
    assert.equal(rAuto3.headers['x-render-engine'], '3.6.2');
    assert.ok(rAuto3.headers['x-render-detected-version'], 'Expected X-Render-Detected-Version header');
    console.log(`[PASS] engine=auto (MS3): detected=${rAuto3.headers['x-render-detected-version']} -> routed to ${rAuto3.headers['x-render-engine']}`);

    const rAuto4 = await httpReq(SOCK, 'POST', '/render?engine=auto&formats=png&dpi=144&grayscale=1&scope=full', ms4Buf);
    assert.equal(rAuto4.status, 200, `engine=auto (4.x) failed: ${rAuto4.body.toString('utf8').slice(0, 300)}`);
    assert.ok(rAuto4.headers['x-render-engine'].startsWith('4.'), `Expected 4.x engine, got ${rAuto4.headers['x-render-engine']}`);
    assert.ok(rAuto4.headers['x-render-detected-version'], 'Expected X-Render-Detected-Version header');
    console.log(`[PASS] engine=auto (MS4): detected=${rAuto4.headers['x-render-detected-version']} -> routed to ${rAuto4.headers['x-render-engine']}`);

    // 6. Unknown engine & out_dir rejected cleanly
    const rUnk = await httpReq(SOCK, 'POST', '/render?engine=9.9.9', ms4Buf);
    assert.equal(rUnk.status, 400);
    const rDisk = await httpReq(SOCK, 'POST', '/render?out_dir=/tmp/nope', ms4Buf);
    assert.equal(rDisk.status, 400);
    console.log(`[PASS] Rejected unknown engine (400) and out_dir (400)`);

    // 7. Scale-to-zero idle eviction
    await new Promise((r) => setTimeout(r, 5200));
    const hIdle = JSON.parse((await httpReq(SOCK, 'GET', '/status')).body.toString('utf8'));
    assert.equal(hIdle.scaled_to_zero, true, `Expected scaled_to_zero=true, got ${JSON.stringify(hIdle)}`);
    assert.equal(hIdle.workers_total, 0);
    assert.ok(hIdle.workers_evicted_idle >= 1);
    assert.equal(hIdle.jobs_completed, 5);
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
