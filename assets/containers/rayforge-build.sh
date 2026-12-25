#!/usr/bin/env bash
set -euo pipefail

# Expected mounts provided by Podman AppImage Builder:
#   /src   - Rayforge git repository (https://github.com/rayforge-org/rayforge.git)
#   /build - Persistent build & cache directory
#   /out   - Output directory for generated .AppImage

SRC_DIR="/src"
BUILD_DIR="/build"
OUT_DIR="/out"

export APPIMAGE_EXTRACT_AND_RUN=1
export LANG=C.UTF-8
export LC_ALL=C.UTF-8
export PIXI_CACHE_DIR="${BUILD_DIR}/pixi-cache"
export CCACHE_DIR="${BUILD_DIR}/ccache"
export PIP_CACHE_DIR="${BUILD_DIR}/pip-cache"
mkdir -p "${BUILD_DIR}" "${PIXI_CACHE_DIR}" "${CCACHE_DIR}" "${PIP_CACHE_DIR}" "${OUT_DIR}"

echo "[Rayforge] Ensuring git safe.directory..."
git config --global --add safe.directory "${SRC_DIR}" || true

if [[ -f "${SRC_DIR}/.gitmodules" ]]; then
    echo "[Rayforge] Initializing git submodules..."
    git -C "${SRC_DIR}" submodule update --init --recursive --depth 1
fi

cd "${SRC_DIR}"

GIT_REV="$(git -C "${SRC_DIR}" rev-parse --short HEAD 2>/dev/null || echo 'local')"
DATE_TAG="$(date -u +%Y%m%d)"
ARCH="$(uname -m)"

# Track timestamp so we only copy AppImages produced during this run
MARKER_FILE="${BUILD_DIR}/.build-start-marker"
touch "${MARKER_FILE}"

# 1. Check for an upstream AppImage build script inside the repository
APPIMAGE_SCRIPT=""
for candidate in \
    "${SRC_DIR}/scripts/build-appimage.sh" \
    "${SRC_DIR}/scripts/build_appimage.sh" \
    "${SRC_DIR}/scripts/linux/build-appimage.sh" \
    "${SRC_DIR}/scripts/linux/build_appimage.sh" \
    "${SRC_DIR}/packaging/appimage/build.sh" \
    "${SRC_DIR}/packaging/appimage/build-appimage.sh"; do
    if [[ -f "${candidate}" ]]; then
        APPIMAGE_SCRIPT="${candidate}"
        break
    fi
done

if [[ -n "${APPIMAGE_SCRIPT}" ]]; then
    echo "[Rayforge] Running upstream script: ${APPIMAGE_SCRIPT}"
    chmod +x "${APPIMAGE_SCRIPT}" || true
    bash "${APPIMAGE_SCRIPT}"
elif [[ -f "${SRC_DIR}/pixi.toml" ]] && command -v pixi >/dev/null 2>&1; then
    echo "[Rayforge] Installing Pixi environment..."
    pixi install

    if grep -qE '^(build-appimage|appimage)[[:space:]]*=' "${SRC_DIR}/pixi.toml"; then
        TASK="$(grep -m1 -oE '^(build-appimage|appimage)' "${SRC_DIR}/pixi.toml")"
        echo "[Rayforge] Running pixi task: ${TASK}"
        pixi run "${TASK}"
    else
        echo "[Rayforge] ERROR: No AppImage script or pixi task found."
        echo "[Rayforge] Available pixi tasks:"
        pixi task list || true
        echo "[Rayforge] Scripts in scripts/:"
        find "${SRC_DIR}/scripts" "${SRC_DIR}/packaging" -maxdepth 3 -type f 2>/dev/null || true
        exit 1
    fi
else
    echo "[Rayforge] ERROR: Could not locate an upstream AppImage build script or pixi.toml."
    ls -la "${SRC_DIR}"
    exit 1
fi

# Collect newly generated .AppImage files into /out
FOUND_APPIMAGE=""
while IFS= read -r -d '' img; do
    FOUND_APPIMAGE="${img}"
    OUT_FILE="${OUT_DIR}/$(basename "${img}")"
    if [[ "${img}" != "${OUT_FILE}" ]]; then
        cp -f "${img}" "${OUT_FILE}"
        chmod +x "${OUT_FILE}"
    fi
    echo "[Rayforge] Copied artifact: ${OUT_FILE}"
done < <(find "${SRC_DIR}" "${BUILD_DIR}" -maxdepth 4 -type f -name '*.AppImage' -newer "${MARKER_FILE}" -print0 2>/dev/null)

if [[ -z "${FOUND_APPIMAGE}" ]]; then
    echo "[Rayforge] ERROR: Build finished, but no new .AppImage was found."
    echo "[Rayforge] Expected artifact tag would be Rayforge-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"
    exit 1
fi

echo "[Rayforge] Done."
