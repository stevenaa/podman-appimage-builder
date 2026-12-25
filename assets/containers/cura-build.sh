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
    -s build_type=Release \
    -o "cura/*:skip_licenses_download=True"

# Determine Cura version from conandata.yml
CURA_VERSION="$(python3 -c '
import re, pathlib
text = pathlib.Path("/src/conandata.yml").read_text()
m = re.search(r"^version:\s*\"?([^\s\"]+)\"?", text, re.MULTILINE)
print(m.group(1) if m else "0.0.0")
')"
echo "[Cura] Detected Cura version: ${CURA_VERSION}"

# Build the Cura Conan package (compiles .po -> .mo translations and packages Cura)
echo "[Cura] Creating Conan package cura/${CURA_VERSION}..."
conan create "${SRC_DIR}" \
    --build=missing \
    -s build_type=Release \
    -o "cura/*:skip_licenses_download=True"

# Deploy Cura + Uranium + resources and render UltiMaker-Cura.spec
DEPLOY_DIR="${BUILD_DIR}/deploy"
rm -rf "${DEPLOY_DIR}"
mkdir -p "${DEPLOY_DIR}"

echo "[Cura] Deploying Cura bundle and generating PyInstaller spec..."
conan install --requires="cura/${CURA_VERSION}" \
    --output-folder="${DEPLOY_DIR}" \
    --deployer-folder="${DEPLOY_DIR}" \
    --deployer-package="cura/*" \
    --build=missing \
    -s build_type=Release \
    -o "cura/*:skip_licenses_download=True"

SPEC_FILE="$(find "${DEPLOY_DIR}" -maxdepth 2 -name 'UltiMaker-Cura.spec' | head -n 1 || true)"
if [[ -z "${SPEC_FILE}" ]]; then
    echo "[Cura] ERROR: UltiMaker-Cura.spec was not generated under ${DEPLOY_DIR}."
    ls -la "${DEPLOY_DIR}"
    exit 1
fi

# Load Conan runtime environment (LD_LIBRARY_PATH for libpython3.12, OpenSSL 3.6, Arcus, Savitar, etc.)
if [[ -f "${DEPLOY_DIR}/conanrun.sh" ]]; then
    echo "[Cura] Sourcing ${DEPLOY_DIR}/conanrun.sh..."
    set +u
    # shellcheck disable=SC1090
    source "${DEPLOY_DIR}/conanrun.sh"
    set -u
fi

# Find the Conan-created Python virtual environment (has PyQt6, numpy, scipy, etc.)
VENV_ACTIVATE="$(find "${CMAKE_DIR}" "${DEPLOY_DIR}" -name 'activate' -path '*/cura_venv/bin/activate' | head -n 1 || true)"
if [[ -n "${VENV_ACTIVATE}" ]]; then
    echo "[Cura] Activating virtual environment: ${VENV_ACTIVATE}"
    set +u
    # shellcheck disable=SC1090
    source "${VENV_ACTIVATE}"
    set -u
fi

# Ensure PyInstaller is installed inside the active (Python 3.12) venv
if ! python3 -m PyInstaller --version >/dev/null 2>&1; then
    echo "[Cura] Installing PyInstaller into active virtual environment..."
    python3 -m pip install --no-input pyinstaller
fi

# Run PyInstaller to build the standalone distribution directory
DIST_ROOT="${BUILD_DIR}/dist"
WORK_ROOT="${BUILD_DIR}/pyinstaller-work"
rm -rf "${DIST_ROOT}" "${WORK_ROOT}"
mkdir -p "${DIST_ROOT}" "${WORK_ROOT}"

echo "[Cura] Running PyInstaller (via $(which python3)) on ${SPEC_FILE}..."
python3 -m PyInstaller \
    --noconfirm \
    --clean \
    --distpath "${DIST_ROOT}" \
    --workpath "${WORK_ROOT}" \
    "${SPEC_FILE}"

APPDIR="${DIST_ROOT}/UltiMaker-Cura"
if [[ ! -d "${APPDIR}" ]]; then
    APPDIR="$(find "${DIST_ROOT}" -mindepth 1 -maxdepth 1 -type d | head -n 1 || true)"
fi
if [[ -z "${APPDIR}" || ! -d "${APPDIR}" ]]; then
    echo "[Cura] ERROR: PyInstaller did not produce a distribution directory under ${DIST_ROOT}."
    exit 1
fi

# Copy AppImage metadata (icons, desktop file, AppRun, appdata) using Cura's helper,
# then invoke appimagetool directly (skipping GPG signing).
echo "[Cura] Staging AppImage metadata in ${APPDIR}..."
/usr/bin/python3 -c '
import sys
sys.path.insert(0, "/src/packaging/AppImage")
import create_appimage
create_appimage.copy_metadata_files(sys.argv[1], sys.argv[2])
' "${APPDIR}" "${CURA_VERSION}"

# Ensure .DirIcon points to the main PNG icon
if [[ -f "${APPDIR}/cura-icon.png" && ! -e "${APPDIR}/.DirIcon" ]]; then
    ln -sf cura-icon.png "${APPDIR}/.DirIcon"
fi

APPIMAGE_NAME="Cura-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"
OUT_APPIMAGE="${OUT_DIR}/${APPIMAGE_NAME}"
echo "[Cura] Packaging AppImage: ${OUT_APPIMAGE}..."
appimagetool --appimage-extract-and-run "${APPDIR}" "${OUT_APPIMAGE}"
chmod +x "${OUT_APPIMAGE}"

echo "[Cura] Done: ${OUT_APPIMAGE}"
