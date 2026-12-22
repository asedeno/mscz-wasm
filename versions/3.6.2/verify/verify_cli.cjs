#!/usr/bin/env node
// SPDX-License-Identifier: MIT
//=============================================================================
//  End-to-End Verification & Benchmark Suite for mscore-cli (Headless Wasm)
//  Verifies:
//    1. Cold-start `--version` execution without DOM / Xvfb / Asyncify
//    2. `--grayscale` CLI flag -> indexed 8-bit alpha-ramp PNG (color_type=3)
//       and `--grayscale --opaque` -> native 8-bit 1-channel PNG (color_type=0)
//    3. Vector PDF export via QtGui QPdfWriter (`%PDF-1.4`, multi-page + parts)
//    4. Batch `--job` JSON + `--config-folder` (`MuseScore3.ini` png\useGrayscale=true)
//=============================================================================
'use strict';

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const { execFileSync } = require('child_process');

const BUILD_DIR = process.env.MS3_BUILD_DIR || path.resolve(__dirname, '../../../build/3.6.2');
const CLI_BIN = path.join(BUILD_DIR, 'out', 'mscore-cli');
const TEST_DIR = '/tmp/ms3-cli-verify-' + process.pid;

// Locate test scores (copied into /tmp or fallback to workspace/samples)
function findTestScores() {
  const candidates = [
    path.resolve(__dirname, '../../../test-fixtures'),
    path.join(BUILD_DIR, 'out', 'samples'),
    path.join(BUILD_DIR, 'src', 'mtest', 'libmscore', 'compat206'),
    path.join(BUILD_DIR, 'src', 'share', 'templates', '05-Jazz'),
  ];
  const found = [];
  for (const dir of candidates) {
    if (!fs.existsSync(dir)) continue;
    for (const f of fs.readdirSync(dir)) {
      if ((f.endsWith('.mscz') || f.endsWith('.mscx')) && !/MuseScore_4\./i.test(f)) {
        found.push(path.join(dir, f));
      }
    }
  }
  return found;
}

function parsePngChunks(buf) {
  const sig = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
  assert(buf.subarray(0, 8).equals(sig), 'Invalid PNG signature');
  let offset = 8;
  const chunks = [];
  let ihdr = null;
  const idatParts = [];
  while (offset < buf.length) {
    const len = buf.readUInt32BE(offset);
    const type = buf.subarray(offset + 4, offset + 8).toString('ascii');
    const data = buf.subarray(offset + 8, offset + 8 + len);
    chunks.push({ type, len });
    if (type === 'IHDR') {
      ihdr = {
        width: data.readUInt32BE(0),
        height: data.readUInt32BE(4),
        bitDepth: data.readUInt8(8),
        colorType: data.readUInt8(9),
        compression: data.readUInt8(10),
        filter: data.readUInt8(11),
        interlace: data.readUInt8(12),
      };
    } else if (type === 'IDAT') {
      idatParts.push(data);
    }
    offset += 12 + len;
  }
  assert(ihdr, 'Missing PNG IHDR chunk');

  // Decompress scanlines to verify actual rendered dark ink pixels & gray anti-aliased pixels
  let darkPixels = 0;
  let midGrayPixels = 0;
  let whitePixels = 0;
  if ((ihdr.colorType === 0 || ihdr.colorType === 3) && ihdr.bitDepth === 8 && ihdr.interlace === 0) {
    const raw = zlib.inflateSync(Buffer.concat(idatParts));
    const stride = ihdr.width;
    let prev = new Uint8Array(stride);
    let cur = new Uint8Array(stride);
    let pos = 0;
    for (let y = 0; y < ihdr.height; y++) {
      const filterType = raw[pos++];
      for (let x = 0; x < stride; x++) {
        const byte = raw[pos++];
        const left = x > 0 ? cur[x - 1] : 0;
        const up = prev[x];
        const upLeft = x > 0 ? prev[x - 1] : 0;
        let val = byte;
        if (filterType === 1) val = (byte + left) & 0xff;
        else if (filterType === 2) val = (byte + up) & 0xff;
        else if (filterType === 3) val = (byte + ((left + up) >> 1)) & 0xff;
        else if (filterType === 4) {
          const p = left + up - upLeft;
          const pa = Math.abs(p - left);
          const pb = Math.abs(p - up);
          const pc = Math.abs(p - upLeft);
          const pr = pa <= pb && pa <= pc ? left : pb <= pc ? up : upLeft;
          val = (byte + pr) & 0xff;
        }
        cur[x] = val;
        // For colorType=0: 0=black ink, 255=white paper.
        // For colorType=3 (256-entry black-ink alpha ramp): 255=opaque ink, 0=transparent bg.
        const luminance = ihdr.colorType === 3 ? (255 - val) : val;
        if (luminance < 64) darkPixels++;
        else if (luminance < 245) midGrayPixels++;
        else whitePixels++;
      }
      const tmp = prev;
      prev = cur;
      cur = tmp;
    }
  }
  return {
    ihdr,
    hasPLTE: chunks.some((c) => c.type === 'PLTE'),
    hasTRNS: chunks.some((c) => c.type === 'tRNS'),
    darkPixels,
    midGrayPixels,
    whitePixels,
    byteLength: buf.length,
  };
}

function inspectPdf(buf) {
  const header = buf.subarray(0, 8).toString('latin1');
  assert(header.startsWith('%PDF-1.'), `Invalid PDF header: ${header}`);
  const text = buf.toString('latin1');
  const pageMatches = text.match(/\/Type\s*\/Page\b/g) || [];
  const fontMatches = text.match(/\/Type\s*\/Font\b/g) || [];
  return {
    header: header.trim(),
    pages: pageMatches.length,
    fonts: fontMatches.length,
    byteLength: buf.length,
  };
}

function runCli(args) {
  const t0 = process.hrtime.bigint();
  const stdout = execFileSync(CLI_BIN, args, {
    encoding: 'utf8',
    stdio: ['ignore', 'pipe', 'pipe'],
  });
  const ms = Number(process.hrtime.bigint() - t0) / 1e6;
  return { stdout, ms };
}

function main() {
  assert(fs.existsSync(CLI_BIN), `Missing CLI binary at ${CLI_BIN}`);
  fs.mkdirSync(TEST_DIR, { recursive: true });

  try {
    console.log('=== 1. Cold-start --version check ===');
    const ver = runCli(['--version']);
    console.log(`  Output: ${ver.stdout.trim()} (${ver.ms.toFixed(1)} ms)`);
    assert(ver.stdout.includes('3.6.2'), `Unexpected --version output: ${ver.stdout}`);

    const scores = findTestScores();
    assert(scores.length >= 1, 'No test .mscz/.mscx scores found');
    const primary = scores[0];
    const second = scores.find((s) => s !== primary) || primary;
    console.log(`  Primary test score:   ${primary}`);
    console.log(`  Secondary test score: ${second}`);

    console.log('\n=== 2. Single-score --grayscale CLI PNG & QPdfWriter PDF ===');
    const singlePngBase = path.join(TEST_DIR, 'single.png');
    const rPng = runCli([
      '-r', '144',
      '--grayscale',
      '--no-midi', '--no-synthesizer', '--no-webview',
      '-o', singlePngBase,
      primary,
    ]);
    const singlePngs = fs.readdirSync(TEST_DIR)
      .filter((f) => f.startsWith('single') && f.endsWith('.png'))
      .sort();
    assert(singlePngs.length >= 1, 'No PNG files emitted by -o single.png');
    for (const f of singlePngs) {
      const info = parsePngChunks(fs.readFileSync(path.join(TEST_DIR, f)));
      console.log(
        `  ${f}: ${info.ihdr.width}x${info.ihdr.height}, bitDepth=${info.ihdr.bitDepth}, ` +
        `colorType=${info.ihdr.colorType} (transparent indexed alpha ramp), hasPLTE=${info.hasPLTE}, hasTRNS=${info.hasTRNS}, ` +
        `dark=${info.darkPixels}, antiAliasedGray=${info.midGrayPixels}, size=${(info.byteLength / 1024).toFixed(1)} KB`
      );
      assert.strictEqual(info.ihdr.bitDepth, 8, 'Expected 8-bit PNG');
      assert.strictEqual(info.ihdr.colorType, 3, 'Expected Format_Indexed8 (colorType=3) when default useTransparency=true');
      assert.strictEqual(info.hasPLTE, true, 'Transparent indexed grayscale PNG must contain PLTE chunk');
      assert.strictEqual(info.hasTRNS, true, 'Transparent indexed grayscale PNG must contain tRNS chunk');
      assert(info.darkPixels > 5000, `Expected >5000 dark ink pixels, got ${info.darkPixels}`);
      assert(info.midGrayPixels > 1000, `Expected >1000 anti-aliased gray pixels, got ${info.midGrayPixels}`);
    }
    console.log(`  Single PNG export elapsed: ${rPng.ms.toFixed(1)} ms (${singlePngs.length} pages)`);

    const opaquePngBase = path.join(TEST_DIR, 'opaque.png');
    const rOpaquePng = runCli([
      '-r', '144',
      '--grayscale', '--opaque',
      '--no-midi', '--no-synthesizer', '--no-webview',
      '-o', opaquePngBase,
      primary,
    ]);
    const opaquePngs = fs.readdirSync(TEST_DIR)
      .filter((f) => f.startsWith('opaque') && f.endsWith('.png'))
      .sort();
    assert(opaquePngs.length >= 1, 'No PNG files emitted by --grayscale --opaque');
    for (const f of opaquePngs) {
      const info = parsePngChunks(fs.readFileSync(path.join(TEST_DIR, f)));
      console.log(
        `  ${f} (--opaque): ${info.ihdr.width}x${info.ihdr.height}, bitDepth=${info.ihdr.bitDepth}, ` +
        `colorType=${info.ihdr.colorType}, hasPLTE=${info.hasPLTE}, dark=${info.darkPixels}, ` +
        `size=${(info.byteLength / 1024).toFixed(1)} KB`
      );
      assert.strictEqual(info.ihdr.colorType, 0, 'Expected native color_type=0 with --grayscale --opaque');
      assert.strictEqual(info.hasPLTE, false, 'Opaque grayscale PNG must not contain PLTE');
      assert(info.darkPixels > 5000, `Expected >5000 dark ink pixels, got ${info.darkPixels}`);
    }
    console.log(`  Opaque single PNG export elapsed: ${rOpaquePng.ms.toFixed(1)} ms (${opaquePngs.length} pages)`);

    const singlePdf = path.join(TEST_DIR, 'single.pdf');
    const rPdf = runCli([
      '--no-midi', '--no-synthesizer', '--no-webview',
      '-o', singlePdf,
      primary,
    ]);
    assert(fs.existsSync(singlePdf), 'single.pdf was not created');
    const pdfInfo = inspectPdf(fs.readFileSync(singlePdf));
    console.log(
      `  single.pdf: ${pdfInfo.header}, pages=${pdfInfo.pages}, fonts=${pdfInfo.fonts}, ` +
      `size=${(pdfInfo.byteLength / 1024).toFixed(1)} KB (${rPdf.ms.toFixed(1)} ms)`
    );
    assert(pdfInfo.pages >= singlePngs.length, `PDF page count (${pdfInfo.pages}) < PNG page count (${singlePngs.length})`);
    assert(pdfInfo.byteLength > 10000, `PDF unexpectedly small: ${pdfInfo.byteLength} bytes`);

    console.log('\n=== 3. Batch --job + MuseScore3.ini Verification ===');
    const cfgDir = path.join(TEST_DIR, 'config', 'MuseScore');
    const job1Dir = path.join(TEST_DIR, 'job1');
    const job2Dir = path.join(TEST_DIR, 'job2');
    fs.mkdirSync(cfgDir, { recursive: true });
    fs.mkdirSync(job1Dir, { recursive: true });
    fs.mkdirSync(job2Dir, { recursive: true });

    fs.writeFileSync(
      path.join(cfgDir, 'MuseScore3.ini'),
      [
        '[application]',
        'telemetry\\allowed=false',
        '',
        '[export]',
        'png\\useTransparency=false',
        'png\\useGrayscale=true',
        '',
      ].join('\n')
    );

    const jobJsonPath = path.join(TEST_DIR, 'job.json');
    const jobSpec = [
      {
        in: primary,
        out: [
          path.join(job1Dir, 'full.png'),
          path.join(job1Dir, 'full.pdf'),
          [path.join(job1Dir, 'part-'), '.png'],
          [path.join(job1Dir, 'part-'), '.pdf'],
        ],
      },
      {
        in: second,
        out: [
          path.join(job2Dir, 'score.png'),
          path.join(job2Dir, 'score.pdf'),
        ],
      },
    ];
    fs.writeFileSync(jobJsonPath, JSON.stringify(jobSpec, null, 2));

    const rBatch = runCli([
      '--job', jobJsonPath,
      '--image-resolution', '144',
      '--config-folder', path.join(TEST_DIR, 'config'),
      '--no-midi', '--no-synthesizer', '--no-webview',
    ]);

    const job1Files = fs.readdirSync(job1Dir).sort();
    const job2Files = fs.readdirSync(job2Dir).sort();
    console.log(`  Batch --job elapsed: ${rBatch.ms.toFixed(1)} ms`);
    console.log(`  job1 outputs (${job1Files.length}): ${job1Files.join(', ')}`);
    console.log(`  job2 outputs (${job2Files.length}): ${job2Files.join(', ')}`);

    const allPngs = [
      ...job1Files.filter((f) => f.endsWith('.png')).map((f) => path.join(job1Dir, f)),
      ...job2Files.filter((f) => f.endsWith('.png')).map((f) => path.join(job2Dir, f)),
    ];
    const allPdfs = [
      ...job1Files.filter((f) => f.endsWith('.pdf')).map((f) => path.join(job1Dir, f)),
      ...job2Files.filter((f) => f.endsWith('.pdf')).map((f) => path.join(job2Dir, f)),
    ];

    assert(allPngs.length >= 3, `Expected >=3 batch PNGs, got ${allPngs.length}`);
    assert(allPdfs.length >= 2, `Expected >=2 batch PDFs, got ${allPdfs.length}`);

    for (const p of allPngs) {
      const info = parsePngChunks(fs.readFileSync(p));
      console.log(
        `  [batch PNG] ${path.basename(p)}: ${info.ihdr.width}x${info.ihdr.height}, ` +
        `bitDepth=${info.ihdr.bitDepth}, colorType=${info.ihdr.colorType}, hasPLTE=${info.hasPLTE}, ` +
        `dark=${info.darkPixels}, antiAliasedGray=${info.midGrayPixels}, size=${(info.byteLength / 1024).toFixed(1)} KB`
      );
      assert.strictEqual(info.ihdr.colorType, 0, `${path.basename(p)}: expected native PNG_COLOR_TYPE_GRAY (colorType=0), got ${info.ihdr.colorType}`);
      assert.strictEqual(info.ihdr.bitDepth, 8, `${path.basename(p)}: expected bitDepth=8`);
      assert.strictEqual(info.hasPLTE, false, `${path.basename(p)}: native color_type=0 PNG must not have PLTE`);
      assert(info.darkPixels > 2000, `${path.basename(p)}: expected >2000 ink pixels, got ${info.darkPixels}`);
      assert(info.midGrayPixels > 500, `${path.basename(p)}: expected >500 anti-aliased gray pixels, got ${info.midGrayPixels}`);
    }
    for (const p of allPdfs) {
      const info = inspectPdf(fs.readFileSync(p));
      console.log(
        `  [batch PDF] ${path.basename(p)}: ${info.header}, pages=${info.pages}, fonts=${info.fonts}, ` +
        `size=${(info.byteLength / 1024).toFixed(1)} KB`
      );
      assert(info.pages >= 1, `${path.basename(p)}: expected >=1 PDF page`);
      assert(info.byteLength > 5000, `${path.basename(p)}: unexpectedly small PDF (${info.byteLength} B)`);
    }

    console.log(
      `\nPASS: Verified ${allPngs.length} native 8-bit grayscale PNGs (color_type=0) ` +
      `and ${allPdfs.length} vector PDFs in single batch (${rBatch.ms.toFixed(1)} ms total).`
    );
  } finally {
    fs.rmSync(TEST_DIR, { recursive: true, force: true });
  }
}

main();
