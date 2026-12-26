#!/usr/bin/env bash
set -euo pipefail

# Expected mounts provided by Podman AppImage Builder:
#   /src   - CADCraft git repository (https://github.com/storytold/cadcraft.git)
#   /build - Persistent Cargo target & registry cache directory
#   /out   - Output directory for generated .AppImage

SRC_DIR="/src"
BUILD_DIR="/build"
OUT_DIR="/out"
APPDIR="${BUILD_DIR}/AppDir"

export APPIMAGE_EXTRACT_AND_RUN=1
export LANG=C.UTF-8
export LC_ALL=C.UTF-8
export RUSTUP_HOME="/usr/local/rustup"
export CARGO_HOME="${BUILD_DIR}/cargo"
export CARGO_TARGET_DIR="${BUILD_DIR}/target"
export PATH="/usr/local/cargo/bin:${CARGO_HOME}/bin:${PATH}"

mkdir -p "${CARGO_HOME}" "${CARGO_TARGET_DIR}" "${OUT_DIR}"

echo "[CADCraft] Ensuring git safe.directory..."
git config --global --add safe.directory "${SRC_DIR}" || true
if [[ -f "${SRC_DIR}/.gitmodules" ]]; then
    echo "[CADCraft] Initializing git submodules..."
    git -C "${SRC_DIR}" submodule update --init --recursive --depth 1
fi

echo "[CADCraft] Toolchain: $(rustc --version) / $(cargo --version)"

cd "${SRC_DIR}"
echo "[CADCraft] Building release binary (cargo build --release -p cadcraft)..."
cargo build --release -p cadcraft

CADCRAFT_BIN="${CARGO_TARGET_DIR}/release/cadcraft"
if [[ ! -x "${CADCRAFT_BIN}" ]]; then
    echo "[CADCraft] ERROR: Expected binary not found at ${CADCRAFT_BIN}."
    exit 1
fi

echo "[CADCraft] Staging AppDir..."
rm -rf "${APPDIR}"
mkdir -p "${APPDIR}/usr/bin" "${APPDIR}/usr/share/applications" "${APPDIR}/usr/share/icons/hicolor/scalable/apps"

cp -f "${CADCRAFT_BIN}" "${APPDIR}/usr/bin/cadcraft"
chmod +x "${APPDIR}/usr/bin/cadcraft"

DESKTOP_FILE="${APPDIR}/usr/share/applications/cadcraft.desktop"
SRC_DESKTOP="$(find "${SRC_DIR}" -maxdepth 4 -name '*cadcraft*.desktop' 2>/dev/null | head -n 1 || true)"
if [[ -n "${SRC_DESKTOP}" && -f "${SRC_DESKTOP}" ]]; then
    cp -f "${SRC_DESKTOP}" "${DESKTOP_FILE}"
else
    cat > "${DESKTOP_FILE}" <<'EOF'
[Desktop Entry]
Name=CADCraft
Comment=2D/3D CAD Application
Exec=cadcraft %F
Icon=cadcraft
Terminal=false
Type=Application
Categories=Graphics;Engineering;
EOF
fi

ICON_NAME="$(grep -m1 '^Icon=' "${DESKTOP_FILE}" | cut -d= -f2- || echo 'cadcraft')"
ICON_DEST=""
ICON_FILE=""
for cand in \
    "${SRC_DIR}/assets/app-icon/cadcraft-512.png" \
    "${SRC_DIR}/assets/app-icon/cadcraft-256.png" \
    "${SRC_DIR}/assets/app-icon/cadcraft-128.png" \
    "${SRC_DIR}/assets/app-icon/cadcraft-64.png"; do
    if [[ -f "${cand}" ]]; then
        ICON_FILE="${cand}"
        break
    fi
done
if [[ -z "${ICON_FILE}" ]]; then
    ICON_FILE="$(find "${SRC_DIR}" -maxdepth 5 \
        \( -name '*cadcraft*.svg' -o -name 'icon.svg' -o -name '*cadcraft-512*.png' -o -name '*cadcraft-256*.png' -o -name '*cadcraft-128*.png' -o -name '*cadcraft-64*.png' \) \
        -not -path '*/target/*' -not -path '*/.git/*' 2>/dev/null | head -n 1 || true)"
fi
if [[ -n "${ICON_FILE}" && -f "${ICON_FILE}" ]]; then
    EXT="${ICON_FILE##*.}"
    ICON_DEST="${APPDIR}/${ICON_NAME}.${EXT}"
    cp -f "${ICON_FILE}" "${ICON_DEST}"
    ln -sf "${ICON_NAME}.${EXT}" "${APPDIR}/.DirIcon"
else
    ICON_DEST="${APPDIR}/${ICON_NAME}.svg"
    cat > "${ICON_DEST}" <<'EOF'
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128">
  <rect width="128" height="128" rx="24" fill="#1e293b"/>
  <path d="M32 88L64 28l32 60H32z" fill="none" stroke="#38bdf8" stroke-width="8" stroke-linejoin="round"/>
  <circle cx="64" cy="70" r="10" fill="#38bdf8"/>
</svg>
EOF
    ln -sf "${ICON_NAME}.svg" "${APPDIR}/.DirIcon"
fi

echo "[CADCraft] Running linuxdeploy..."
linuxdeploy \
    --appdir "${APPDIR}" \
    --executable "${APPDIR}/usr/bin/cadcraft" \
    --desktop-file "${DESKTOP_FILE}" \
    --icon-file "${ICON_DEST}"

GIT_REV="$(git -C "${SRC_DIR}" rev-parse --short HEAD 2>/dev/null || echo 'local')"
DATE_TAG="$(date -u +%Y%m%d)"
ARCH="$(uname -m)"
OUT_FILE="${OUT_DIR}/CADCraft-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"

echo "[CADCraft] Packaging ${OUT_FILE}..."
ARCH="${ARCH}" appimagetool "${APPDIR}" "${OUT_FILE}"
chmod +x "${OUT_FILE}"

echo "[CADCraft] Done: ${OUT_FILE}"
