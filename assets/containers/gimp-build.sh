#!/usr/bin/env bash
set -euo pipefail

# Expected mounts provided by Podman AppImage Builder:
#   /src   - GIMP git repository (https://gitlab.gnome.org/GNOME/gimp.git)
#   /build - Persistent Meson build & ccache directory
#   /out   - Output directory for generated .AppImage

SRC_DIR="/src"
BUILD_DIR="/build"
OUT_DIR="/out"
MESON_DIR="${BUILD_DIR}/meson"
APPDIR="${BUILD_DIR}/AppDir"
JOBS="$(nproc)"

export APPIMAGE_EXTRACT_AND_RUN=1
export CCACHE_DIR="${BUILD_DIR}/ccache"
export CC="ccache gcc"
export CXX="ccache g++"
mkdir -p "${BUILD_DIR}" "${CCACHE_DIR}" "${OUT_DIR}"

echo "[GIMP] Ensuring git safe.directory..."
git config --global --add safe.directory "${SRC_DIR}" || true

if [[ ! -f "${MESON_DIR}/build.ninja" ]]; then
    echo "[GIMP] Configuring Meson (${JOBS} jobs)..."
    meson setup "${MESON_DIR}" "${SRC_DIR}" \
        --prefix=/usr \
        --buildtype=release \
        -Dgtk-doc=false \
        -Dman=false
else
    echo "[GIMP] Reconfiguring existing Meson build..."
    meson setup --reconfigure "${MESON_DIR}" "${SRC_DIR}" \
        --prefix=/usr \
        --buildtype=release \
        -Dgtk-doc=false \
        -Dman=false
fi

echo "[GIMP] Building..."
meson compile -C "${MESON_DIR}" -j "${JOBS}"

echo "[GIMP] Installing into AppDir..."
rm -rf "${APPDIR}"
DESTDIR="${APPDIR}" meson install -C "${MESON_DIR}" --no-rebuild

echo "[GIMP] Preparing AppImage metadata..."
mkdir -p "${APPDIR}/usr/share/applications"

DESKTOP_FILE="$(find "${APPDIR}/usr/share/applications" -name '*.desktop' | head -n 1 || true)"
if [[ -z "${DESKTOP_FILE}" ]]; then
    DESKTOP_FILE="${APPDIR}/usr/share/applications/org.gimp.GIMP.desktop"
    cat > "${DESKTOP_FILE}" <<'EOF'
[Desktop Entry]
Name=GIMP
Comment=GNU Image Manipulation Program
Exec=gimp %U
Icon=gimp
Terminal=false
Type=Application
Categories=Graphics;2DGraphics;RasterGraphics;
EOF
fi

GIMP_EXE="$(find "${APPDIR}/usr/bin" -maxdepth 1 -type f -name 'gimp*' | grep -E '/gimp(-[0-9]+\.[0-9]+)?$' | head -n 1 || true)"
if [[ -z "${GIMP_EXE}" ]]; then
    echo "[GIMP] ERROR: Could not locate GIMP executable in ${APPDIR}/usr/bin"
    exit 1
fi

ICON_FILE="$(find "${APPDIR}/usr/share/icons" "${SRC_DIR}/desktop" -name '*gimp*.svg' -o -name '*gimp*.png' 2>/dev/null | head -n 1 || true)"
if [[ -n "${ICON_FILE}" && -f "${ICON_FILE}" ]]; then
    EXT="${ICON_FILE##*.}"
    cp -f "${ICON_FILE}" "${APPDIR}/gimp.${EXT}"
    ICON_ARG="--icon-file ${APPDIR}/gimp.${EXT}"
else
    ICON_ARG=""
fi

echo "[GIMP] Running linuxdeploy..."
# shellcheck disable=SC2086
linuxdeploy \
    --appdir "${APPDIR}" \
    --executable "${GIMP_EXE}" \
    --desktop-file "${DESKTOP_FILE}" \
    ${ICON_ARG}

GIT_REV="$(git -C "${SRC_DIR}" rev-parse --short HEAD 2>/dev/null || echo 'local')"
DATE_TAG="$(date -u +%Y%m%d)"
ARCH="$(uname -m)"
OUT_FILE="${OUT_DIR}/GIMP-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"

echo "[GIMP] Packaging ${OUT_FILE}..."
ARCH="${ARCH}" appimagetool "${APPDIR}" "${OUT_FILE}"
chmod +x "${OUT_FILE}"

echo "[GIMP] Done: ${OUT_FILE}"
