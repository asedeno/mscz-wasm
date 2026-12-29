// SPDX-License-Identifier: MIT
// End-to-end verification of custom shortcuts.xml, .mpal palettes, and .workspace archives
// Tests both pre-boot MEMFS staging (Module.preRun) and live runtime window.ms3 APIs.

const assert = require('assert');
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

function crc32(buf) {
  let c = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    c ^= buf[i];
    for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xedb88320 & -(c & 1));
  }
  return (c ^ 0xffffffff) >>> 0;
}

// Pure-Node stored-ZIP archive builder (compression method 0, zero external dependencies)
function buildStoredZip(files) {
  const localParts = [];
  const centralParts = [];
  let offset = 0;

  for (const file of files) {
    const nameBuf = Buffer.from(file.name, 'utf8');
    const dataBuf = Buffer.isBuffer(file.data) ? file.data : Buffer.from(file.data, 'utf8');
    const crc = crc32(dataBuf);

    const localHdr = Buffer.alloc(30);
    localHdr.writeUInt32LE(0x04034b50, 0);
    localHdr.writeUInt16LE(20, 4);      // version needed
    localHdr.writeUInt16LE(0x0800, 6);  // UTF-8 flag
    localHdr.writeUInt16LE(0, 8);       // method 0 = STORED
    localHdr.writeUInt16LE(0x0021, 10); // valid MS-DOS time
    localHdr.writeUInt16LE(0x5995, 12); // valid MS-DOS date (non-zero so qzip accepts it)
    localHdr.writeUInt32LE(crc, 14);
    localHdr.writeUInt32LE(dataBuf.length, 18);
    localHdr.writeUInt32LE(dataBuf.length, 22);
    localHdr.writeUInt16LE(nameBuf.length, 26);
    localHdr.writeUInt16LE(0, 28);

    localParts.push(localHdr, nameBuf, dataBuf);

    const centralHdr = Buffer.alloc(46);
    centralHdr.writeUInt32LE(0x02014b50, 0);
    centralHdr.writeUInt16LE(20, 4);
    centralHdr.writeUInt16LE(20, 6);
    centralHdr.writeUInt16LE(0x0800, 8);
    centralHdr.writeUInt16LE(0, 10);
    centralHdr.writeUInt16LE(0x0021, 12);
    centralHdr.writeUInt16LE(0x5995, 14);
    centralHdr.writeUInt32LE(crc, 16);
    centralHdr.writeUInt32LE(dataBuf.length, 20);
    centralHdr.writeUInt32LE(dataBuf.length, 24);
    centralHdr.writeUInt16LE(nameBuf.length, 28);
    centralHdr.writeUInt16LE(0, 30);
    centralHdr.writeUInt16LE(0, 32);
    centralHdr.writeUInt16LE(0, 34);
    centralHdr.writeUInt16LE(0, 36);
    centralHdr.writeUInt32LE(0, 38);
    centralHdr.writeUInt32LE(offset, 42);

    centralParts.push(centralHdr, nameBuf);
    offset += localHdr.length + nameBuf.length + dataBuf.length;
  }

  const centralBuf = Buffer.concat(centralParts);
  const eocd = Buffer.alloc(22);
  eocd.writeUInt32LE(0x06054b50, 0);
  eocd.writeUInt16LE(0, 4);
  eocd.writeUInt16LE(0, 6);
  eocd.writeUInt16LE(files.length, 8);
  eocd.writeUInt16LE(files.length, 10);
  eocd.writeUInt32LE(centralBuf.length, 12);
  eocd.writeUInt32LE(offset, 16);
  eocd.writeUInt16LE(0, 20);

  return new Uint8Array(Buffer.concat([...localParts, centralBuf, eocd]));
}

function buildContainerXml(rootPath) {
  return `<?xml version="1.0" encoding="UTF-8"?>
<container>
  <rootfiles>
    <rootfile full-path="${rootPath}"/>
  </rootfiles>
</container>
`;
}

function buildMpalArchive(paletteName, cellSpecs) {
  const cellsXml = cellSpecs.map((c) => `
      <Cell name="${c.name}">
        ${c.elementXml}
      </Cell>`).join('');
  const paletteXml = `<?xml version="1.0" encoding="UTF-8"?>
<museScore version="3.01">
  <Palette name="${paletteName}">
    <type>Custom</type>
    <gridWidth>64</gridWidth>
    <gridHeight>48</gridHeight>
    <mag>1.0</mag>
    <drawGrid>1</drawGrid>${cellsXml}
  </Palette>
</museScore>
`;
  return buildStoredZip([
    { name: 'META-INF/container.xml', data: buildContainerXml('palette.xml') },
    { name: 'palette.xml', data: paletteXml },
  ]);
}

function buildWorkspaceArchive(workspaceName, palettes) {
  const palettesXml = palettes.map((p) => {
    const cellsXml = p.cells.map((c) => `
        <Cell name="${c.name}">
          ${c.elementXml}
        </Cell>`).join('');
    return `
      <Palette name="${p.name}">
        <type>Custom</type>
        <visible>1</visible>
        <editable>1</editable>
        <gridWidth>64</gridWidth>
        <gridHeight>48</gridHeight>
        <mag>1.0</mag>${cellsXml}
      </Palette>`;
  }).join('');
  const rootXmlName = `${workspaceName}.xml`;
  const wsXml = `<?xml version="1.0" encoding="UTF-8"?>
<museScore version="3.01">
  <Workspace>
    <name>${workspaceName}</name>
    <source>Basic</source>
    <PaletteBox>${palettesXml}
    </PaletteBox>
  </Workspace>
</museScore>
`;
  return buildStoredZip([
    { name: 'META-INF/container.xml', data: buildContainerXml(rootXmlName) },
    { name: rootXmlName, data: wsXml },
  ]);
}

const PREBOOT_SHORTCUTS_XML = `<?xml version="1.0" encoding="UTF-8"?>
<Shortcuts>
  <SC>
    <key>note-input</key>
    <seq>F9</seq>
  </SC>
</Shortcuts>
`;

const RUNTIME_SHORTCUTS_XML = `<?xml version="1.0" encoding="UTF-8"?>
<Shortcuts>
  <SC>
    <key>note-input</key>
    <seq>F8</seq>
  </SC>
</Shortcuts>
`;

const PREBOOT_MPAL = buildMpalArchive('Custom Preboot Chords', [
  { name: 'Intro Mark', elementXml: '<RehearsalMark><text>Intro</text></RehearsalMark>' },
  { name: 'Swing Feel', elementXml: '<StaffText><text>Swing</text></StaffText>' },
]);

const PREBOOT_WORKSPACE = buildWorkspaceArchive('Custom_Studio', [
  {
    name: 'Custom Studio Sections',
    cells: [
      { name: 'Verse', elementXml: '<RehearsalMark><text>Verse</text></RehearsalMark>' },
      { name: 'Chorus', elementXml: '<RehearsalMark><text>Chorus</text></RehearsalMark>' },
      { name: 'Bridge', elementXml: '<StaffText><text>Bridge</text></StaffText>' },
    ],
  },
]);

const W = 1280;
const H = 800;
const fakeCanvas = {
  id: 'qtcanvas',
  width: W,
  height: H,
  style: { cssText: '', cursor: 'default' },
  hasAttribute: () => true,
  setAttribute: () => {},
  focus: () => {},
  addEventListener: () => {},
  getBoundingClientRect: () => ({ left: 0, top: 0, width: W, height: H }),
  getContext: () => ({ putImageData: () => {} }),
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
global.window.innerWidth = W;
global.window.innerHeight = H;
global.window.devicePixelRatio = 1.0;
global.window.addEventListener = (ev, fn) => {
  (windowListeners[ev] = windowListeners[ev] || []).push(fn);
};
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
  createElement: () => fakeCanvas,
};

global.Module = {
  locateFile: (p) => path.resolve(outDir, p),
  preRun: [
    () => {
      const FS = global.Module.FS;
      FS.mkdirTree('/usr/share/mscore-3.6/fonts/mscore');
      for (const rel of AGGREGATED_FONTS) {
        const hostFont = path.join(outDir, rel);
        FS.writeFile('/usr/share/mscore-3.6/' + rel, new Uint8Array(fs.readFileSync(hostFont)));
      }
      // Pre-stage site-wide shortcuts.xml, .mpal, and .workspace in MEMFS!
      FS.mkdirTree('/usr/share/mscore-3.6/shortcuts');
      FS.writeFile('/usr/share/mscore-3.6/shortcuts/shortcuts.xml', new TextEncoder().encode(PREBOOT_SHORTCUTS_XML));

      FS.mkdirTree('/usr/share/mscore-3.6/palettes');
      FS.writeFile('/usr/share/mscore-3.6/palettes/Custom_Preboot.mpal', PREBOOT_MPAL);

      FS.mkdirTree('/usr/share/mscore-3.6/workspaces');
      FS.writeFile('/usr/share/mscore-3.6/workspaces/Custom_Studio.workspace', PREBOOT_WORKSPACE);
    },
  ],
  getPreloadedPackage: (remoteName) => {
    const buf = fs.readFileSync(path.resolve(outDir, remoteName));
    return buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength);
  },
  print: () => {},
  printErr: (t) => {
    if (String(t).includes('ERROR') || String(t).includes('Fatal')) console.error('[stderr]', t);
  },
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

(async () => {
  const tBoot = Date.now();
  while (!global.window.ms3 || !global.window.ms3.isReady()) {
    await sleep(40);
    if (Date.now() - tBoot > 25000) throw new Error('Timed out waiting for window.ms3.isReady()');
  }

  // 1. Verify pre-boot MEMFS staging of shortcuts.xml, .mpal, and .workspace!
  const bootInfo = await global.window.ms3.getScoreInfo();
  assert.strictEqual(bootInfo.workspace, 'Custom_Studio', `Expected pre-staged workspace Custom_Studio, got ${bootInfo.workspace}`);
  assert.strictEqual(bootInfo.customShortcuts, true, 'Expected customShortcuts=true from pre-staged shortcuts.xml');

  const preSc = await global.window.ms3.getShortcut('note-input');
  assert.strictEqual(preSc.ok, true);
  assert.deepStrictEqual(preSc.keys, ['F9'], `Expected note-input bound to F9, got ${JSON.stringify(preSc.keys)}`);

  const prePals = await global.window.ms3.getPalettes();
  assert.strictEqual(prePals.ok, true);
  assert.strictEqual(prePals.palettes.length, 2, `Expected 2 palettes (1 .mpal + 1 workspace), got ${prePals.palettes.length}`);
  assert.strictEqual(prePals.palettes[0].title, 'Custom Preboot Chords');
  assert.strictEqual(prePals.palettes[0].cells, 2);
  assert.strictEqual(prePals.palettes[0].custom, true);
  assert.strictEqual(prePals.palettes[1].title, 'Custom Studio Sections');
  assert.strictEqual(prePals.palettes[1].cells, 3);
  assert.strictEqual(prePals.palettes[1].custom, true);
  console.log('1. Pre-boot MEMFS staging verified (shortcuts.xml -> F9, Custom_Preboot.mpal -> 2 cells, Custom_Studio.workspace -> 3 cells)');

  // 2. Verify custom shortcut F9 dispatches end-to-end through qcanvas2d -> QAction!
  const fixturePath = process.env.TEST_SCORE_MS3 || path.resolve(__dirname, '../../../test-fixtures/MuseScore_3.6.2.mscz');
  const scoreBytes = new Uint8Array(fs.readFileSync(fixturePath));
  await global.window.ms3.loadMscz(scoreBytes, path.basename(fixturePath));
  await global.window.ms3.switchPart(1);
  let info = await global.window.ms3.getScoreInfo();
  assert.strictEqual(info.noteEntryMode, false);

  sendKey('F9', 'F9', 0);
  await sleep(90);
  info = await global.window.ms3.getScoreInfo();
  assert.strictEqual(info.noteEntryMode, true, 'Pressing custom shortcut F9 should enter Note Entry mode');

  sendKey('F9', 'F9', 0);
  await sleep(90);
  info = await global.window.ms3.getScoreInfo();
  assert.strictEqual(info.noteEntryMode, false, 'Pressing custom shortcut F9 again should exit Note Entry mode');
  console.log('2. Live keyboard dispatch verified: F9 toggled Note Entry mode true -> false');

  // 3. Verify runtime loadShortcuts(), saveShortcuts(), resetShortcuts(), and malformed XML rejection
  const loadScRes = await global.window.ms3.loadShortcuts(RUNTIME_SHORTCUTS_XML);
  assert.strictEqual(loadScRes.ok, true);
  assert.strictEqual(loadScRes.loadedEntries, 1);

  const rtSc = await global.window.ms3.getShortcut('note-input');
  assert.deepStrictEqual(rtSc.keys, ['F8']);

  // F9 must no longer toggle Note Entry; F8 must now toggle Note Entry!
  sendKey('F9', 'F9', 0);
  await sleep(80);
  info = await global.window.ms3.getScoreInfo();
  assert.strictEqual(info.noteEntryMode, false, 'Old F9 shortcut should be unbound after loadShortcuts(F8)');

  sendKey('F8', 'F8', 0);
  await sleep(80);
  info = await global.window.ms3.getScoreInfo();
  assert.strictEqual(info.noteEntryMode, true, 'Runtime shortcut F8 should enter Note Entry mode');

  // Regression: loading a full shortcuts.xml with TAB fret-0..9 must NOT unbind pad-note-* duration keys!
  const tabOverlapXml = [
    '<?xml version="1.0" encoding="UTF-8"?>',
    '<Shortcuts>',
    '  <SC><key>pad-note-4</key><seq>5</seq></SC>',
    '  <SC><key>fret-5</key><seq>5</seq></SC>',
    '</Shortcuts>',
  ].join('\n');
  const overlapRes = await global.window.ms3.loadShortcuts(tabOverlapXml);
  assert.strictEqual(overlapRes.ok, true);
  const pad4Sc = await global.window.ms3.getShortcut('pad-note-4');
  assert.deepStrictEqual(pad4Sc.keys, ['5'], `fret-5 must not strip 5 from pad-note-4, got ${JSON.stringify(pad4Sc.keys)}`);
  const fret5Sc = await global.window.ms3.getShortcut('fret-5');
  assert.deepStrictEqual(fret5Sc.keys, ['5'], `fret-5 should keep 5, got ${JSON.stringify(fret5Sc.keys)}`);
  sendKey('Escape', 'Escape', 0);
  await sleep(80);

  const exportedSc = await global.window.ms3.saveShortcuts();
  assert.strictEqual(exportedSc.ok, true);
  assert.strictEqual(exportedSc.filename, 'shortcuts.xml');
  const exportedXml = new TextDecoder().decode(exportedSc.data);
  assert(exportedXml.includes('<key>note-input</key>') && exportedXml.includes('<seq>F8</seq>'), 'Exported shortcuts.xml missing F8 binding');

  const badSc = await global.window.ms3.loadShortcuts('<NotShortcuts><broken/></NotShortcuts>');
  assert.strictEqual(badSc.ok, false, 'Malformed shortcuts XML should fail cleanly');

  const resetSc = await global.window.ms3.resetShortcuts();
  assert.strictEqual(resetSc.ok, true);
  const afterResetSc = await global.window.ms3.getShortcut('note-input');
  assert.deepStrictEqual(afterResetSc.keys, ['F9'], 'resetShortcuts() should restore site-wide pre-staged shortcuts.xml');
  console.log(`3. Runtime loadShortcuts(F8), saveShortcuts(${exportedSc.size} bytes), malformed XML guard, and resetShortcuts(->F9) verified`);

  // 4. Verify runtime loadPalette(.mpal) & corrupt archive rejection
  const runtimeMpal = buildMpalArchive('Lead Sheet Pack', [
    { name: 'Coda Jump', elementXml: '<StaffText><text>To Coda</text></StaffText>' },
    { name: 'D.S. al Coda', elementXml: '<StaffText><text>D.S. al Coda</text></StaffText>' },
    { name: 'Fine', elementXml: '<StaffText><text>Fine</text></StaffText>' },
  ]);
  const palRes = await global.window.ms3.loadPalette(runtimeMpal, 'Lead_Sheet_Pack.mpal');
  assert.strictEqual(palRes.ok, true);
  assert.strictEqual(palRes.name, 'Lead Sheet Pack');
  assert.strictEqual(palRes.cells, 3);
  assert.strictEqual(palRes.palettes[0].title, 'Lead Sheet Pack');
  assert.strictEqual(palRes.palettes[0].selected, true);

  const badPal = await global.window.ms3.loadPalette(new Uint8Array([1, 2, 3, 4]), 'corrupt.mpal');
  assert.strictEqual(badPal.ok, false, 'Corrupt .mpal should be rejected cleanly');

  // Regression: a user palette with the same filename as a site palette must override it (not duplicate it)
  const overridePrebootMpal = buildMpalArchive('Preboot Custom Edited', [
    { name: 'Swing Mark', elementXml: '<StaffText><text>Swing</text></StaffText>' },
    { name: 'Straight Mark', elementXml: '<StaffText><text>Straight</text></StaffText>' },
    { name: 'Double Time', elementXml: '<StaffText><text>Double Time</text></StaffText>' },
  ]);
  const overrideRes = await global.window.ms3.loadPalette(overridePrebootMpal, 'Custom_Preboot.mpal');
  assert.strictEqual(overrideRes.ok, true);
  assert.strictEqual(overrideRes.cells, 3);
  const prebootMatches = overrideRes.palettes.filter((p) => p.title.startsWith('Preboot Custom'));
  assert.strictEqual(
    prebootMatches.length,
    1,
    `User override of Custom_Preboot.mpal must replace site palette without duplicating it, got ${JSON.stringify(prebootMatches)}`,
  );
  assert.strictEqual(prebootMatches[0].title, 'Preboot Custom Edited');
  console.log('4. Runtime loadPalette(Lead_Sheet_Pack.mpal -> 3 cells at dock index 0), site-palette override dedup, + corrupt .mpal guard verified');

  // 5. Verify runtime loadWorkspace(.workspace), switchWorkspace('Basic'), & corrupt archive rejection
  const runtimeWs = buildWorkspaceArchive('Reviewer_Workspace', [
    {
      name: 'Reviewer Marks',
      cells: [
        { name: 'Check Rhythm', elementXml: '<StaffText><text>[Rhythm?]</text></StaffText>' },
        { name: 'Check Voicing', elementXml: '<StaffText><text>[Voicing?]</text></StaffText>' },
      ],
    },
    {
      name: 'Form Letters',
      cells: [
        { name: 'Section A', elementXml: '<RehearsalMark><text>A</text></RehearsalMark>' },
        { name: 'Section B', elementXml: '<RehearsalMark><text>B</text></RehearsalMark>' },
      ],
    },
  ]);
  const wsRes = await global.window.ms3.loadWorkspace(runtimeWs, 'Reviewer_Workspace.workspace');
  assert.strictEqual(wsRes.ok, true);
  assert.strictEqual(wsRes.workspace, 'Reviewer_Workspace');
  const wsTitles = wsRes.palettes.map((p) => p.title);
  assert(wsTitles.includes('Reviewer Marks') && wsTitles.includes('Form Letters'), `Missing workspace palettes in ${JSON.stringify(wsTitles)}`);

  const basicRes = await global.window.ms3.switchWorkspace('Basic');
  assert.strictEqual(basicRes.ok, true);
  assert.strictEqual(basicRes.workspace, 'Basic');
  const basicTitles = basicRes.palettes.map((p) => p.title);
  assert(basicTitles.includes('Clefs') && basicTitles.includes('Key Signatures'), `Expected standard Basic palettes after switchWorkspace('Basic'), got ${JSON.stringify(basicTitles)}`);
  assert.strictEqual(basicTitles[0], 'Preboot Custom Edited', 'Custom .mpal palettes should remain pinned at the top across workspace switches');
  assert.strictEqual(basicTitles[1], 'Lead Sheet Pack', 'Custom .mpal palettes should remain pinned at the top across workspace switches');

  const badWs = await global.window.ms3.loadWorkspace(new Uint8Array([0, 1, 2, 3]), 'corrupt.workspace');
  assert.strictEqual(badWs.ok, false, 'Corrupt .workspace should be rejected cleanly');
  console.log(`5. Runtime loadWorkspace(Reviewer_Workspace -> ${wsRes.palettes.length} palettes) & switchWorkspace(Basic -> ${basicRes.palettes.length} palettes) verified`);

  // 6. Verify savePalette() and setTheme() do not collide and both return valid results
  const savedPal = await global.window.ms3.savePalette('Lead Sheet Pack');
  assert.strictEqual(savedPal.ok, true, `savePalette failed: ${JSON.stringify(savedPal)}`);
  assert(savedPal.size > 0 && savedPal.filename.endsWith('.mpal'), `Unexpected savePalette output: ${savedPal.filename} (${savedPal.size} bytes)`);

  const darkRes = await global.window.ms3.setTheme('dark');
  assert.strictEqual(darkRes.ok, true, `setTheme('dark') failed: ${JSON.stringify(darkRes)}`);
  assert.strictEqual(darkRes.theme, 'dark');
  assert.strictEqual(darkRes.custom, false);
  const customRes = await global.window.ms3.setTheme('dark', {
    palette: { Window: '#1a102b', WindowText: '#f5f0ff', Highlight: '#00d4ff' },
    qss: 'QToolBar { border: 1px solid #ff2a9d; }',
  });
  assert.strictEqual(customRes.ok, true, `setTheme('dark', custom) failed: ${JSON.stringify(customRes)}`);
  assert.strictEqual(customRes.theme, 'dark');
  assert.strictEqual(customRes.custom, true);
  const lightRes = await global.window.ms3.setTheme('light');
  assert.strictEqual(lightRes.ok, true, `setTheme('light') failed: ${JSON.stringify(lightRes)}`);
  assert.strictEqual(lightRes.theme, 'light');
  assert.strictEqual(lightRes.custom, false);
  console.log(`6. Runtime savePalette(${savedPal.filename}, ${savedPal.size} bytes) & setTheme(dark/custom/light) verified`);

  // 7. Verify multi-select palettes and palette layout persistence API
  const layoutRes = await global.window.ms3.setPaletteLayout({
    dockWidth: 260,
    splitterSizes: [180, 320],
    selectedPalettes: ['Clefs', 'Key Signatures'],
  });
  assert.strictEqual(layoutRes.ok, true, `setPaletteLayout failed: ${JSON.stringify(layoutRes)}`);
  assert(
    Array.isArray(layoutRes.selectedPalettes) &&
      layoutRes.selectedPalettes.includes('Clefs') &&
      layoutRes.selectedPalettes.includes('Key Signatures'),
    `Expected both Clefs and Key Signatures selected, got ${JSON.stringify(layoutRes.selectedPalettes)}`,
  );
  const gotLayout = await global.window.ms3.getPaletteLayout();
  assert.strictEqual(gotLayout.ok, true);
  assert.strictEqual(gotLayout.selectedPalettes.length, 2);
  console.log(`7. Multi-select palettes (${gotLayout.selectedPalettes.join(' + ')}) & layout state API verified`);

  // 8. Verify full UI layout state API (docks, windowState, and palette layout round-trip)
  const defaultUi = await global.window.ms3.getUiLayout();
  assert.strictEqual(defaultUi.ok, true, `getUiLayout failed: ${JSON.stringify(defaultUi)}`);
  assert(typeof defaultUi.windowState === 'string' && defaultUi.windowState.length > 0, 'Expected non-empty base64 windowState');
  assert.strictEqual(defaultUi.showPalette, true);
  assert.strictEqual(defaultUi.showInspector, true);
  assert.strictEqual(defaultUi.showNavigator, false);

  const updatedUi = await global.window.ms3.setUiLayout({
    showPalette: true,
    showInspector: false,
    showNavigator: true,
    showPianoKeyboard: true,
    palette: {
      dockWidth: 250,
      selectedPalettes: ['Clefs'],
    },
  });
  assert.strictEqual(updatedUi.ok, true, `setUiLayout failed: ${JSON.stringify(updatedUi)}`);
  assert.strictEqual(updatedUi.showInspector, false, 'Expected Inspector hidden after setUiLayout');
  assert.strictEqual(updatedUi.showNavigator, true, 'Expected Navigator shown after setUiLayout');
  assert.strictEqual(updatedUi.showPianoKeyboard, true, 'Expected Piano Keyboard shown after setUiLayout');
  assert.deepStrictEqual(updatedUi.palette.selectedPalettes, ['Clefs']);

  const restoredUi = await global.window.ms3.setUiLayout(defaultUi);
  assert.strictEqual(restoredUi.ok, true);
  assert.strictEqual(restoredUi.showInspector, true, 'Expected Inspector restored to default');
  assert.strictEqual(restoredUi.showNavigator, false, 'Expected Navigator restored to default');
  assert.strictEqual(restoredUi.showPianoKeyboard, false, 'Expected Piano Keyboard restored to default');
  console.log('8. Full UI layout state API (getUiLayout / setUiLayout docks + windowState + palette) verified');

  console.log('ALL CUSTOMIZATION VERIFICATIONS PASSED!');
  process.exit(0);
})().catch((err) => {
  console.error('CUSTOMIZATION VERIFICATION FAILED:', err);
  process.exit(1);
});
