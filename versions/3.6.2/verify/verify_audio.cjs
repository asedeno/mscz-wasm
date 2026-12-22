// SPDX-License-Identifier: MIT
// Automated SoundFont3 Ogg Vorbis decoding, FluidSynth+ZitaReverb PCM synthesis,
// playback cursor advancement, and live Note Entry audio verification for MS 3.6.2 Wasm
const fs = require('fs');
const path = require('path');

const outDir = process.env.MS3_OUT_DIR || process.env.OUT_DIR || path.join(process.env.MS3_BUILD_DIR || path.resolve(__dirname, '../../../build/3.6.2'), 'out');
process.chdir(outDir);

const AGGREGATED_FONTS = [
  'fonts/FreeSans.ttf',
  'fonts/FreeSerif.ttf',
  'fonts/FreeSerifBold.ttf',
  'fonts/FreeSerifItalic.ttf',
  'fonts/FreeSerifBoldItalic.ttf',
  'fonts/mscore/mscore.ttf',
];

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
    putImageData: () => {}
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
global.window.removeEventListener = () => {};
global.window.dispatchEvent = (ev) => {
  for (const fn of windowListeners[ev.type] || []) fn(ev);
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

let capturedFrames = 0;
let sumSqL = 0;
let sumSqR = 0;
let peakL = 0;
let peakR = 0;
let nanOrInfCount = 0;

function resetCapture() {
  capturedFrames = 0;
  sumSqL = 0;
  sumSqR = 0;
  peakL = 0;
  peakR = 0;
  nanOrInfCount = 0;
}

global.window.__ms3OnAudioChunk = (chunk, frames) => {
  capturedFrames += frames;
  for (let i = 0; i < frames * 2; i += 2) {
    const l = chunk[i];
    const r = chunk[i + 1];
    if (!Number.isFinite(l) || !Number.isFinite(r)) {
      nanOrInfCount++;
      continue;
    }
    sumSqL += l * l;
    sumSqR += r * r;
    const al = Math.abs(l);
    const ar = Math.abs(r);
    if (al > peakL) peakL = al;
    if (ar > peakR) peakR = ar;
  }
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

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function sendKey(key, code, mods = 0) {
  global.window.__qcanvas2dPushEvent({ t: 6, key, code, mods, repeat: 0 });
  global.window.__qcanvas2dPushEvent({ t: 7, key, code, mods, repeat: 0 });
}

function sendClick(x, y, btn = 1) {
  global.window.__qcanvas2dPushEvent({ t: 3, x, y, btn: 0, btns: 0, mods: 0 });
  global.window.__qcanvas2dPushEvent({ t: 2, x, y, btn, btns: btn, mods: 0 });
  global.window.__qcanvas2dPushEvent({ t: 4, x, y, btn, btns: 0, mods: 0 });
}

(async () => {
  const tBoot = Date.now();
  while (!global.window.ms3 || !global.window.ms3.isReady()) {
    await sleep(40);
    if (Date.now() - tBoot > 25000) throw new Error('Boot timeout');
  }
  console.log(`1. Booted in ${Date.now() - tBoot} ms`);

  // Load SoundFont3 (MuseScore_General.sf3 = 22.6 MiB Ogg Vorbis SF3)
  const sfBytes = new Uint8Array(fs.readFileSync(path.join(outDir, 'sound/MuseScore_General.sf3')));
  const tSf = Date.now();
  const sfRes = await global.window.ms3.loadSoundFont(sfBytes, 'MuseScore_General.sf3');
  console.log(`2. Loaded SoundFont3 in ${Date.now() - tSf} ms -> ${JSON.stringify(sfRes)}`);
  if (!sfRes || !sfRes.ok) {
    throw new Error('Failed to load MuseScore_General.sf3 into FluidSynth');
  }

  // Load multi-part test score (triggers on-demand Ogg Vorbis decompression for score presets!)
  const fixturePath = process.env.TEST_SCORE_MS3 || path.resolve(__dirname, '../../../test-fixtures/MuseScore_3.6.2.mscz');
  const scoreBytes = new Uint8Array(fs.readFileSync(fixturePath));
  const tScore = Date.now();
  const scoreInfo = await global.window.ms3.loadMscz(scoreBytes, path.basename(fixturePath));
  console.log(`3. Loaded ${path.basename(fixturePath)} + decoded instrument SF3 samples in ${Date.now() - tScore} ms (soundFontLoaded=${scoreInfo.soundFontLoaded})`);
  if (!scoreInfo.ok || !scoreInfo.soundFontLoaded) {
    throw new Error('Score or SoundFont not marked ready');
  }

  // Test A: Full score playback + cursor advancement
  resetCapture();
  await global.window.ms3.triggerAction('play');
  await sleep(950);
  const midPlay = await global.window.ms3.getScoreInfo();
  const rmsL = capturedFrames > 0 ? Math.sqrt(sumSqL / capturedFrames) : 0;
  const rmsR = capturedFrames > 0 ? Math.sqrt(sumSqR / capturedFrames) : 0;
  console.log(
    `4. Score Playback (950 ms): playing=${midPlay.playing}, cursorTick=${midPlay.playFrame}, ` +
    `frames=${capturedFrames}, peakL=${peakL.toFixed(4)}, peakR=${peakR.toFixed(4)}, ` +
    `rmsL=${rmsL.toFixed(5)}, rmsR=${rmsR.toFixed(5)}, nanOrInf=${nanOrInfCount}`
  );
  if (!midPlay.playing) throw new Error('Expected sequencer to be in Transport::PLAY state');
  if (capturedFrames < 15000) throw new Error(`Expected >= 15000 synthesized stereo frames, got ${capturedFrames}`);
  if (nanOrInfCount > 0) throw new Error(`Synthesized audio contained ${nanOrInfCount} NaN/Inf samples`);
  if (peakL < 0.002 || peakR < 0.002 || rmsL <= 0 || rmsR <= 0) {
    throw new Error(`Expected audible non-zero stereo waveform, got peak=(${peakL}, ${peakR})`);
  }
  if (midPlay.playFrame <= 0) {
    throw new Error(`Expected playback cursor tick > 0, got ${midPlay.playFrame}`);
  }

  // Stop playback
  const afterStop = await global.window.ms3.triggerAction('play');
  await sleep(100);
  const stoppedInfo = await global.window.ms3.getScoreInfo();
  console.log(`5. Stopped playback -> playing=${stoppedInfo.playing} (was ${afterStop.playing})`);

  // Test B: Live Note Entry preview audio in Transport::STOP mode!
  await global.window.ms3.switchPart(2); // Bb lead sheet part
  await sleep(100);
  resetCapture();
  sendClick(560, 360, 1);
  await sleep(60);
  sendKey('n', 'KeyN', 0);
  await sleep(80);
  sendKey('c', 'KeyC', 0);
  await sleep(120);
  sendKey('e', 'KeyE', 0);
  await sleep(220);

  const noteRmsL = capturedFrames > 0 ? Math.sqrt(sumSqL / capturedFrames) : 0;
  const noteRmsR = capturedFrames > 0 ? Math.sqrt(sumSqR / capturedFrames) : 0;
  console.log(
    `6. Live Note Entry Preview: frames=${capturedFrames}, peakL=${peakL.toFixed(4)}, peakR=${peakR.toFixed(4)}, ` +
    `rmsL=${noteRmsL.toFixed(5)}, rmsR=${noteRmsR.toFixed(5)}`
  );
  if (capturedFrames < 2048 || peakL < 0.001 || peakR < 0.001) {
    throw new Error(`Expected live Note Entry preview audio, got frames=${capturedFrames}, peak=(${peakL}, ${peakR})`);
  }

  console.log('ALL MS3.6.2 WASM PHASE 2 AUDIO VERIFICATION CHECKS PASSED!');
  process.exit(0);
})().catch((err) => {
  console.error('AUDIO VERIFICATION FAILED:', err);
  process.exit(1);
});
