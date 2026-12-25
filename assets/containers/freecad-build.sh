#!/usr/bin/env bash
set -euo pipefail

# Expected mounts provided by Podman AppImage Builder:
#   /src   - FreeCAD git repository
#   /build - Persistent CMake build & ccache directory
#   /out   - Output directory for generated .AppImage

SRC_DIR="/src"
BUILD_DIR="/build"
OUT_DIR="/out"
APPDIR="${BUILD_DIR}/AppDir"
JOBS="$(nproc)"

export APPIMAGE_EXTRACT_AND_RUN=1
export CCACHE_DIR="${BUILD_DIR}/ccache"
mkdir -p "${BUILD_DIR}/cmake" "${CCACHE_DIR}" "${OUT_DIR}"

echo "[FreeCAD] Ensuring git submodules are initialized..."
git config --global --add safe.directory "${SRC_DIR}" || true
git -C "${SRC_DIR}" submodule update --init --recursive

echo "[FreeCAD] Configuring CMake (${JOBS} jobs)..."
cmake -S "${SRC_DIR}" -B "${BUILD_DIR}/cmake" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DBUILD_TEST=OFF \
    -DENABLE_DEVELOPER_TESTS=OFF \
    -DFREECAD_USE_PCL=OFF \
    -DFREECAD_QT_VERSION=6 \
    -DPYTHON_EXECUTABLE=/usr/bin/python3

echo "[FreeCAD] Building..."
cmake --build "${BUILD_DIR}/cmake" --parallel "${JOBS}"

echo "[FreeCAD] Installing into AppDir..."
rm -rf "${APPDIR}"
DESTDIR="${APPDIR}" cmake --install "${BUILD_DIR}/cmake"

echo "[FreeCAD] Preparing AppImage metadata..."
mkdir -p "${APPDIR}/usr/share/applications" "${APPDIR}/usr/share/icons/hicolor/scalable/apps"

DESKTOP_FILE="$(find "${APPDIR}/usr/share/applications" -name '*.desktop' | head -n 1 || true)"
if [[ -z "${DESKTOP_FILE}" ]]; then
    DESKTOP_FILE="${APPDIR}/usr/share/applications/org.freecad.FreeCAD.desktop"
    cat > "${DESKTOP_FILE}" <<'EOF'
[Desktop Entry]
Name=FreeCAD
Comment=Feature based Parametric Modeler
Exec=FreeCAD %F
Icon=freecad
Terminal=false
Type=Application
Categories=Graphics;Science;Engineering;
EOF
fi

ICON_FILE="$(find "${APPDIR}/usr/share/icons" "${SRC_DIR}/src/Gui/Icons" -name '*freecad*.svg' -o -name '*FreeCAD*.svg' 2>/dev/null | head -n 1 || true)"
if [[ -n "${ICON_FILE}" && -f "${ICON_FILE}" ]]; then
    cp -f "${ICON_FILE}" "${APPDIR}/freecad.svg"
fi

echo "[FreeCAD] Running linuxdeploy..."
linuxdeploy \
    --appdir "${APPDIR}" \
    --executable "${APPDIR}/usr/bin/FreeCAD" \
    --desktop-file "${DESKTOP_FILE}" \
    ${ICON_FILE:+--icon-file "${APPDIR}/freecad.svg"}

GIT_REV="$(git -C "${SRC_DIR}" rev-parse --short HEAD 2>/dev/null || echo 'local')"
DATE_TAG="$(date -u +%Y%m%d)"
ARCH="$(uname -m)"
OUT_FILE="${OUT_DIR}/FreeCAD-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"

echo "[FreeCAD] Packaging ${OUT_FILE}..."
ARCH="${ARCH}" appimagetool "${APPDIR}" "${OUT_FILE}"
chmod +x "${OUT_FILE}"

echo "[FreeCAD] Done: ${OUT_FILE}"
