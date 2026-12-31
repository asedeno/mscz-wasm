# MuseScore Studio 4.7.8 (`app-web` & Headless CLI WebAssembly)

Native single-threaded WebAssembly build of **MuseScore Studio 4.7.8**
(`v4.7.8`) producing both the interactive browser editor (`out-web/`,
`MUSESCORE_BUILD_CONFIGURATION=app-web` + `MuseAudio`) and the headless Node.js
CLI/daemon (`out-cli/`, using the static MIT Qt 6 headless QPA in
`../../shared/qheadless/`).

## Build Environment

Uses the shared `qt6-wasm` toolchain (`toolchains/qt6-wasm/Containerfile`):

- Base: `docker.io/library/debian:trixie` (`cmake 3.31.6`, `ninja 1.12.1`,
  `ccache`)
- Qt `6.10.2` via `aqtinstall`:
  - Host tools: `linux desktop 6.10.2 linux_gcc_64` (`qt5compat`,
    `qtshadertools`)
  - Target: `all_os wasm 6.10.2 wasm_singlethread` (`qt5compat`,
    `qtshadertools`)
- Emscripten SDK `4.0.7`
- Host runtime libs for Qt `qsb`: `libegl1`, `libopengl0`, `libgles2`

## Wasm Sources & Web Assets (`web/`, `cli/`, `../../shared/ms4-wasm/`)

- `../../shared/ms4-wasm/wasm_cli_daemon.cpp` (`GPL-3.0-only`) — Shared
  persistent pure-MEMFS headless render daemon entrypoint for MuseScore 4.x.
- `cli/wasm_share.qrc.in` — Qt resource template for embedded styles and
  instruments configured out-of-tree by CMake.
- `web/` (`viewer.html`, `distr/{muapi.js,muimpl.js,audiodriver.js}`) — Host
  browser shell and JS/AudioWorklet wrappers overlaid into `out-web/` by
  `build.sh` (including `?assets=` / `?v=` / `?soundfont=` / `?palette=` /
  `?theme=` support and `MuseAudio.js` preload alignment).

## Patches (`patches/`)

Patches applied idempotently by `build.sh` on top of `v4.7.8` (all
`GPL-3.0-only`):

- [`01-app-web-build-and-runtime-fixes.patch`](patches/01-app-web-build-and-runtime-fixes.patch):
  Fixes 4.7 `app-web` compile/link drift, ODR includes (`appfactory.cpp` /
  `guiapp.h`), drops unused `NotationPageModel`, fixes runtime crashes
  (`ConvertFileToScoreService`, `GuiApp::setupNewContext`, `StartupScenario`,
  `AppMenuBar.qml`), and updates `File → New…`/`Open…`/`Save`/`Parts…` &
  `Format → Load/Save style…` menus.
- [`02-museaudio-wasm-fixes.patch`](patches/02-museaudio-wasm-fixes.patch):
  Fixes `MuseAudio` `NO_QT_SUPPORT` build and `AudioWorklet` runtime.
- [`03-wasm-cli-and-daemon-wiring.patch`](patches/03-wasm-cli-and-daemon-wiring.patch):
  Headless `wasm-cli` CMake target wiring `shared/ms4-wasm/wasm_cli_daemon.cpp`
  and `cli/wasm_share.qrc.in`, plus `ConverterController` part-name
  disambiguation and `QPixmapCache::clear()`.
- [`04-native-grayscale-png.patch`](patches/04-native-grayscale-png.patch):
  64-MP raster OOM cap and Qt-native 8-bit grayscale (`color_type = 0`) /
  indexed black-ink alpha (`color_type = 3` + `tRNS`) PNG export via
  `QImage::save(..., "png", 0)`.
- [`05-wasm-webapi-extensions.patch`](patches/05-wasm-webapi-extensions.patch):
  `WebApi` extensions for `save()`, unified `setTheme(dark, overridesJson)`
  using `ThemeConverter::fromMap()`, and custom `.mpal` palette management.
- [`06-wasm-global-edit-shortcuts.patch`](patches/06-wasm-global-edit-shortcuts.patch):
  Registers global edit shortcuts (`copy`, `cut`, `paste`, `undo`, `redo`,
  `delete`, `cancel`) in `src/web/appshell/`.
- [`07-wasm-responsive-mobile-layout.patch`](patches/07-wasm-responsive-mobile-layout.patch):
  Responsive top bar (`Main.qml`) and collapsible drawer sidebar
  (`NotationFrame.qml`).
- [`08-wasm-style-zoom-and-mpal-compat.patch`](patches/08-wasm-style-zoom-and-mpal-compat.patch):
  Async `loadStyle()` / browser-download `saveStyle()`, Wasm `Ctrl+wheel` zoom
  step normalization, and pre-4.0 `.mpal` `Read400` fallback.

## Building

From the repository root (auto-detects Podman, Docker, or native toolchain and
fetches upstream `v4.7.8` into `./build/4.7.8`):

```bash
./scripts/build-version.sh 4.7.8
```

## Serving Locally

Serve `out-web/` from any static HTTP server (no `COOP`/`COEP` headers
required):

```bash
python3 -m http.server 8088 --bind 127.0.0.1 -d ./build/4.7.8/out-web
# Open http://127.0.0.1:8088/viewer.html
```

## Outputs (`build/4.7.8/`)

- `out-web/`: `MuseScoreStudio.wasm` (~77 MiB), `MuseScoreStudio.js`,
  `MuseAudio.js` (~2.1 MiB), `sound/MS Basic.sf3` (~49 MiB), `distr/`,
  `viewer.html` / `index.html`, `LICENSE.GPL`, `LICENSE.MIT`,
  `THIRD_PARTY_NOTICES.txt`.
- `out-cli/`: `mscore-cli`, `mscore-cli.js`, `mscore-cli.wasm`,
  `LICENSE.GPL`, `LICENSE.MIT`, `THIRD_PARTY_NOTICES.txt`.

## Verification

```bash
node versions/4.7.8/verify/verify_cli.cjs
node versions/4.7.8/verify/verify_daemon.cjs
```

## Licensing

- Patches (`patches/*.patch`), the shared daemon entrypoint
  (`../../shared/ms4-wasm/`), `web/` (`viewer.html` [Qt `GPL-3.0-only`],
  `distr/{muapi.js,muimpl.js,audiodriver.js}`), and combined WebAssembly
  binaries (`MuseScoreStudio.wasm`, `mscore-cli.wasm`, `MuseAudio.js`) are
  distributed under **`GPL-3.0-only`** (`LICENSE.GPL`).
- Standalone tooling in this directory (`build.sh`, `cli/`,
  `notices/generate_notices.py`, `verify/*.cjs`) and the shared QPA plugin
  (`../../shared/qheadless/`) are **`MIT`**-licensed (`LICENSE.MIT`).
