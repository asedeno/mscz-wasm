# MuseScore Studio 4.5.2 (Native Single-Threaded WebAssembly)

Reproducible build recipes, patches, static Qt 6 headless QPA plugin, Node.js
CLI/daemon wrappers, and verification suites for compiling **MuseScore Studio
`v4.5.2`** to **native single-threaded WebAssembly** (Qt `6.10.2`
`wasm_singlethread` + Emscripten `4.0.7`).

Produces two targets from the same patched `v4.5.2` source tree:

1. **Headless Node.js CLI & Scale-to-Zero Render Daemon (`out-cli/`)**
   - `mscore-cli.wasm` (~45 MiB, `-g0 -Os`, self-contained with all 28 embedded
     fonts + `share/styles/*` + `share/instruments/*` via `wasm_share.qrc` — no
     `.data` file).
   - Static MIT-licensed Qt 6 headless raster QPA (`../../shared/qheadless/`)
     using `QFreeTypeFontDatabase` directly from `libQt6Gui.a`.
   - `mscore-cli` wrapper and pure-`MEMFS` streaming HTTP/UDS `mscore-daemon`
     (`POST /render` streaming `.mscz` in → POSIX.1-2001 PAX `.tar` out, native
     zlib-9 8-bit grayscale PNG `color_type = 0 / 3`, vector `%PDF-1.4`,
     SVG, `meta.json`).
   - Idle coordinator RAM ~24 MB when scaled to zero (`--min-workers 0
     --idle-timeout-s <N>`), 0.0 MiB Wasm heap drift across 12-job multi-part
     soak tests.

2. **Interactive Browser GUI + WebAudio Playback (`out-web/`)**
   - `MuseScoreStudio.wasm` (~61 MiB, `-g0 -Os`, single-threaded — no
     `COOP`/`COEP` headers required).
   - Backport of `4.6.5` `appshell_web` + `webbridge`, wired with `File → New /
     Open / Save`, `PlaybackToolBar`, `NoteInputBar`, `Palettes / Layout /
     Properties`, and JS load/save hooks (`muapi.loadScoreData(bytes)`, `await
     muapi.saveScoreData()`, plus iframe `postMessage` `ms45:ready` /
     `ms45:load` / `ms45:save` / `ms45:saved`).
   - In-process `v4.5.2` `AudioEngine` + `FluidSynth 2.3.3` + Emscripten
     `libogg`/`libvorbis` SF3 decoding + scheduled `AudioBufferSourceNode`
     `WebAudioDriver`. Prefetches `sound/MS Basic.sf3` in parallel with Wasm
     startup.

---

## Building

From the repository root (auto-detects Podman, Docker, or native toolchain and
fetches upstream `v4.5.2` into `./build/4.5.2`):

```bash
./scripts/build-version.sh 4.5.2
```

Environment toggles for `build.sh`:

- `BUILD_CLI=1|0` (default `1`) — build `wasm-cli` (`out-cli/`)
- `BUILD_WEB=1|0` (default `1`) — build `app-web` (`out-web/`)
- `MUSE_WEB_ENABLE_AUDIO=ON|OFF` (default `ON`) — FluidSynth + WebAudio in
  `app-web`
- `JOBS=<N>` — parallel Ninja jobs (defaults to `nproc --all`)

---

## Wasm Sources & Patch Breakdown

Wasm C++/QML modules, web host assets, and daemon entrypoint:

- [`wasm-src/appshell_web/`](wasm-src/appshell_web/): WebAssembly `app-web`
  AppShell module (`AppWindow.qml`, `Main.qml`, `AppMenuBar.qml`,
  `NotationFrame.qml`, `AppMenuModel`, `NavigableAppMenuModel`,
  `StartupScenario`).
- [`wasm-src/webbridge/`](wasm-src/webbridge/): Emscripten `WebApi` /
  `WebInteractive` bridge (score load/save, live theme overrides, custom
  palettes, WebAudio startup, soundfont reload).
- [`web/`](web/): Static browser host (`index.html`, `viewer.html`,
  `distr/{muapi.js,muimpl.js,qtloader.js}`), supporting `?assets=`, `?v=`,
  `?soundfont=`, `?palette=`, `?theme=`, and `?score=`.
- [`cli/wasm_share.qrc.in`](cli/wasm_share.qrc.in): Qt resource manifest
  embedding `share/styles/*` and `share/instruments/*` into the Wasm binary.
- [`../../shared/ms4-wasm/wasm_cli_daemon.cpp`](../../shared/ms4-wasm/wasm_cli_daemon.cpp):
  Shared `GPL-3.0-only` MEMFS render daemon entrypoint (used by both 4.5.2 and
  4.7.8).

Patches applied to `v4.5.2`:

- [`patches/01-qt610-wasm-compat.patch`](patches/01-qt610-wasm-compat.patch):
  Qt 6.10 / Emscripten 4.0.7 CMake & platform fixes (`QProcess`, `ExampleView`,
  `SpecialCharactersDialog`, `ToursServiceStub`, `HarfBuzz` `muse_deps/legacy`
  URL, `SetupQt6.cmake`, `concurrent.h`).
- [`patches/02-native-grayscale-png.patch`](patches/02-native-grayscale-png.patch):
  64-MP raster guard and Qt-native grayscale (`Format_Grayscale8` /
  `Format_Indexed8` + `tRNS`, zlib-9) PNG export (`pngwriter.cpp`).
- [`patches/03-wasm-cli-and-app-web-wiring.patch`](patches/03-wasm-cli-and-app-web-wiring.patch):
  `wasm-cli` and `app-web` CMake configurations, external `wasm-src/` &
  `shared/ms4-wasm/` wiring, `AppFactory`/`GuiApp`/`main.cpp` integration, and
  converter single-load part export + duplicate part-name disambiguation.
- [`patches/04-project-wasm-save-and-open.patch`](patches/04-project-wasm-save-and-open.patch):
  `INotationProject::saveComplited()`, in-place Wasm `openProject()` /
  `SaveMode::Save` interception, `File → New…` current-score close prompt, and
  auto-opening all part tabs on load.
- [`patches/05-wasm-webaudio-fluidsynth.patch`](patches/05-wasm-webaudio-fluidsynth.patch):
  Single-threaded `AudioThread`, `TaskScheduler`, `AudioSanitizer`,
  `AudioBufferSourceNode` `WebAudioDriver`, and FluidSynth
  `EXTERN_VORBIS_SUPPORT` SF3 decoder + null-safe `midiOutPort()`.
- [`patches/06-web-ui-and-runtime-fixes.patch`](patches/06-web-ui-and-runtime-fixes.patch):
  `Braille`/`Workspace` stub `Q_INIT_RESOURCE`, `extensionsProvider()` null
  guards, `MenuMetrics`/`StyledMenu`/`DialogView`/`PopupViewCloseController`,
  `GraphicsApiProvider`, and `InteractiveProvider` fixes.
- [`patches/07-wasm-wheel-zoom-steps.patch`](patches/07-wasm-wheel-zoom-steps.patch):
  Finer browser trackpad/wheel zoom step scaling (`notationviewinputcontroller.cpp`).

---

## Usage

### Headless CLI

```bash
./out-cli/mscore-cli --version
./out-cli/mscore-cli --grayscale -r 300 -o score.png input.mscz
./out-cli/mscore-cli -o score.pdf input.mscz
./out-cli/mscore-cli --grayscale -r 300 -j job.json
```

### Pure-`MEMFS` Streaming Render Daemon

```bash
../../orchestrator/mscore-daemon \
  --engine 4.5.2=./out-cli \
  --unix-socket /run/mscore-4.5.2.sock \
  --workers 2 \
  --min-workers 0 \
  --idle-timeout-s 60

curl --unix-socket /run/mscore-4.5.2.sock http://localhost/status
curl --unix-socket /run/mscore-4.5.2.sock \
  -X POST --data-binary @score.mscz \
  'http://localhost/render?formats=png,pdf,svg,metajson&dpi=300&grayscale=1&transparent=0&scope=parts' \
  -o rendered.tar
```

### Interactive Browser Host

Serve `out-web/` from any static HTTP server (no `COOP`/`COEP` headers
required):

```bash
python3 -m http.server 8080 --bind 127.0.0.1 -d ./build/4.5.2/out-web
# Open http://127.0.0.1:8080/viewer.html and use File → Open…, or append
# ?score=<url> to fetch a .mscz served over HTTP (same-origin or CORS-enabled).
```

JS & iframe integration hooks on `viewer.html`:

- Direct JS: `window.muapi.loadScoreData(uint8Array)`,
  `await window.muapi.saveScoreData(timeoutMs)`,
  `window.muapi.startAudioProcessing()`,
  `window.muapi.installSoundFont(name, uint8Array)`.
- Cross-window `postMessage`: receives `{ type: 'ms45:load', data: ArrayBuffer }`
  and `{ type: 'ms45:save', requestId }`; emits `{ type: 'ms45:ready', version:
  '4.5.2' }` and `{ type: 'ms45:saved', requestId?, data: ArrayBuffer }`.

---

## Verification

```bash
node versions/4.5.2/verify/verify_cli.cjs
node versions/4.5.2/verify/verify_daemon.cjs
```

---

## Licensing

- Patches (`patches/*.patch`), Wasm C++/QML modules (`wasm-src/`), the shared
  daemon entrypoint (`../../shared/ms4-wasm/`), `web/` (`viewer.html`,
  `index.html`, `distr/{muapi.js,muimpl.js,qtloader.js}` — with `qtloader.js`
  Copyright (C) The Qt Company Ltd.), and combined WebAssembly binaries
  (`MuseScoreStudio.wasm`, `mscore-cli.wasm`) are distributed under
  **`GPL-3.0-only`** (`LICENSE.GPL`).
- Standalone tooling in this directory (`build.sh`, `cli/`,
  `notices/generate_notices.py`, `verify/*.cjs`) and the shared QPA plugin
  (`../../shared/qheadless/`) are **`MIT`**-licensed (`LICENSE.MIT`).
- `notices/generate_notices.py` writes `LICENSE.GPL`, `LICENSE.MIT`, and
  `THIRD_PARTY_NOTICES.txt` (font licenses, `MS Basic.sf3`, and linked
  third-party attributions) into each output directory.
