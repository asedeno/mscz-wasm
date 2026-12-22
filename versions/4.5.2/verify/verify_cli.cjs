#!/usr/bin/env node
// SPDX-License-Identifier: MIT
// CLI verification harness for MuseScore Studio 4.5.2 headless WebAssembly CLI.
'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { execFileSync } = require('node:child_process');

const DIST = process.env.MSCORE_CLI_DIST || path.resolve(__dirname, '../../../build/4.5.2/out-cli');
const CLI = path.join(DIST, 'mscore-cli');
const TEST_SCORE = process.env.TEST_SCORE || path.resolve(__dirname, '../../../test-fixtures/MuseScore_4.5.2.mscz');

function runCli(args, cwd) {
  return execFileSync(CLI, args, { cwd, encoding: 'utf8', maxBuffer: 16 * 1024 * 1024 });
}

const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ms452-cli-verify-'));
try {
  // 1. Version banner
  const ver = runCli(['--version'], tmpDir).trim();
  assert.match(ver, /4\.5\.2/, `Expected 4.5.2 in --version, got: ${ver}`);
  console.log(`[PASS] --version: ${ver}`);

  // 2. Single-score 8-bit grayscale PNG export
  const outPng = path.join(tmpDir, 'score.png');
  runCli(['--grayscale', '-r', '144', '-o', outPng, TEST_SCORE], tmpDir);
  const pngFiles = fs.readdirSync(tmpDir).filter((f) => f.startsWith('score-') && f.endsWith('.png')).sort();
  assert.ok(pngFiles.length >= 1, 'Expected at least 1 rendered PNG page');
  const firstPng = fs.readFileSync(path.join(tmpDir, pngFiles[0]));
  assert.equal(firstPng.subarray(0, 8).toString('hex'), '89504e470d0a1a0a', 'Invalid PNG signature');
  assert.equal(firstPng[25], 0, `Expected color_type=0 (8-bit grayscale), got ${firstPng[25]}`);
  console.log(`[PASS] Grayscale PNG render: ${pngFiles.length} pages, ct=0, page1=${firstPng.length} bytes`);

  // 3. Vector PDF export
  const outPdf = path.join(tmpDir, 'score.pdf');
  runCli(['-o', outPdf, TEST_SCORE], tmpDir);
  const pdfBuf = fs.readFileSync(outPdf);
  assert.equal(pdfBuf.subarray(0, 5).toString('ascii'), '%PDF-', 'Invalid PDF header');
  console.log(`[PASS] Vector PDF render: ${pdfBuf.length} bytes`);

  // 4. Batch --job parts export
  const partsOut = path.join(tmpDir, 'parts');
  fs.mkdirSync(partsOut, { recursive: true });
  const jobFile = path.join(tmpDir, 'job.json');
  fs.writeFileSync(jobFile, JSON.stringify([{
    in: TEST_SCORE,
    out: [
      [path.join(partsOut, 'part-'), '.pdf'],
      [path.join(partsOut, 'part-'), '.png'],
    ],
  }]));
  runCli(['--grayscale', '-r', '144', '-j', jobFile], tmpDir);
  const partPdfs = fs.readdirSync(partsOut).filter((f) => f.endsWith('.pdf'));
  const partPngs = fs.readdirSync(partsOut).filter((f) => f.endsWith('.png'));
  assert.ok(partPdfs.length >= 1 && partPngs.length >= 1, 'Expected part PDFs and PNGs from --job');
  console.log(`[PASS] Batch --job parts render: ${partPdfs.length} PDFs, ${partPngs.length} PNGs`);

  console.log('ALL CLI CHECKS PASSED!');
} finally {
  fs.rmSync(tmpDir, { recursive: true, force: true });
}
