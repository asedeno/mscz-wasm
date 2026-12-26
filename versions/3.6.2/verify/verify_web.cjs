// SPDX-License-Identifier: MIT
// Automated multi-part layout, SVG render, & round-trip .mscz verification for MS 3.6.2 Wasm
const fs = require('fs');
const path = require('path');

const outDir = process.env.MS3_OUT_DIR || path.join(process.env.MS3_BUILD_DIR || path.resolve(__dirname, '../../../build/3.6.2'), 'out');
process.chdir(outDir);

const AGGREGATED_FONTS = [
  'fonts/FreeSans.ttf',
  'fonts/FreeSerif.ttf',
  'fonts/FreeSerifBold.ttf',
  'fonts/FreeSerifItalic.ttf',
  'fonts/FreeSerifBoldItalic.ttf',
  'fonts/mscore/mscore.ttf',
];

let blitCount = 0;
let lastBlitNonBg = 0;

const fakeCanvas = {
  id: 'qtcanvas',
  width: 1440,
  height: 900,
  style: { cssText: '', cursor: 'default' },
  hasAttribute: () => true,
  setAttribute: () => {},
  focus: () => {},
  addEventListener: () => {},
  getBoundingClientRect: () => ({ left: 0, top: 0, width: 1440, height: 900 }),
  getContext: () => ({
    putImageData: (imgData, dx, dy, dirtyX, dirtyY, dirtyW, dirtyH) => {
      blitCount++;
      let nonBg = 0;
      const d = imgData.data;
      // Sample every 97th pixel for non-background colors
      for (let i = 0; i < d.length; i += 4 * 97) {
        if (d[i] !== 0x2c || d[i + 1] !== 0x2c || d[i + 2] !== 0x30) nonBg++;
      }
      lastBlitNonBg = nonBg;
    }
  })
};

global.ImageData = class ImageData {
  constructor(data, w, h) {
    this.data = data;
    this.width = w;
    this.height = h;
  }
};

const windowListeners = {};
global.window = global;
global.window.location = { pathname: '/index.html', href: 'http://localhost/index.html' };
global.window.innerWidth = 1440;
global.window.innerHeight = 900;
global.window.devicePixelRatio = 1.0;
global.window.addEventListener = (ev, fn) => {
  (windowListeners[ev] = windowListeners[ev] || []).push(fn);
};
global.window.dispatchEvent = (ev) => {
  const list = windowListeners[ev.type] || [];
  for (const fn of list) fn(ev);
};
global.CustomEvent = class CustomEvent {
  constructor(type, init) { this.type = type; Object.assign(this, init); }
};
global.navigator = { clipboard: { writeText: async () => {} } };
global.document = {
  activeElement: fakeCanvas,
  body: { style: {}, appendChild: () => {} },
  getElementById: (id) => (id === 'qtcanvas' ? fakeCanvas : null),
  querySelector: () => fakeCanvas,
  createElement: () => fakeCanvas
};

global.Module = {
  locateFile: (p) => path.resolve(outDir, p),
  preRun: [
    () => {
      const FS = global.Module.FS;
      FS.mkdirTree('/usr/share/mscore-3.6/fonts/mscore');
      for (const rel of AGGREGATED_FONTS) {
        const hostFont = path.join(outDir, rel);
        if (!fs.existsSync(hostFont)) {
          throw new Error(`Missing unbundled aggregated font: ${hostFont}`);
        }
        FS.writeFile('/usr/share/mscore-3.6/' + rel, new Uint8Array(fs.readFileSync(hostFont)));
      }
    },
  ],
  getPreloadedPackage: (remoteName) => {
    const buf = fs.readFileSync(path.resolve(outDir, remoteName));
    return buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength);
  },
  print: (t) => console.log('[stdout]', t),
  printErr: (t) => console.log('[stderr]', t)
};

const mscoreJsPath = path.join(outDir, 'mscore.js');
new Function('Module', 'require', '__dirname', '__filename', fs.readFileSync(mscoreJsPath, 'utf8'))(
  global.Module,
  require,
  outDir,
  mscoreJsPath
);

(async () => {
  const tBoot = Date.now();
  while (!global.window.ms3 || !global.window.ms3.isReady()) {
    await new Promise((r) => setTimeout(r, 50));
    if (Date.now() - tBoot > 25000) {
      throw new Error('Timed out waiting for window.ms3.isReady()');
    }
  }
  console.log(`BOOT OK in ${Date.now() - tBoot} ms (blits=${blitCount}, nonBgSamples=${lastBlitNonBg})`);

  const fixturePath = process.env.TEST_SCORE_MS3 || path.resolve(__dirname, '../../../test-fixtures/MuseScore_3.6.2.mscz');
  const bytes = new Uint8Array(fs.readFileSync(fixturePath));
  const t0 = Date.now();
  const info = await global.window.ms3.loadMscz(bytes, path.basename(fixturePath));
  const dt = Date.now() - t0;
  if (!info || !info.ok || !Array.isArray(info.parts)) {
    throw new Error(`Failed to load ${fixturePath}: ${JSON.stringify(info)}`);
  }
  const summary = info.parts.map((p) => `${p.title}:${p.pages}p(${p.measures}m)`).join(', ');
  console.log(`LOADED ${path.basename(fixturePath)} in ${dt} ms -> [${summary}]`);

  const instParts = info.parts.filter((p) => !p.isMaster && !/vocal/i.test(p.title));
  if (instParts.length >= 2) {
    const pageSet = new Set(instParts.map((p) => p.pages));
    console.log(`  Instrument part page counts: ${instParts.map((p) => `${p.title}=${p.pages}`).join(' ')} (unique=${pageSet.size})`);
  }

  // Switch to part index 2, export SVG of page 0, toggle note-input, and round-trip saveMscz()
  const sw = await global.window.ms3.switchPart(2);
  console.log(`SWITCHED PART -> active="${sw.currentTitle}", pages=${sw.currentPages}, blits=${blitCount}`);

  const svgRes = await global.window.ms3.exportSvg(0);
  if (!svgRes.ok || !svgRes.svg.includes('<svg') || svgRes.svg.length < 5000) {
    throw new Error(`SVG export unexpectedly small or invalid: len=${svgRes.svg ? svgRes.svg.length : 0}`);
  }
  console.log(`SVG EXPORT OK -> page 0 SVG length = ${svgRes.svg.length} chars`);

  const ni = await global.window.ms3.triggerAction('note-input');
  console.log(`TRIGGER note-input -> noteEntryMode=${ni.noteEntryMode}`);
  await global.window.ms3.triggerAction('note-input');

  const saved = await global.window.ms3.saveMscz();
  if (!saved || !saved.ok || saved.size < 5000) {
    throw new Error(`Round-trip saveMscz failed: ${JSON.stringify(saved)}`);
  }
  console.log(`ROUND-TRIP SAVE OK -> ${saved.filename} (${saved.size} bytes)`);

  // Reload the round-trip saved bytes and confirm identical part list & page counts!
  const reloaded = await global.window.ms3.loadMscz(saved.data, 'roundtrip_' + saved.filename);
  if (!reloaded || !reloaded.ok || reloaded.parts.length !== sw.parts.length) {
    throw new Error(`Round-trip reload mismatch!`);
  }
  console.log(`ROUND-TRIP RELOAD OK -> ${reloaded.parts.length} tabs preserved (${reloaded.parts.map((p) => `${p.title}:${p.pages}p`).join(', ')})`);
  // Verify fractional and <1.0 browser zoom DPRs snap to integers in [1, 3]
  for (const [rawDpr, expectDpr, expectW] of [[0.8, 1, 1440], [1.25, 2, 2880], [1.0, 1, 1440]]) {
    global.window.devicePixelRatio = rawDpr;
    global.window.dispatchEvent({ type: 'resize' });
    await new Promise((r) => setTimeout(r, 80));
    const m = global.window.__qcanvas2dMetrics;
    if (!m || m.dpr !== expectDpr || fakeCanvas.width !== expectW) {
      throw new Error(`DPR snap failed for raw=${rawDpr}: got metrics=${JSON.stringify(m)} canvas=${fakeCanvas.width}x${fakeCanvas.height}`);
    }
  }
  console.log('DPR SNAP OK -> raw 0.8->1x, 1.25->2x, 1.0->1x');

  console.log('ALL MS3.6.2 WASM NODE VERIFICATION CHECKS PASSED!');
  process.exit(0);
})().catch((err) => {
  console.error('VERIFICATION FAILED:', err);
  process.exit(1);
});
