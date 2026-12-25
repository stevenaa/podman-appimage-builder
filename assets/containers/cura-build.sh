#!/usr/bin/env bash
set -euo pipefail

# Expected mounts provided by Podman AppImage Builder:
#   /src   - UltiMaker Cura git repository (https://github.com/UltiMaker/Cura.git)
#   /build - Persistent Conan, CMake & ccache directory
#   /out   - Output directory for generated .AppImage

SRC_DIR="/src"
BUILD_DIR="/build"
OUT_DIR="/out"
CMAKE_DIR="${BUILD_DIR}/cmake"

export APPIMAGE_EXTRACT_AND_RUN=1
export LANG=C.UTF-8
export LC_ALL=C.UTF-8
export CONAN_HOME="${BUILD_DIR}/conan-home"
export CCACHE_DIR="${BUILD_DIR}/ccache"
export PIP_CACHE_DIR="${BUILD_DIR}/pip-cache"
mkdir -p "${CMAKE_DIR}" "${CONAN_HOME}" "${CCACHE_DIR}" "${PIP_CACHE_DIR}" "${OUT_DIR}"

echo "[Cura] Ensuring git safe.directory..."
git config --global --add safe.directory "${SRC_DIR}" || true

if [[ -f "${SRC_DIR}/.gitmodules" ]]; then
    echo "[Cura] Initializing git submodules..."
    git -C "${SRC_DIR}" submodule update --init --recursive --depth 1
fi

cd "${SRC_DIR}"

GIT_REV="$(git -C "${SRC_DIR}" rev-parse --short HEAD 2>/dev/null || echo 'local')"
DATE_TAG="$(date -u +%Y%m%d)"
ARCH="$(uname -m)"

MARKER_FILE="${BUILD_DIR}/.build-start-marker"
touch "${MARKER_FILE}"

# Configure Conan with UltiMaker's config & default profile (persisted in /build/conan-home)
if [[ ! -f "${CONAN_HOME}/.ultimaker-config-installed" ]]; then
    echo "[Cura] Installing UltiMaker Conan config..."
    conan config install https://github.com/ultimaker/conan-config.git
    touch "${CONAN_HOME}/.ultimaker-config-installed"
fi

if [[ ! -f "${CONAN_HOME}/profiles/default" ]]; then
    echo "[Cura] Detecting Conan profile..."
    conan profile detect --force
fi

echo "[Cura] Installing dependencies via Conan..."
conan install "${SRC_DIR}" \
    --output-folder="${CMAKE_DIR}" \
    --build=missing \
    --update \
    -s build_type=Release

# Check if a Conan-generated build script or PyInstaller spec is available
if [[ -f "${SRC_DIR}/packaging/AppImage-builder/build.sh" ]]; then
    echo "[Cura] Running upstream packaging/AppImage-builder/build.sh..."
    chmod +x "${SRC_DIR}/packaging/AppImage-builder/build.sh" || true
    bash "${SRC_DIR}/packaging/AppImage-builder/build.sh"
elif [[ -f "${CMAKE_DIR}/CMakePresets.json" ]] || [[ -f "${SRC_DIR}/CMakeLists.txt" ]]; then
    echo "[Cura] Configuring CMake..."
    cmake -S "${SRC_DIR}" -B "${CMAKE_DIR}" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr
    echo "[Cura] Building..."
    cmake --build "${CMAKE_DIR}" --parallel "$(nproc)"
fi

# Collect any newly generated .AppImage files into /out
FOUND_APPIMAGE=""
while IFS= read -r -d '' img; do
    FOUND_APPIMAGE="${img}"
    OUT_FILE="${OUT_DIR}/$(basename "${img}")"
    if [[ "${img}" != "${OUT_FILE}" ]]; then
        cp -f "${img}" "${OUT_FILE}"
        chmod +x "${OUT_FILE}"
    fi
    echo "[Cura] Copied artifact: ${OUT_FILE}"
done < <(find "${SRC_DIR}" "${BUILD_DIR}" -maxdepth 4 -type f -name '*.AppImage' -newer "${MARKER_FILE}" -print0 2>/dev/null)

if [[ -z "${FOUND_APPIMAGE}" ]]; then
    echo "[Cura] NOTE: No .AppImage was produced automatically by upstream scripts."
    echo "[Cura] Packaging files found under packaging/:"
    find "${SRC_DIR}/packaging" -maxdepth 3 -type f 2>/dev/null || true
    echo "[Cura] Expected artifact tag would be Cura-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"
    exit 1
fi

echo "[Cura] Done."
