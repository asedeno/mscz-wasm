#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${BUILD_DIR:-/build}"
SRC_DIR="${SRC_DIR:-${BUILD_DIR}/src}"
OBJ_DIR="${OBJ_DIR:-${BUILD_DIR}/ms3-obj}"
QPA_OBJ_DIR="${QPA_OBJ_DIR:-${BUILD_DIR}/qpa-obj}"
OUT_DIR="${OUT_DIR:-${BUILD_DIR}/out}"
PATCH_DIR="${PATCH_DIR:-${SCRIPT_DIR}/patches}"
WASM_SRC_DIR="${WASM_SRC_DIR:-${SCRIPT_DIR}/wasm-src}"
QPA_SRC_DIR="${QPA_SRC_DIR:-${SCRIPT_DIR}/qcanvas2d}"
WEB_DIR="${WEB_DIR:-${SCRIPT_DIR}/web}"
CLI_DIR="${CLI_DIR:-${SCRIPT_DIR}/cli}"
NOTICES_SCRIPT="${NOTICES_SCRIPT:-${SCRIPT_DIR}/notices/generate_notices.py}"
JOBS="${JOBS:-$(nproc --all)}"

EMSDK_ENV="${EMSDK_ENV:-${EMSDK:-/opt/emsdk}/emsdk_env.sh}"
if ! command -v emcc >/dev/null 2>&1 && [ -f "${EMSDK_ENV}" ]; then
    # shellcheck source=/dev/null
    source "${EMSDK_ENV}"
fi

if [ -z "${QT_WASM_PREFIX:-}" ]; then
    if [ -x /opt/qt5-wasm/bin/qmake ]; then
        QT_WASM_PREFIX="/opt/qt5-wasm"
    elif [ -x "${BUILD_DIR}/qt5-wasm/bin/qmake" ]; then
        QT_WASM_PREFIX="${BUILD_DIR}/qt5-wasm"
    else
        echo "ERROR: Could not locate static Qt 5.15 Wasm prefix (set QT_WASM_PREFIX)" >&2
        exit 1
    fi
fi

export QT_WASM_PREFIX
export PATH="${QT_WASM_PREFIX}/bin:${PATH}"
export CCACHE_DIR="${CCACHE_DIR:-${BUILD_DIR}/ccache}"
export CCACHE_BASEDIR="${CCACHE_BASEDIR:-${BUILD_DIR}}"
export CCACHE_COMPILERCHECK="${CCACHE_COMPILERCHECK:-%compiler% --version}"
export CCACHE_NOHASHDIR="${CCACHE_NOHASHDIR:-1}"
export CCACHE_SLOPPINESS="${CCACHE_SLOPPINESS:-pch_defines,time_macros,include_file_mtime,include_file_ctime}"
export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-2G}"
export EM_CACHE="${EM_CACHE:-${BUILD_DIR}/emcache}"
mkdir -p "${CCACHE_DIR}" "${EM_CACHE}" "${OBJ_DIR}" "${QPA_OBJ_DIR}" "${OUT_DIR}"
if command -v ccache >/dev/null 2>&1; then
    ccache -z
fi

# Seed writable EM_CACHE from pre-warmed image cache so offline (--network=none) builds never fetch ports
EMSDK_CACHE_SRC="${EMSDK:-/opt/emsdk}/upstream/emscripten/cache"
if [ -d "${EMSDK_CACHE_SRC}" ] && [ ! -d "${EM_CACHE}/sysroot" ]; then
    echo "=== Seeding EM_CACHE from ${EMSDK_CACHE_SRC} ==="
    cp -a "${EMSDK_CACHE_SRC}/." "${EM_CACHE}/"
fi

echo "=== Toolchain versions ==="
emcc --version | head -n 2
cmake --version | head -n 1
ninja --version
echo "QT_WASM_PREFIX=${QT_WASM_PREFIX}"
echo "EM_CACHE=${EM_CACHE}"
echo "JOBS=${JOBS}"

# Always compile live qcanvas2d/ sources into QPA_OBJ_DIR (does not require write access to /opt/qt5-wasm)
echo "=== Building clean-room qcanvas2d QPA plugin ==="
cd "${QPA_OBJ_DIR}"
"${QT_WASM_PREFIX}/bin/qmake" "${QPA_SRC_DIR}/qcanvas2d.pro"
make -j "${JOBS}"
QCANVAS2D_LIB="${QPA_OBJ_DIR}/plugins/platforms/libqcanvas2d.a"
if [ ! -f "${QCANVAS2D_LIB}" ]; then
    echo "ERROR: Expected ${QCANVAS2D_LIB} after building qcanvas2d" >&2
    exit 1
fi

cd "${SRC_DIR}"

# Apply GPL-2.0 patches onto MuseScore 3.6.2 with SHA-256 drift detection on reused volumes
if [ -d "${PATCH_DIR}" ]; then
    CURRENT_PATCH_SUMS="$(sha256sum "${PATCH_DIR}"/*.patch)"
    STAMP_FILE="${SRC_DIR}/.applied_patches.sha256"
    if [ -f "${STAMP_FILE}" ]; then
        if [ "$(cat "${STAMP_FILE}")" != "${CURRENT_PATCH_SUMS}" ]; then
            echo "ERROR: patches/*.patch changed since ${SRC_DIR} was patched." >&2
            echo "       Reset ${SRC_DIR} from pristine MuseScore v3.6.2 before rebuilding." >&2
            exit 1
        fi
        echo "All patches match ${STAMP_FILE}"
    else
        for p in "${PATCH_DIR}"/*.patch; do
            [ -f "$p" ] || continue
            if patch -p1 --dry-run --reverse --silent < "$p" >/dev/null 2>&1; then
                echo "Patch already applied: $(basename "$p")"
            else
                echo "Applying patch: $(basename "$p")"
                patch -p1 < "$p"
            fi
        done
        printf '%s\n' "${CURRENT_PATCH_SUMS}" > "${STAMP_FILE}"
    fi
fi

cd "${OBJ_DIR}"

CONFIG_SIGNATURE="QT_WASM_PREFIX=${QT_WASM_PREFIX};EM_CACHE=${EM_CACHE};QCANVAS2D_LIB=${QCANVAS2D_LIB};WASM_SRC_DIR=${WASM_SRC_DIR};SCRIPT_SHA=$(sha256sum "${BASH_SOURCE[0]}" | awk '{print $1}')"
CONFIG_STAMP="${OBJ_DIR}/.cmake_config.stamp"

if [ ! -f "${OBJ_DIR}/build.ninja" ] || [ ! -f "${CONFIG_STAMP}" ] || [ "$(cat "${CONFIG_STAMP}")" != "${CONFIG_SIGNATURE}" ]; then
    echo "=== Configuring MuseScore 3.6.2 (pure-QWidget GPL-2.0 WebAssembly) ==="
    rm -f "${OBJ_DIR}/CMakeCache.txt"
    emcmake cmake "${SRC_DIR}" \
        -GNinja \
        -DCMAKE_BUILD_TYPE=Release \
        -DMUSESCORE_BUILD_CONFIG=release \
        -DMUSESCORE_REVISION="3543170" \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DQT_WASM_PREFIX="${QT_WASM_PREFIX}" \
        -DQCANVAS2D_LIBRARY="${QCANVAS2D_LIB}" \
        -DWASM_SRC_DIR="${WASM_SRC_DIR}" \
        -DCMAKE_PREFIX_PATH="${QT_WASM_PREFIX}" \
        -DCMAKE_FIND_ROOT_PATH="${QT_WASM_PREFIX};${EM_CACHE}/sysroot" \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache \
        -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
        -DBUILD_PCH=OFF \
        -DUSE_SSE=OFF \
        -DBUILD_64=OFF \
        -DBUILD_WEBENGINE=OFF \
        -DBUILD_ALSA=OFF \
        -DBUILD_PULSEAUDIO=OFF \
        -DBUILD_JACK=OFF \
        -DBUILD_PORTAUDIO=OFF \
        -DBUILD_PORTMIDI=OFF \
        -DUSE_ZITA_REVERB=ON \
        -DSOUNDFONT3=ON \
        -DHAS_AUDIOFILE=OFF \
        -DBUILD_LAME=OFF \
        -DOSC=OFF \
        -DZERBERUS=OFF \
        -DAEOLUS=OFF \
        -DOMR=OFF \
        -DAVSOMR=OFF \
        -DSCRIPT_INTERFACE=OFF \
        -DBUILD_TELEMETRY_MODULE=OFF \
        -DBUILD_CRASH_REPORTER=OFF \
        -DBUILD_AUTOUPDATE=OFF \
        -DDOWNLOAD_SOUNDFONT=OFF \
        -DUSE_SYSTEM_FREETYPE=ON
    printf '%s\n' "${CONFIG_SIGNATURE}" > "${CONFIG_STAMP}"
fi

echo "=== Building mscore and mscore-cli (-j${JOBS}) ==="
ninja -j "${JOBS}" mscore mscore-cli

echo "=== Collecting WebAssembly artifacts, aggregated fonts & license notices into ${OUT_DIR} ==="
cp -f "${OBJ_DIR}/main/mscore.js" "${OBJ_DIR}/main/mscore.wasm" "${OUT_DIR}/"
if [ -f "${OBJ_DIR}/main/mscore.data" ]; then
    cp -f "${OBJ_DIR}/main/mscore.data" "${OUT_DIR}/"
fi
cp -f "${OBJ_DIR}/main/mscore-cli.js" "${OBJ_DIR}/main/mscore-cli.wasm" "${OUT_DIR}/"
if [ -f "${OBJ_DIR}/main/mscore-cli.data" ]; then
    cp -f "${OBJ_DIR}/main/mscore-cli.data" "${OUT_DIR}/"
fi
if [ -f "${CLI_DIR}/mscore-cli" ]; then
    cp -f "${CLI_DIR}/mscore-cli" "${OUT_DIR}/mscore-cli"
    chmod +x "${OUT_DIR}/mscore-cli"
fi
if [ -f "${WEB_DIR}/index.html" ]; then
    cp -f "${WEB_DIR}/index.html" "${OUT_DIR}/index.html"
fi
if [ -f "${SRC_DIR}/share/sound/FluidR3Mono_GM.sf3" ]; then
    mkdir -p "${OUT_DIR}/sound"
    cp -f "${SRC_DIR}/share/sound/FluidR3Mono_GM.sf3" "${OUT_DIR}/sound/MuseScore_General.sf3"
fi
if [ -f "${NOTICES_SCRIPT}" ]; then
    python3 "${NOTICES_SCRIPT}" "${SRC_DIR}" "${SCRIPT_DIR}" "${OUT_DIR}"
fi
ls -lh "${OUT_DIR}" "${OUT_DIR}/fonts"
if command -v ccache >/dev/null 2>&1; then
    echo "=== ccache stats ==="
    ccache -s
fi
