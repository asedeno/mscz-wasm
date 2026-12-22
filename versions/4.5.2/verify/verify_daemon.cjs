#!/usr/bin/env node
// SPDX-License-Identifier: MIT
// Comprehensive verification suite for MuseScore Studio 4.5.2 Wasm Render Daemon.
'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const { spawn } = require('node:child_process');

const DIST = process.env.MSCORE_CLI_DIST || path.resolve(__dirname, '../../../build/4.5.2/out-cli');
const SOCK = `/tmp/mscore-4.5.2-verify-${process.pid}.sock`;
const DEFAULT_FIXTURE = path.resolve(__dirname, '../../../test-fixtures/MuseScore_4.5.2.mscz');
const SCORE_1 = process.env.TEST_SCORE_1 || DEFAULT_FIXTURE;
const SCORE_2 = process.env.TEST_SCORE_2 || DEFAULT_FIXTURE;

function httpReq(socketPath, method, reqPath, bodyBuf = null) {
  return new Promise((resolve, reject) => {
    const headers = {};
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
      const text = data.toString('utf8');
      const m = text.match(/\d+ path=(.*)\n/);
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

async function waitForDaemon(sock, timeoutMs = 10000) {
  const end = Date.now() + timeoutMs;
  while (Date.now() < end) {
    try {
      const r = await httpReq(sock, 'GET', '/status');
      if (r.status === 200) return JSON.parse(r.body.toString('utf8'));
    } catch (_) {}
    await new Promise((r) => setTimeout(r, 100));
  }
  throw new Error('Daemon did not become healthy');
}

(async () => {
  const daemon = spawn(process.execPath, [
    path.resolve(__dirname, '../../../orchestrator/mscore-daemon'),
    '--engine', `4.5.2=${DIST}`,
    '--unix-socket', SOCK,
    '--workers', '1',
    '--min-workers', '0',
    '--idle-timeout-s', '4',
  ], { stdio: ['ignore', 'pipe', 'pipe'] });

  daemon.stdout.on('data', () => {});
  daemon.stderr.on('data', () => {});

  try {
    // 1. Scale-to-zero idle status & PSS
    const h0 = await waitForDaemon(SOCK);
    assert.equal(h0.ok, true);
    assert.equal(h0.default_engine, '4.5.2');
    assert.equal(h0.engines['4.5.2'].version, '4.5.2');
    assert.equal(h0.scaled_to_zero, true);
    assert.equal(h0.workers_total, 0);
    const idlePssMb = (readPssKb(daemon.pid) || 0) / 1024;
    console.log(`[PASS] Scale-to-zero startup: version=${h0.default_engine}, idle coordinator Pss=${idlePssMb.toFixed(1)} MB`);

    // 2. Render multi-part score (parts, 144 DPI, grayscale=1, opaque, png+pdf+svg+metajson)
    const score1Buf = fs.readFileSync(SCORE_1);
    const r1 = await httpReq(SOCK, 'POST', '/render?formats=png,pdf,svg,metajson&dpi=144&grayscale=1&transparent=0&scope=parts', score1Buf);
    assert.equal(r1.status, 200, `Render failed: ${r1.body.toString('utf8').slice(0, 300)}`);
    const entries1 = parseTar(r1.body);
    const pngs1 = entries1.filter((e) => e.name.endsWith('.png'));
    const pdfs1 = entries1.filter((e) => e.name.endsWith('.pdf'));
    const svgs1 = entries1.filter((e) => e.name.endsWith('.svg'));
    const metas1 = entries1.filter((e) => e.name === 'meta.json');
    assert.ok(pngs1.length >= 8, `Expected >=8 part PNGs, got ${pngs1.length}`);
    assert.equal(pdfs1.length, 8, `Expected 8 part PDFs, got ${pdfs1.length}`);
    assert.equal(svgs1.length, pngs1.length, `Expected SVG count == PNG count`);
    assert.equal(metas1.length, 1, 'Expected meta.json');
    assert.equal(pngs1[0].data[25], 0, 'Expected PNG color_type=0 (8-bit grayscale)');
    assert.equal(pdfs1[0].data.subarray(0, 5).toString('ascii'), '%PDF-');
    const metaObj = JSON.parse(metas1[0].data.toString('utf8'));
    assert.equal(typeof metaObj.title, 'string', 'Expected meta.json title string');
    console.log(`[PASS] Multi-format parts render: ${pngs1.length} PNG(ct=0), ${pdfs1.length} PDF, ${svgs1.length} SVG, meta.json (${r1.headers['x-render-elapsed-ms']} ms)`);

    // 3. Transparent grayscale PNG (color_type=3 indexed black-ink alpha ramp)
    const r2 = await httpReq(SOCK, 'POST', '/render?formats=png&dpi=144&grayscale=1&transparent=1&scope=full', score1Buf);
    assert.equal(r2.status, 200);
    const entries2 = parseTar(r2.body);
    assert.ok(entries2.length >= 1);
    const ctTrans = entries2[0].data[25];
    assert.ok(ctTrans === 3 || ctTrans === 4, `Expected transparent grayscale color_type 3 or 4, got ${ctTrans}`);
    console.log(`[PASS] Transparent grayscale PNG: ${entries2.length} full-score pages, color_type=${ctTrans}`);

    // 4. Reject invalid/corrupt .mscz cleanly without crashing worker
    const rBad = await httpReq(SOCK, 'POST', '/render?formats=png&dpi=144', Buffer.from('not a zip file'));
    assert.equal(rBad.status, 422);
    console.log(`[PASS] Corrupt input rejected cleanly with HTTP ${rBad.status}`);

    // 5. Reject out_dir disk write attempt
    const rOutDir = await httpReq(SOCK, 'POST', '/render?out_dir=/tmp/evil', score1Buf);
    assert.equal(rOutDir.status, 400);
    console.log(`[PASS] out_dir rejected cleanly with HTTP ${rOutDir.status}`);

    // 6. Memory soak: 12 consecutive 144-DPI 8-part PNG+PDF renders on the same worker
    const score2Buf = fs.readFileSync(SCORE_2);
    const heaps = [];
    for (let i = 0; i < 12; i++) {
      const buf = (i % 2 === 0) ? score2Buf : score1Buf;
      const r = await httpReq(SOCK, 'POST', '/render?formats=png,pdf&dpi=144&grayscale=1&scope=parts', buf);
      assert.equal(r.status, 200, `Soak iter ${i} failed`);
      const h = JSON.parse((await httpReq(SOCK, 'GET', '/status')).body.toString('utf8'));
      heaps.push(h.workers[0] ? h.workers[0].heap_mb : -1);
    }
    const deltaHeap = heaps[heaps.length - 1] - heaps[2];
    console.log(`[PASS] 12-job heap soak (MiB): [${heaps.join(', ')}] (delta iter 2..11 = ${deltaHeap.toFixed(1)} MiB)`);
    assert.ok(deltaHeap <= 2.0, `Heap grew by ${deltaHeap.toFixed(1)} MiB across soak!`);

    // 7. Scale-to-zero idle eviction check
    await new Promise((r) => setTimeout(r, 5200));
    const hIdle = JSON.parse((await httpReq(SOCK, 'GET', '/status')).body.toString('utf8'));
    assert.equal(hIdle.scaled_to_zero, true, `Expected scaled_to_zero=true, got ${JSON.stringify(hIdle)}`);
    assert.ok(hIdle.workers_evicted_idle >= 1);
    const postIdlePssMb = (readPssKb(daemon.pid) || 0) / 1024;
    console.log(`[PASS] Idle scale-to-zero eviction: evicted=${hIdle.workers_evicted_idle}, post-evict coordinator Pss=${postIdlePssMb.toFixed(1)} MB`);

    console.log('ALL DAEMON CHECKS PASSED!');
  } finally {
    daemon.kill('SIGTERM');
    await new Promise((r) => daemon.once('exit', r));
    if (fs.existsSync(SOCK)) {
      try { fs.unlinkSync(SOCK); } catch (_) {}
    }
  }
})().catch((err) => {
  console.error('DAEMON VERIFY FAILED:', err);
  process.exit(1);
});
