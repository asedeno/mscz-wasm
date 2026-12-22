#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Portable build driver for mscz-wasm supporting Podman, Docker, and native host builds.
#
# Usage:
#   ./scripts/build-version.sh <version> [options]
#
# Examples:
#   ./scripts/build-version.sh 4.7.8
#   ./scripts/build-version.sh 3.6.2 --runtime docker --src /path/to/MuseScore-3.6.2
#   ./scripts/build-version.sh 4.5.2 --runtime native --build-dir /tmp/ms45-build
#   ./scripts/build-version.sh 4.7.8 --toolchain-image ghcr.io/org/mscz-wasm-toolchain:qt6-wasm --pull-toolchain
set -euo pipefail

usage() {
    cat <<'EOF' >&2
Usage: build-version.sh <version> [options]

Options:
  --src <dir>                Existing MuseScore source directory (auto-fetched from version.json if omitted)
  --build-dir <dir>          Scratch/output build directory (default: ./build/<ver>)
  --runtime <mode>           Build runtime: auto | podman | docker | native (default: auto)
  --toolchain-image <image>  Container image to use (default: mscz-wasm-toolchain:<toolchain>)
  --pull-toolchain           Pull --toolchain-image instead of building it locally
  --no-cli                   Skip building headless CLI/daemon target (BUILD_CLI=0)
  --no-web                   Skip building browser GUI target (BUILD_WEB=0)
  --jobs <N>                 Parallel build jobs (default: nproc)
  -h, --help                 Show this help
EOF
}

if [ "$#" -lt 1 ] || [ "$1" = "-h" ] || [ "$1" = "--help" ]; then
    usage
    exit 1
fi

VER="$1"
shift

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VER_DIR="${REPO_ROOT}/versions/${VER}"
MANIFEST="${VER_DIR}/version.json"

if [ ! -f "${MANIFEST}" ]; then
    echo "Unsupported version '${VER}' (expected one of: $(ls "${REPO_ROOT}/versions" | tr '\n' ' '))" >&2
    exit 1
fi

SRC_DIR=""
BUILD_DIR="${REPO_ROOT}/build/${VER}"
RUNTIME="auto"
TOOLCHAIN_IMAGE=""
PULL_TOOLCHAIN=0
BUILD_CLI="${BUILD_CLI:-1}"
BUILD_WEB="${BUILD_WEB:-1}"
JOBS="${JOBS:-$(nproc --all)}"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --src) SRC_DIR="$(realpath "$2")"; shift 2 ;;
        --build-dir) BUILD_DIR="$2"; shift 2 ;;
        --runtime) RUNTIME="$2"; shift 2 ;;
        --toolchain-image) TOOLCHAIN_IMAGE="$2"; shift 2 ;;
        --pull-toolchain) PULL_TOOLCHAIN=1; shift ;;
        --no-cli) BUILD_CLI=0; shift ;;
        --no-web) BUILD_WEB=0; shift ;;
        --jobs) JOBS="$2"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *)
            # Positional backwards-compatible shorthand: build-version.sh <ver> <src_dir> [build_dir]
            if [ -z "${SRC_DIR}" ]; then
                SRC_DIR="$(realpath "$1")"
            else
                BUILD_DIR="$1"
            fi
            shift
            ;;
    esac
done

read_manifest() {
    python3 -c "import json, sys; print(json.load(open(sys.argv[1]))[sys.argv[2]])" "${MANIFEST}" "$1"
}

TOOLCHAIN="$(read_manifest toolchain)"
UPSTREAM_REPO="$(read_manifest upstream_repo)"
UPSTREAM_REF="$(read_manifest upstream_ref)"

if [ "${RUNTIME}" = "auto" ]; then
    if [ -f /run/.containerenv ] || [ -f /.dockerenv ]; then
        RUNTIME="native"
    elif command -v podman >/dev/null 2>&1; then
        RUNTIME="podman"
    elif command -v docker >/dev/null 2>&1 && docker info >/dev/null 2>&1; then
        RUNTIME="docker"
    else
        RUNTIME="native"
    fi
fi

mkdir -p "${BUILD_DIR}"
BUILD_DIR="$(realpath "${BUILD_DIR}")"

if [ -z "${SRC_DIR}" ]; then
    SRC_DIR="${BUILD_DIR}/src"
    if [ ! -d "${SRC_DIR}/.git" ] && [ ! -f "${SRC_DIR}/CMakeLists.txt" ]; then
        echo "=== Fetching MuseScore ${VER} (${UPSTREAM_REF}) from ${UPSTREAM_REPO} ==="
        rm -rf "${SRC_DIR}"
        mkdir -p "${SRC_DIR}"
        git -C "${SRC_DIR}" init -q
        git -C "${SRC_DIR}" remote add origin "${UPSTREAM_REPO}"
        git -C "${SRC_DIR}" fetch --depth 1 origin "${UPSTREAM_REF}"
        git -C "${SRC_DIR}" checkout --detach FETCH_HEAD
    else
        echo "=== Reusing existing source directory ${SRC_DIR} ==="
    fi
fi

if [ "${RUNTIME}" = "native" ]; then
    echo "=== Running native host build for ${VER} in ${BUILD_DIR} ==="
    exec env \
        BUILD_DIR="${BUILD_DIR}" \
        SRC_DIR="${SRC_DIR}" \
        WORK_DIR="${VER_DIR}" \
        QHEADLESS_DIR="${REPO_ROOT}/shared/qheadless" \
        BUILD_CLI="${BUILD_CLI}" \
        BUILD_WEB="${BUILD_WEB}" \
        JOBS="${JOBS}" \
        bash "${VER_DIR}/build.sh"
fi

if [ "${RUNTIME}" != "podman" ] && [ "${RUNTIME}" != "docker" ]; then
    echo "ERROR: Unknown runtime '${RUNTIME}' (expected auto, podman, docker, or native)" >&2
    exit 1
fi

if [ -z "${TOOLCHAIN_IMAGE}" ]; then
    TOOLCHAIN_IMAGE="mscz-wasm-toolchain:${TOOLCHAIN}"
fi

if [ "${PULL_TOOLCHAIN}" = "1" ]; then
    echo "=== Pulling toolchain image ${TOOLCHAIN_IMAGE} via ${RUNTIME} ==="
    "${RUNTIME}" pull "${TOOLCHAIN_IMAGE}"
else
    TOOLCHAIN_FILE="${REPO_ROOT}/toolchains/${TOOLCHAIN}/Containerfile"
    echo "=== Building toolchain image ${TOOLCHAIN_IMAGE} via ${RUNTIME} ==="
    "${RUNTIME}" build -t "${TOOLCHAIN_IMAGE}" -f "${TOOLCHAIN_FILE}" "${REPO_ROOT}"
fi

DOCKER_USER_ARGS=()
if [ "${RUNTIME}" = "docker" ]; then
    DOCKER_USER_ARGS=(-u "$(id -u):$(id -g)")
fi

echo "=== Running ${VER} build in ${BUILD_DIR} via ${RUNTIME} ==="
"${RUNTIME}" run --rm \
    "${DOCKER_USER_ARGS[@]}" \
    -v "${BUILD_DIR}:/build" \
    -v "${SRC_DIR}:/build/src" \
    -v "${REPO_ROOT}:/repo:ro" \
    -e HOME="/build" \
    -e BUILD_DIR="/build" \
    -e SRC_DIR="/build/src" \
    -e WORK_DIR="/repo/versions/${VER}" \
    -e QHEADLESS_DIR="/repo/shared/qheadless" \
    -e BUILD_CLI="${BUILD_CLI}" \
    -e BUILD_WEB="${BUILD_WEB}" \
    -e JOBS="${JOBS}" \
    "${TOOLCHAIN_IMAGE}" \
    "/repo/versions/${VER}/build.sh"
