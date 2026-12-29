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

## Patches (`patches/`)

Applied idempotently by `build.sh` on top of `v4.7.8` (all `GPL-3.0-only`):

- [`01-app-web-build-fixes.patch`](patches/01-app-web-build-fixes.patch): Fixes
  4.7 `app-web` compile/link drift (`muse_create_module(appshell)` + `AUTORCC`
  + `Qt6::GuiPrivate`, `WebInteractive::close`/`closeSync`/`closeAllDialogsSync`,
  `WebAudioDriver` + `WebSoundFontController`, `WebApi`
  `ContextInject`/`disconnect`, percussion-panel removal, `MsProcess` Wasm stub,
  `QSslSocket` Wasm guard, and `-g0` Wasm `name` section stripping).
- [`02-museaudio-wasm-fixes.patch`](patches/02-museaudio-wasm-fixes.patch):
  Fixes `MuseAudio` `NO_QT_SUPPORT` build and `AudioWorklet` runtime
  (`CMakeLists.txt` target/macro ordering + `GetPlatformInfo` +
  `MUSE_MODULE_AUDIO_WORKMODE=2` + `HEAPU8`, `RESOURCE_TYPE_MAP` as `String`,
  `workmode.cpp`, `SoundFontRepository : Asyncable`, `GeneralAudioWorker`
  thread priority guard, `EngineController(..., globalCtx())`, and
  `async::processMessages()` inside `WebAudioEngine::process()`).
- [`03-web-runtime-and-menu-fixes.patch`](patches/03-web-runtime-and-menu-fixes.patch):
  Fixes runtime crashes and web UX (`ConvertFileToScoreService::init()`
  cloud-stub null guard, `GuiApp::setupNewContext()` loading `:/qml/Main.qml`,
  `IStartupScenario::runOnSplashScreen()` vtable alignment, `AppMenuBar.qml`
  `required property var item` role fix, `File → New…`/`Open…`/`Save` direct
  Wasm save, `WebApi::save()`, and `pointerdown` capture first-gesture audio
  init in `viewer.html` + `muimpl.js`).
- [`04-native-grayscale-png.patch`](patches/04-native-grayscale-png.patch):
  Native zlib-9 8-bit grayscale/gray+alpha PNG encoder (`pngwriter.cpp`).
- [`05-headless-cli-daemon.patch`](patches/05-headless-cli-daemon.patch):
  Headless `wasm-cli` CMake target, `wasm_share.qrc`, single-load parts export
  + duplicate part-name disambiguation, and persistent `wasm_cli_daemon.cpp`
  entrypoint.
- [`06-wasm-theme-sync.patch`](patches/06-wasm-theme-sync.patch): Live
  light/dark theme switching via `window.muapi.setTheme('dark' | 'light', custom?)`,
  `?theme=dark|light`, and `postMessage({ type: 'mscz:setTheme', theme, custom? })`
  (supporting optional `IUiConfiguration` theme style color/border overrides).
- [`07-wasm-file-new-and-menus.patch`](patches/07-wasm-file-new-and-menus.patch):
  Prompts to close the current score in `File → New…` under `Q_OS_WASM`,
  adds `File → Parts…`, prunes dead `Edit → History` and `Diagnostics`, and
  triggers a browser `.mscz` download on standalone `File → Save` in
  `viewer.html`.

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

- Patches (`patches/*.patch`) and combined WebAssembly binaries
  (`MuseScoreStudio.wasm`, `mscore-cli.wasm`, `MuseAudio.js`) are distributed
  under **`GPL-3.0-only`** (`LICENSE.GPL`).
- Standalone tooling in this directory (`build.sh`, `cli/mscore-cli`,
  `notices/generate_notices.py`, `verify/*.cjs`) and the shared QPA plugin
  (`../../shared/qheadless/`) are **`MIT`**-licensed (`LICENSE.MIT`).
