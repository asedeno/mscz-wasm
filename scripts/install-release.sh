#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Download, SHA-256 verify, and install mscz-wasm release tarballs into a standard layout:
#   <dest>/orchestrator/mscore-daemon
#   <dest>/cli/<version>/...
#   <dest>/web/<version>/...      (static browser editor bundles)
#   <dest>/engines.json           (pass --config <dest>/engines.json to mscore-daemon)
#
# Usage:
#   ./scripts/install-release.sh --repo <owner/mscz-wasm> [--tag latest|vX.Y.Z] \
#       [--dest /opt/mscz-wasm] [--versions 3.6.2,4.5.2,4.7.8] [--no-web] [--no-cli]
set -euo pipefail

REPO=""
TAG="latest"
DEST="/opt/mscz-wasm"
VERSIONS=""
INSTALL_CLI=1
INSTALL_WEB=1

while [ "$#" -gt 0 ]; do
    case "$1" in
        --repo) REPO="$2"; shift 2 ;;
        --tag) TAG="$2"; shift 2 ;;
        --dest) DEST="$2"; shift 2 ;;
        --versions) VERSIONS="$2"; shift 2 ;;
        --no-cli) INSTALL_CLI=0; shift ;;
        --no-web) INSTALL_WEB=0; shift ;;
        -h|--help)
            sed -n '2,12p' "$0"
            exit 0
            ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done

if [ -z "${REPO}" ]; then
    echo "ERROR: --repo <owner/mscz-wasm> is required." >&2
    exit 1
fi

if [ "${TAG}" = "latest" ]; then
    BASE_URL="https://github.com/${REPO}/releases/latest/download"
else
    BASE_URL="https://github.com/${REPO}/releases/download/${TAG}"
fi

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TMP_DIR}"' EXIT

echo "=== Fetching SHA256SUMS.txt and release-manifest.json from ${BASE_URL} ==="
curl -fsSL "${BASE_URL}/SHA256SUMS.txt" -o "${TMP_DIR}/SHA256SUMS.txt"
curl -fsSL "${BASE_URL}/release-manifest.json" -o "${TMP_DIR}/release-manifest.json"

if [ -z "${VERSIONS}" ]; then
    VERSIONS="$(python3 -c "import json, sys; print(','.join(sorted(json.load(open(sys.argv[1]))['versions'].keys())))" "${TMP_DIR}/release-manifest.json")"
fi

fetch_and_verify() {
    local asset="$1"
    echo "=== Downloading ${asset} ==="
    curl -fsSL "${BASE_URL}/${asset}" -o "${TMP_DIR}/${asset}"
    (cd "${TMP_DIR}" && grep "  ${asset}\$" SHA256SUMS.txt | sha256sum -c -)
}

mkdir -p "${DEST}/orchestrator" "${DEST}/cli" "${DEST}/web"

if [ "${INSTALL_CLI}" = "1" ]; then
    fetch_and_verify "mscz-wasm-orchestrator.tar.gz"
    tar -xzf "${TMP_DIR}/mscz-wasm-orchestrator.tar.gz" -C "${DEST}/orchestrator"
    chmod +x "${DEST}/orchestrator/mscore-daemon"
fi

IFS=',' read -r -a VER_LIST <<< "${VERSIONS}"
for ver in "${VER_LIST[@]}"; do
    ver="$(echo "${ver}" | xargs)"
    [ -n "${ver}" ] || continue
    asset="mscz-wasm-${ver}.tar.gz"
    fetch_and_verify "${asset}"
    unpack_dir="${TMP_DIR}/unpack-${ver}"
    mkdir -p "${unpack_dir}"
    tar -xzf "${TMP_DIR}/${asset}" -C "${unpack_dir}"
    if [ "${INSTALL_CLI}" = "1" ] && [ -d "${unpack_dir}/cli" ]; then
        rm -rf "${DEST}/cli/${ver}"
        mv "${unpack_dir}/cli" "${DEST}/cli/${ver}"
    fi
    if [ "${INSTALL_WEB}" = "1" ] && [ -d "${unpack_dir}/web" ]; then
        rm -rf "${DEST}/web/${ver}"
        mv "${unpack_dir}/web" "${DEST}/web/${ver}"
    fi
done

if [ "${INSTALL_CLI}" = "1" ]; then
    python3 - "${DEST}" "${VERSIONS}" <<'PYEOF'
import json, pathlib, sys
dest = pathlib.Path(sys.argv[1]).resolve()
vers = [v.strip() for v in sys.argv[2].split(',') if v.strip()]
engines = {
    v: {'dir': str(dest / 'cli' / v)}
    for v in vers
    if (dest / 'cli' / v).is_dir()
}
manifest = {
    'default_engine': vers[-1] if vers else '',
    'engines': engines,
}
(dest / 'engines.json').write_text(json.dumps(manifest, indent=2) + '\n')
print(f"Wrote {dest / 'engines.json'} with engines: {list(engines.keys())}")
PYEOF
fi

echo "=== Installed mscz-wasm into ${DEST} ==="
echo "  Orchestrator: ${DEST}/orchestrator/mscore-daemon --config ${DEST}/engines.json --unix-socket /run/mscore-wasm.sock"
echo "  Web editors:  ${DEST}/web/<version>/"
