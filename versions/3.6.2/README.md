# MuseScore 3.6.2 (Native Pure-`QWidget` WebAssembly)

Native single-threaded WebAssembly build of **MuseScore 3.6.2** (`v3.6.2`,
commit `3543170`) running on **Qt 5.15.15** (`qtbase` + `qtsvg`, `GPL-2`) + a
clean-room **`MIT`-licensed HTML5 Canvas 2D QPA plugin (`qcanvas2d`)**, built
with **Emscripten `4.0.7`**. Produces three execution targets from one unified
source tree:

- **`mscore`** (`-sASYNCIFY=1`, browser interactive pure-`QWidget` UI +
  WebAudio playback, `36.4 MiB` `.wasm`, requires no `COOP`/`COEP` headers)
- **`mscore-cli`** (fast non-Asyncify `NODEFS` Node.js CLI binary, `26.2 MiB`
  `.wasm`, with native 8-bit grayscale/gray+alpha PNG + vector `QPdfWriter` PDF
  batch rendering, eliminating `Xvfb`, AppImage/PAF extraction, and
  post-process grayscale conversion)
- **`mscore-daemon`** (100% pure-`MEMFS` stream-in / POSIX.1-2001 PAX `.tar`
  stream-out HTTP/1.1 render daemon over Unix domain socket + optional TCP,
  using OS-process-isolated workers with demand-driven scale-to-zero idle
  eviction: `~20–33 MB` idle RAM, zero host filesystem mounts inside
  Wasm workers)

## License Architecture (`GPL-2.0-only` Combined Binaries + `MIT` Tooling)

Designed for **public binary distribution** while allowing all net-new
standalone components to be reused across MuseScore 3.x (`GPL-2.0-only`),
MuseScore 4.x (`GPL-3.0-only`), and host web applications:

1. **MuseScore 3.6.2 (`v3.6.2`) & Derivative Patches (`patches/*.patch`):**
   Upstream `GPL-2.0-only`. The combined linked `.wasm` binaries
   (`mscore.wasm`, `mscore-cli.wasm`) are distributed under **`GPL-2.0-only`**
   (`LICENSE.GPL`).
   - Patches against upstream MuseScore 3.6.2 (`patches/02`–`11`, including
     `wasmaudio.{h,cpp}`, `wasm_bridge.cpp`, and `palettewidget.{h,cpp}`) are
     `GPL-2.0-only`.
2. **Net-New Standalone Components (`LICENSE.MIT`,
   `SPDX-License-Identifier: MIT`):**
   - `qcanvas2d/*` — Clean-room HTML5 Canvas 2D / headless raster QPA plugin
     (`libqcanvas2d.a`).
   - `cli/mscore-cli` — Node.js CLI wrapper.
   - `web/index.html` — Host web shell and `Module.preRun` font loader.
   - `notices/generate_notices.py`, `build.sh`, and `verify/*.cjs`.
3. **Qt 5.15.15 (`qtbase` `5.15.15+dfsg` + `qtsvg` `5.15.15`):**
   - `qtbase/src/plugins/platforms/wasm/*` (`GPL-3` only) is **physically
     deleted (`rm -rf`)** before configuring Qt.
   - All linked Qt runtime libraries (`Qt5Core`, `Qt5Gui`, `Qt5Widgets`,
     `Qt5Xml`, `Qt5Network`, `Qt5Svg`, `Qt5FontDatabaseSupport`,
     imageformat/icon plugins, and bundled
     `zlib`/`libpng`/`libjpeg`/`freetype`/`harfbuzz`/`pcre2`) are licensed
     under `LGPL-3 or GPL-2` (or permissive `BSD`/`MIT`/`FTL`/`Zlib`), elected
     under **`GPL-2`**.
   - `QtQml` / `QtQuick` / WebGL are completely omitted; the QML docked palette
     is replaced by a pure-`QWidget` docked `PaletteWidget` (`QDockWidget` +
     `Ms::PaletteScrollArea`).
4. **Standalone Aggregated `GPL-3.0+ WITH Font-exception` Fonts
   (`out/fonts/`):**
   - Upstream MuseScore 3.6.2 ships six `GPL-3.0+ WITH Font-exception` `.ttf`
     files (`FreeSans.ttf`, `FreeSerif*.ttf`, and `mscore/mscore.ttf` /
     `Emmentaler-20`, required for legacy pre-3.6 score layout parity).
   - Rather than compiling those `.ttf` files into `.qrc` C++ byte arrays
     inside `mscore.wasm` / `mscore-cli.wasm`, our build **unbundles all six
     fonts** into standalone unmodified `.ttf` files under `out/fonts/`
     (alongside `out/fonts/COPYING.FONT-EXCEPTION.txt`), staged read-only into
     `MEMFS` `/usr/share/mscore-3.6/fonts/` at startup (reducing each `.wasm`
     binary by ~6.7 MiB and keeping `GPL-3.0` fonts separate from the
     `GPL-2.0-only` binary). Keep staged fonts mounted for the lifetime of the
     process: Qt 5.15 and `Emmentaler` re-open POSIX font paths lazily for new
     pixel sizes and PDF glyph subsetting.
5. **Complete Open-Font & Third-Party Attribution
   (`out/THIRD_PARTY_NOTICES.txt`):**
   - Generated automatically by `notices/generate_notices.py`, bundling the
     full `SIL Open Font License 1.1` text and upstream copyright notices for
     `Leland`, `Edwin`, `Bravura`, `Petaluma`, `Gootville`, `MuseJazz`,
     `Campania`, `MScoreText`, `MScoreBC`, and `MScoreTabulature`, plus
     `FluidR3Mono_GM.sf3` (`MIT`), Xiph `libogg`/`libvorbis` (`BSD-3-Clause`),
     BeatRoot/dtl/diff_match_patch, and Qt 5.15 notices.

## Architecture & Security Highlights

- **Single Asyncify Suspension Point (`qcanvas2d_js_wait`):**
  `QCanvas2dEventDispatcher::processEvents()` suspends the Wasm stack in
  `EM_ASYNC_JS` until a browser DOM event, Qt timer deadline, or `window.ms3`
  command arrives. Nested modal loops (`QMenu::exec()`, `QMessageBox::exec()`,
  `EditStyle::exec()`, `BreaksDialog::exec()`) work out-of-the-box with
  unmodified MuseScore 3.6.2 dialog code.
- **Hardened `qcanvas2d` Input, Clipboard & Drag-and-Drop:**
  - Implements `QPlatformIntegration::possibleKeys()` +
    `handleExtendedKeyEvent()` with physical DOM `code` mapping so shifted
    punctuation (`+`, `<`, `>`, `{`, `}`), `Ctrl++`/`Ctrl+=`, `Shift+0..9`,
    macOS `Option+1..9`, and non-Latin keyboard layouts resolve shortcuts
    accurately.
  - Uses Qt's `QSimpleDrag` so palette-to-score drag-and-drop works end-to-end,
    while preserving internal rich MuseScore `QMimeData` across `Ctrl+C` /
    `Ctrl+V` unless the user switches focus outside the browser tab.
- **Hardware-Sample-Rate WebAudio (`WasmAudioDriver`):** Synchronizes
  `MScore::sampleRate` and `FluidS::Fluid::setSampleRate()` to the browser's
  actual `AudioContext.sampleRate` (`44.1` / `48` / `96 kHz`), tracks queued
  frames via monotonic counters across `flushEpoch` seeks, and streams
  `sound/MuseScore_General.sf3` (`22.6 MiB`) asynchronously after UI boot.
- **Headless `NODEFS` CLI (`mscore-cli`) + Native Grayscale/Gray+Alpha PNG &
  Vector PDF:**
  - Links `mscore-cli.{js,wasm,data}` **without `-sASYNCIFY`** (`26.2 MiB`,
    `-O2 -sINITIAL_MEMORY=33554432 -sMAXIMUM_MEMORY=1073741824
    -sSTACK_OVERFLOW_CHECK=2`).
  - Supports **native 1-channel 8-bit grayscale PNG** (`PNG_COLOR_TYPE_GRAY`,
    `color_type = 0`, via `--grayscale --opaque` or `MuseScore3.ini`
    `png\useGrayscale=true` + `png\useTransparency=false`), **8-bit indexed
    black-ink alpha ramp** (`color_type = 3`, via `--grayscale` with
    transparency), and **native 2-channel 8-bit grayscale+alpha PNG**
    (`PNG_COLOR_TYPE_GRAY_ALPHA`, `color_type = 4`, whenever a score contains
    colored markings with `grayscale + transparent`), compressed at `zlib`
    `Z_BEST_COMPRESSION` (`level = 9`, `Z_FILTERED`).
  - Supports **vector PDF export** (`%PDF-1.4` with embedded subset fonts) via
    `<QtGui/QPdfWriter>`.
- **Pure-`MEMFS` Stream-Only Scale-to-Zero Render Daemon (`mscore-daemon`) +
  Flat Memory Profile:**
  - Spawns OS-isolated child worker processes over binary fd-3/fd-4 pipes with
    `--min-workers 0 --idle-timeout-s 60` by default: idles at **`~20–33 MB`
    RAM**, boots only as many workers as concurrent requests require
    (`~350–415 ms` cold wake), keeps them warm across bursts, and returns
    **100% of worker RAM** to the OS upon idle timeout.
  - Workers run 100% inside isolated in-memory `MEMFS` (zero `NODEFS` host
    mounts; zero-copy `FS.createDataFile(..., canOwn=true)` font staging kept
    permanently mounted for lazy FreeType/`Emmentaler` loads; external
    `<Image>` / style file reads blocked in `MScore::noGui`; `qzip` bounded
    incremental `inflate()` capped at `128 MiB`; PNG raster allocation capped
    at `64 MP`; HTML recursion capped).
  - Fixes upstream MuseScore 3.6.2's `MasterScore::_movements` (`UndoStack` +
    master `Page*`) and `Score::~Score()` excerpt `_pages` memory leaks
    (`+0.0 MB` Wasm linear heap growth across 25 consecutive 7-part PNG+PDF
    renders).
  - Disambiguates colliding part titles (`Part`, `Part_2`, ...) and emits
    POSIX.1-2001 PAX (`'x'`) extended tar headers so arbitrary UTF-8 and
    >100-byte part filenames round-trip losslessly into Python
    `tarfile.open(fileobj=resp, mode="r|*")`.

## Directory Layout

- `LICENSE.GPL` / `LICENSE.MIT` — License texts for the combined GPL-2.0-only
  binaries and MIT standalone components.
- `build.sh` — Idempotently applies `patches/*.patch` onto `v3.6.2`, builds
  `libqcanvas2d.a`, `mscore`, and `mscore-cli`, and runs
  `notices/generate_notices.py` to populate `/build/out`.
- `notices/generate_notices.py` — Stages unbundled `out/fonts/*.ttf` +
  `COPYING.FONT-EXCEPTION.txt`, `LICENSE.GPL`, `LICENSE.MIT`, and
  `THIRD_PARTY_NOTICES.txt`.
- `cli/mscore-cli` — Drop-in executable Node.js CLI wrapper (`--job` batch
  compatible).
- `qcanvas2d/` — Clean-room `MIT`-licensed HTML5 Canvas 2D / headless raster
  QPA plugin (`libqcanvas2d.a`).
- `qt-patches/01-qtbase-5.15.15-emscripten4-gpl2.patch` — Adapts Qt 5.15.15
  `wasm-emscripten` to Emscripten `4.0.7` / Clang 20.
- `patches/`
  - `01-dtl-gcc14-const.patch` — `const` comparator fix in `thirdparty/dtl`.
  - `02-inspector-cache-and-stylesheet.patch` — Inspector UX caching &
    stylesheet cleanups.
  - `03-wasm-build-and-qwidget-port.patch` — Core Emscripten/Qt 5.15
    pure-`QWidget` build setup, non-QML/non-network stubs, and unbundled
    `GPL-3` font fallback.
  - `04-qwidget-palette-and-shortcuts.patch` — Pure-`QWidget` `PaletteWidget`
    (`.mpal` + `PaletteWorkspace` `.workspace` support) and three-tier
    `shortcuts.xml` layering.
  - `05-wasm-webaudio.patch` — `WasmAudioDriver`, FluidSynth `.sf3` Ogg Vorbis
    decoding, and `Seq` integration.
  - `06-wasm-js-bridge.patch` — Zero-reentrancy `window.ms3` JavaScript bridge
    (`mscore/wasm_bridge.cpp`).
  - `07-security-hardening-and-zip-stored.patch` — `qzip` `ZIP_STORED` +
    128 MiB bounded inflate, `noGui` external file-read blocking, and
    `Score::~Score()` leak fix.
  - `08-native-grayscale-png-and-pdf.patch` — Native `color_type = 0 / 3 / 4`
    grayscale PNGs, >64 MP raster guard, and `QPdfWriter` vector PDF export.
  - `09-headless-cli-daemon.patch` — `ms3_daemon_run_job` daemon entrypoint,
    `destroyConverterScore` leak fix, and headless CLI flags.
  - `10-wasm-theme-sync.patch` — Live light/dark theme switching via
    `window.ms3.setTheme('dark' | 'light')`.
  - `16-wasm-custom-theme.patch` — Optional custom `QPalette` color-role and
    Qt stylesheet (`qss`) overrides via `window.ms3.setTheme(theme, custom)`
    and `postMessage({ type: 'mscz:setTheme', theme, custom })`.
  - `17-wasm-wheel-zoom-steps.patch` — Normalizes `Ctrl+wheel` zoom steps in
    `ScoreView::wheelEvent` using `angleDelta / 120` instead of
    `pixelDelta / PIXELSSTEPSFACTOR` under Wasm, matching 4.5.2 and 4.7.8.
  - `11-wasm-menu-and-file-hooks.patch` — Wires `File → Open…`, `File → Save`,
    `View → Full Screen` (`Ctrl+U`), and `Image Capture` (`fotomode` PNG
    download and `navigator.clipboard.write` copy) to browser/host APIs, hides
    the Feedback toolbar, and prunes unsupported desktop-only
    File/Format/Help menu items.
- `web/index.html` — Host web shell wrapping `<canvas id="qtcanvas">`,
  `Module.preRun` font & customization staging (`window.MS3_CONFIG` + URL query
  params), and `window.ms3`.
- `verify/` — Automated Node.js verification & adversarial regression suites
  (`verify_web.cjs`, `verify_audio.cjs`, `verify_customizations.cjs`,
  `verify_cli.cjs`, `verify_daemon.cjs`).

## Rebuilding

From the repository root (auto-detects Podman, Docker, or native toolchain and
fetches upstream `v3.6.2` into `./build/3.6.2`):

```bash
./scripts/build-version.sh 3.6.2
```

## Custom Shortcuts (`shortcuts.xml`), Palettes (`.mpal`), and Workspaces

The interactive browser build (`mscore`) natively supports all three MuseScore
3.6 customization formats — both **pre-staged before boot** (zero post-boot
flicker) and **dynamically at runtime** via `window.ms3`:

### 1. Declarative Pre-Boot Configuration (`window.MS3_CONFIG` or URL Params)

Define `window.MS3_CONFIG` before loading `index.html`'s module script (e.g.,
from a server template), or pass query parameters directly on the iframe/page
URL:

```html
<script>
  window.MS3_CONFIG = {
    embed: true,                                      // hides standalone #topbar (same as ?embed=1)
    scoreUrl: '/api/scores/42/latest.mscz',           // auto-opens score (same as ?score=...)
    shortcutsUrl: '/static/custom/shortcuts.xml',     // site-wide default shortcuts (same as ?shortcuts=...)
    userShortcutsXml: localStorage.getItem('ms3.sc'), // optional per-user XML override (applied over shortcutsUrl)
    paletteUrls: [                                    // pinned at top of Palettes dock (same as repeatable ?palette=...)
      '/static/custom/Lead_Sheet.mpal',
      '/static/custom/Chords.mpal',
    ],
    workspaceUrl: '/static/custom/Review.workspace',  // auto-activated on boot (same as ?workspace=...)
  };
</script>
```

URL query parameter equivalents on `index.html`:

- `?shortcuts=/path/to/shortcuts.xml`
- `?palette=/path/to/Pack1.mpal&palette=/path/to/Pack2.mpal` (repeatable)
- `?workspace=/path/to/Review.workspace`
- `?score=/path/to/sheet.mscz&embed=1`

### 2. Three-Tier `shortcuts.xml` Precedence & Partial Override Support

`Shortcut::load()` layers shortcuts cleanly from lowest to highest priority:

1. Built-in MuseScore 3.6.2 defaults (`:/data/shortcuts.xml`)
2. Site-wide community defaults staged at
   `/usr/share/mscore-3.6/shortcuts/shortcuts.xml`
3. Per-user overrides staged at
   `/home/web_user/.local/share/MuseScore/MuseScore3/shortcuts.xml`

Both **full** `shortcuts.xml` exports (from MuseScore *Edit -> Preferences ->
Shortcuts -> Save*) and **minimal partial**
`<Shortcuts><SC>...</SC></Shortcuts>` override snippets work seamlessly; any
overlapping-state default action holding a rebound key is automatically unbound
so Qt never hits an ambiguous-shortcut conflict.

### 3. Live Runtime `window.ms3` Customization APIs

```javascript
// Keyboard shortcuts (accepts UTF-8 XML string, Uint8Array, or ArrayBuffer):
await window.ms3.loadShortcuts(xmlStringOrBytes); // -> { ok, path, loadedEntries, customShortcuts }
const { ok, data } = await window.ms3.saveShortcuts(); // -> Uint8Array of full shortcuts.xml (e.g. persist to localStorage / user profile)
await window.ms3.resetShortcuts();                // -> resets to site-wide shortcuts.xml (if staged) or built-in defaults
await window.ms3.getShortcut('note-input');       // -> { ok, action, keys, activeKeys, display }

// Standalone .mpal palettes (supports both MS 3.3-3.6 PalettePanel .mpal and legacy MS 2.x/3.0 .mpal):
const pal = await window.ms3.loadPalette(mpalUint8Array, 'Lead_Sheet.mpal');
// -> { ok: true, name: 'Lead Sheet', cells: 12, palettes: [...] } (pinned & selected at dock index 0)

// Full .workspace archives (palettes, toolbars, menus, local preferences, GUI state):
const ws = await window.ms3.loadWorkspace(workspaceUint8Array, 'Review.workspace');
// -> { ok: true, workspace: 'Review', workspaces: ['Basic', 'Advanced', 'Review'], palettes: [...] }
await window.ms3.switchWorkspace('Basic');        // switch between Basic, Advanced, or any loaded workspace
const info = await window.ms3.getPalettes();      // inspect active workspace & all docked palettes
```

## Headless CLI Usage (`mscore-cli`)

```bash
# Single-score native opaque 1-channel 8-bit grayscale PNG (color_type=0) or vector PDF export
./build/3.6.2/out/mscore-cli -r 144 --grayscale --opaque --no-midi --no-synthesizer --no-webview -o page.png score.mscz
./build/3.6.2/out/mscore-cli --no-midi --no-synthesizer --no-webview -o score.pdf score.mscz

# Batch --job rendering (zero Xvfb required)
./build/3.6.2/out/mscore-cli \
  --job job.json \
  --image-resolution 144 \
  --config-folder ./config \
  --no-midi --no-synthesizer --no-webview
```

## Headless Pure-`MEMFS` Stream-Only Render Daemon (`orchestrator/mscore-daemon`)

```bash
# Start scale-to-zero orchestrator serving 3.6.2 on Unix domain socket:
./orchestrator/mscore-daemon \
  --engine 3.6.2=./build/3.6.2/out \
  --unix-socket /tmp/mscore-wasm.sock \
  --listen 127.0.0.1:8091 \
  --workers 2 \
  --min-workers 0 \
  --idle-timeout-s 60

# Status / worker pool metrics:
curl --unix-socket /tmp/mscore-wasm.sock http://localhost/status

# Stream .mscz (standard deflate or zero-compression ZIP_STORED) in -> stream PAX/ustar .tar out:
curl --unix-socket /tmp/mscore-wasm.sock -sS -X POST \
  --data-binary @score.mscz \
  "http://localhost/render?formats=png,pdf&dpi=144&grayscale=1" | tar -tv
```

Query parameters on `POST /render` (parts-only by default):

- `formats`: comma-separated list (default `png`, accepts `png`, `pdf`, `svg`,
  `metajson`)
- `dpi`: PNG resolution (`36..1200`, default `144`)
- `grayscale`: `1` (default — native 8-bit `color_type=0` when opaque,
  `color_type=3` / `color_type=4` when transparent) or `0`
- `transparent`: `0` (default) or `1`
- `scope`: `parts` (default — renders only part excerpts, never the full score;
  also accepts `full` or `both`)
- `timeout_ms`: optional per-request timeout cap (clamped to
  `--job-timeout-ms`)

## Build Outputs (`build/3.6.2/out/`)

- `mscore.wasm`: **36.4 MiB raw** — interactive Asyncify browser build (`zero
  GPL-3.0 bytes`).
- `mscore.js` + `mscore.data`: **160 KB** + **2.88 MiB** (`share/styles/*`,
  `share/templates/*`, `Basic.workspace`, `Advanced.workspace`,
  `languages.xml`).
- `mscore-cli` + `mscore-cli.js` + `mscore-cli.wasm` + `mscore-cli.data`:
  **4.0 KB** CLI wrapper + **157 KB** JS + **26.2 MiB** non-Asyncify Wasm +
  **460 KB** preloaded styles/workspaces (`~160 ms` cold `--version`).
- `fonts/`: **6 standalone aggregated `.ttf` files** (`FreeSans.ttf`,
  `FreeSerif*.ttf`, `mscore/mscore.ttf`) + `COPYING.FONT-EXCEPTION.txt`.
- `LICENSE.GPL`, `LICENSE.MIT`, `THIRD_PARTY_NOTICES.txt`: Full distribution
  license notices.
- `sound/MuseScore_General.sf3`: **22.6 MiB** (`MIT`-licensed
  `FluidR3Mono_GM.sf3`).
- `index.html`: **13 KB** (`MIT`-licensed web host shell).
