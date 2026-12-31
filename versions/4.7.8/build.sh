#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build MuseScore Studio 4.7.8 (origin/4.7) native single-threaded WebAssembly:
#   1. Headless Node.js CLI & pure-MEMFS render daemon (out-cli/)
#   2. Interactive browser GUI + MuseAudio WebAudio playback (out-web/)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${BUILD_DIR:-/build}"
SRC_DIR="${SRC_DIR:-${BUILD_DIR}/src}"
WORK_DIR="${WORK_DIR:-${SCRIPT_DIR}}"
PATCH_DIR="${PATCH_DIR:-${WORK_DIR}/patches}"
QHEADLESS_DIR="${QHEADLESS_DIR:-${WORK_DIR}/../../shared/qheadless}"
MS4_SHARED_DIR="${MS4_SHARED_DIR:-${WORK_DIR}/../../shared/ms4-wasm}"
WASM_SHARE_QRC_IN="${WASM_SHARE_QRC_IN:-${WORK_DIR}/cli/wasm_share.qrc.in}"
WEB_OVERLAY_DIR="${WEB_OVERLAY_DIR:-${WORK_DIR}/web}"
OUT_CLI_DIR="${OUT_CLI_DIR:-${BUILD_DIR}/out-cli}"
OUT_WEB_DIR="${OUT_WEB_DIR:-${BUILD_DIR}/out-web}"
BUILD_CLI="${BUILD_CLI:-1}"
BUILD_WEB="${BUILD_WEB:-1}"
JOBS="${JOBS:-$(nproc --all)}"

EMSDK_ENV="${EMSDK_ENV:-${EMSDK:-/opt/emsdk}/emsdk_env.sh}"
if ! command -v emcc >/dev/null 2>&1 && [ -f "${EMSDK_ENV}" ]; then
    # shellcheck source=/dev/null
    source "${EMSDK_ENV}"
fi

export QT_HOST_PATH="${QT_HOST_PATH:-/opt/qt/6.10.2/gcc_64}"
export QT_ROOT_DIR="${QT_ROOT_DIR:-/opt/qt/6.10.2/wasm_singlethread}"
export CMAKE_PREFIX_PATH="${QT_ROOT_DIR}"
export CMAKE_TOOLCHAIN_FILE="${QT_ROOT_DIR}/lib/cmake/Qt6/qt.toolchain.cmake"
export CCACHE_DIR="${CCACHE_DIR:-${BUILD_DIR}/ccache}"
export CCACHE_BASEDIR="${CCACHE_BASEDIR:-${BUILD_DIR}}"
export CCACHE_COMPILERCHECK="${CCACHE_COMPILERCHECK:-%compiler% --version}"
export CCACHE_NOHASHDIR="${CCACHE_NOHASHDIR:-1}"
export CCACHE_SLOPPINESS="${CCACHE_SLOPPINESS:-pch_defines,time_macros,include_file_mtime,include_file_ctime}"
export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-2G}"
# Strip build timestamps from Clang PCH files so ccache hits across fresh CI builds.
export CXXFLAGS="${CXXFLAGS:+${CXXFLAGS} }-Xclang -fno-pch-timestamp"
if command -v ccache >/dev/null 2>&1; then
    export CMAKE_C_COMPILER_LAUNCHER=ccache
    export CMAKE_CXX_COMPILER_LAUNCHER=ccache
fi
export EM_CACHE="${EM_CACHE:-${BUILD_DIR}/emcache}"
mkdir -p "${CCACHE_DIR}" "${EM_CACHE}"
if command -v ccache >/dev/null 2>&1; then
    ccache -z
fi

# Seed writable EM_CACHE from pre-warmed image cache for non-root Docker builds
EMSDK_CACHE_SRC="${EMSDK:-/opt/emsdk}/upstream/emscripten/cache"
if [ -d "${EMSDK_CACHE_SRC}" ] && [ ! -d "${EM_CACHE}/sysroot" ]; then
    echo "=== Seeding EM_CACHE from ${EMSDK_CACHE_SRC} ==="
    cp -r --no-preserve=ownership "${EMSDK_CACHE_SRC}/." "${EM_CACHE}/"
fi

echo "=== Toolchain versions ==="
emcc --version
cmake --version
ninja --version
echo "QT_ROOT_DIR=${QT_ROOT_DIR}"
echo "QT_HOST_PATH=${QT_HOST_PATH}"
echo "JOBS=${JOBS}"

cd "${SRC_DIR}"

# Retry CMake configure on transient raw.githubusercontent.com / muse_deps download blips
# (SetupHarfBuzz.cmake uses file(DOWNLOAD) without STATUS checks, leaving 0-byte .cmake files).
run_cmake_with_retry() {
    local bdir="$1"
    shift
    local attempt
    for attempt in 1 2 3; do
        find "${bdir}/_deps" -type f -name '*.cmake' -size 0 -delete 2>/dev/null || true
        if cmake "$@"; then
            return 0
        fi
        if [ "${attempt}" -lt 3 ]; then
            echo "WARNING: cmake configure failed (attempt ${attempt}/3); cleaning empty _deps files and retrying..." >&2
            rm -rf "${bdir}/_deps/harfbuzz"
            sleep $((attempt * 5))
        fi
    done
    return 1
}

prefetch_harfbuzz_cmake() {
    local bdir="$1"
    local dst="${bdir}/_deps/harfbuzz/harfbuzz.cmake"
    if [ ! -s "${dst}" ]; then
        mkdir -p "$(dirname "${dst}")"
        curl -fsSL --retry 5 --retry-delay 2 --retry-all-errors \
            "https://raw.githubusercontent.com/musescore/muse_deps/legacy/harfbuzz/7.1.0/harfbuzz.cmake" \
            -o "${dst}" || rm -f "${dst}"
    fi
}

# Apply local patches idempotently (skip if already applied)
if [ -d "${PATCH_DIR}" ]; then
    for p in "${PATCH_DIR}"/*.patch; do
        [ -f "$p" ] || continue
        if patch -p1 --dry-run --reverse --silent < "$p" >/dev/null 2>&1; then
            echo "Patch already applied: $(basename "$p")"
        else
            echo "Applying patch: $(basename "$p")"
            patch -p1 < "$p"
        fi
    done
fi

if [ "${BUILD_CLI}" = "1" ]; then
    echo "=== Configure headless mscore-cli (4.7.8, wasm-cli) ==="
    mkdir -p "${BUILD_DIR}/build-cli" "${OUT_CLI_DIR}"
    prefetch_harfbuzz_cmake "${BUILD_DIR}/build-cli"
    run_cmake_with_retry "${BUILD_DIR}/build-cli" \
        -S "${SRC_DIR}" -B "${BUILD_DIR}/build-cli" \
        -GNinja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="${CMAKE_TOOLCHAIN_FILE}" \
        -DQT_HOST_PATH="${QT_HOST_PATH}" \
        -DMUSESCORE_BUILD_CONFIGURATION="wasm-cli" \
        -DMUSE_APP_BUILD_MODE="release" \
        -DMUSESCORE_REVISION="v4.7.8" \
        -DQHEADLESS_DIR="${QHEADLESS_DIR}" \
        -DMS4_SHARED_DIR="${MS4_SHARED_DIR}" \
        -DWASM_SHARE_QRC_IN="${WASM_SHARE_QRC_IN}" \
        -DMUSE_COMPILE_USE_CCACHE=ON \
        -DMUSE_COMPILE_USE_UNITY=ON

    echo "=== Build headless mscore-cli (jobs=${JOBS}) ==="
    ninja -C "${BUILD_DIR}/build-cli" -j "${JOBS}" MuseScoreStudio

    echo "=== Collect mscore-cli artifacts ==="
    JS_PATH="${SRC_DIR}/build.artifacts/mscore-cli.js"
    WASM_PATH="${SRC_DIR}/build.artifacts/mscore-cli.wasm"
    if [ ! -f "${JS_PATH}" ] || [ ! -f "${WASM_PATH}" ]; then
        JS_PATH="$(find "${BUILD_DIR}/build-cli" -maxdepth 4 -name 'mscore-cli.js' | head -n1)"
        WASM_PATH="$(find "${BUILD_DIR}/build-cli" -maxdepth 4 -name 'mscore-cli.wasm' | head -n1)"
    fi
    cp -f "${JS_PATH}" "${OUT_CLI_DIR}/mscore-cli.js"
    cp -f "${WASM_PATH}" "${OUT_CLI_DIR}/mscore-cli.wasm"
    if [ -f "${WORK_DIR}/cli/mscore-cli" ]; then
        cp -f "${WORK_DIR}/cli/mscore-cli" "${OUT_CLI_DIR}/mscore-cli"
        chmod +x "${OUT_CLI_DIR}/mscore-cli"
    fi
    if [ -f "${WORK_DIR}/notices/generate_notices.py" ]; then
        python3 "${WORK_DIR}/notices/generate_notices.py" "${SRC_DIR}" "${WORK_DIR}" "${OUT_CLI_DIR}"
    fi
    ls -lah "${OUT_CLI_DIR}"
fi

if [ "${BUILD_WEB}" = "1" ]; then
    echo "=== BUILD MuseScoreStudio (app-web) ==="
    prefetch_harfbuzz_cmake "${SRC_DIR}/build.release"
    MUSE_APP_BUILD_MODE="dev" \
    MUSESCORE_BUILD_CONFIGURATION="app-web" \
    MUSESCORE_BUILD_NUMBER="1" \
    MUSESCORE_REVISION="v4.7.8" \
    MUSESCORE_DOWNLOAD_SOUNDFONT="ON" \
    MUSESCORE_RUN_LRELEASE="OFF" \
    MS4_SHARED_DIR="${MS4_SHARED_DIR}" \
    WASM_SHARE_QRC_IN="${WASM_SHARE_QRC_IN}" \
    bash ./ninja_build.sh -t release -j "${JOBS}"

    echo "=== BUILD MuseAudio ==="
    mkdir -p "${SRC_DIR}/build.audio.release"
    cd "${SRC_DIR}/build.audio.release"
    cmake ../src/web/audioengine \
        -GNinja \
        -DCMAKE_BUILD_TYPE="Release" \
        -DCMAKE_TOOLCHAIN_FILE="${CMAKE_TOOLCHAIN_FILE}" \
        -DQT_HOST_PATH="${QT_HOST_PATH}"
    ninja -j "${JOBS}"

    echo "=== COLLECT app-web ARTIFACTS ==="
    mkdir -p "${SRC_DIR}/build.artifacts/sound"
    if [ -f "${SRC_DIR}/share/sound/MS Basic.sf3" ]; then
        cp -f "${SRC_DIR}/share/sound/MS Basic.sf3" "${SRC_DIR}/build.artifacts/sound/MS Basic.sf3"
    fi
    rm -rf "${OUT_WEB_DIR}"
    mkdir -p "${OUT_WEB_DIR}"
    cp -a "${SRC_DIR}/build.artifacts/." "${OUT_WEB_DIR}/"
    if [ -d "${WEB_OVERLAY_DIR}" ]; then
        cp -a "${WEB_OVERLAY_DIR}/." "${OUT_WEB_DIR}/"
    fi
    rm -f "${OUT_WEB_DIR}/mscore-cli.js" "${OUT_WEB_DIR}/mscore-cli.wasm"
    if [ -f "${WORK_DIR}/notices/generate_notices.py" ]; then
        python3 "${WORK_DIR}/notices/generate_notices.py" "${SRC_DIR}" "${WORK_DIR}" "${OUT_WEB_DIR}"
    fi
    ls -lah "${OUT_WEB_DIR}" "${OUT_WEB_DIR}/sound"
fi

if command -v ccache >/dev/null 2>&1; then
    echo "=== ccache stats ==="
    ccache -s
fi
