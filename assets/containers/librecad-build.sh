#!/usr/bin/env bash
set -euo pipefail

# Expected mounts provided by Podman AppImage Builder:
#   /src   - LibreCAD git repository (https://github.com/LibreCAD/LibreCAD.git)
#   /build - Persistent build & ccache directory
#   /out   - Output directory for generated .AppImage

SRC_DIR="/src"
BUILD_DIR="/build"
OUT_DIR="/out"
APPDIR="${BUILD_DIR}/AppDir"
JOBS="$(nproc)"

export APPIMAGE_EXTRACT_AND_RUN=1
export LANG=C.UTF-8
export LC_ALL=C.UTF-8
export CCACHE_DIR="${BUILD_DIR}/ccache"
mkdir -p "${BUILD_DIR}/cmake" "${BUILD_DIR}/qmake" "${CCACHE_DIR}" "${OUT_DIR}"

echo "[LibreCAD] Ensuring git safe.directory..."
git config --global --add safe.directory "${SRC_DIR}" || true
if [[ -f "${SRC_DIR}/.gitmodules" ]]; then
    echo "[LibreCAD] Initializing git submodules..."
    git -C "${SRC_DIR}" submodule update --init --recursive --depth 1
fi

rm -rf "${APPDIR}"
mkdir -p "${APPDIR}/usr/bin" "${APPDIR}/usr/share/applications" "${APPDIR}/usr/share/icons/hicolor/scalable/apps"

if [[ -f "${SRC_DIR}/CMakeLists.txt" ]]; then
    echo "[LibreCAD] Configuring CMake (${JOBS} jobs)..."
    cmake -S "${SRC_DIR}" -B "${BUILD_DIR}/cmake" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache \
        -DCMAKE_CXX_COMPILER_LAUNCHER=ccache

    echo "[LibreCAD] Building with CMake..."
    cmake --build "${BUILD_DIR}/cmake" --parallel "${JOBS}"

    echo "[LibreCAD] Installing into AppDir..."
    if ! DESTDIR="${APPDIR}" cmake --install "${BUILD_DIR}/cmake"; then
        echo "[LibreCAD] WARNING: cmake --install failed or not defined; staging built binary manually."
    fi
else
    echo "[LibreCAD] No CMakeLists.txt found; building with qmake6..."
    QMAKE_BIN="$(command -v qmake6 || command -v qt6-qmake || command -v qmake || true)"
    if [[ -z "${QMAKE_BIN}" ]]; then
        echo "[LibreCAD] ERROR: Could not find qmake6/qmake."
        exit 1
    fi
    cd "${BUILD_DIR}/qmake"
    "${QMAKE_BIN}" -r "${SRC_DIR}/librecad.pro"
    make -j"${JOBS}"
fi

# Locate executable if install step did not place it under usr/bin/
LIBRECAD_BIN="${APPDIR}/usr/bin/librecad"
if [[ ! -x "${LIBRECAD_BIN}" ]]; then
    FOUND_BIN="$(find "${BUILD_DIR}/cmake" "${BUILD_DIR}/qmake" "${SRC_DIR}/unix" -maxdepth 4 -type f -name 'librecad' -executable 2>/dev/null | head -n 1 || true)"
    if [[ -z "${FOUND_BIN}" ]]; then
        echo "[LibreCAD] ERROR: Could not locate compiled librecad binary."
        exit 1
    fi
    cp -f "${FOUND_BIN}" "${LIBRECAD_BIN}"
    chmod +x "${LIBRECAD_BIN}"
fi

# Stage LibreCAD resources if not already installed into usr/share/librecad
if [[ ! -d "${APPDIR}/usr/share/librecad" ]]; then
    for res_dir in "${BUILD_DIR}/cmake/unix/resources" "${BUILD_DIR}/qmake/unix/resources" "${SRC_DIR}/unix/resources" "${SRC_DIR}/librecad/support"; do
        if [[ -d "${res_dir}" ]]; then
            echo "[LibreCAD] Copying resources from ${res_dir}..."
            mkdir -p "${APPDIR}/usr/share/librecad"
            cp -a "${res_dir}/." "${APPDIR}/usr/share/librecad/"
            break
        fi
    done
fi

# Stage plugins (e.g. dxf/svg/etc.) if present in build output
if [[ ! -d "${APPDIR}/usr/lib/librecad" ]]; then
    for plg_dir in "${BUILD_DIR}/cmake/unix/resources/plugins" "${BUILD_DIR}/qmake/unix/resources/plugins" "${SRC_DIR}/unix/resources/plugins"; do
        if [[ -d "${plg_dir}" ]]; then
            mkdir -p "${APPDIR}/usr/lib/librecad"
            cp -a "${plg_dir}/." "${APPDIR}/usr/lib/librecad/"
            break
        fi
    done
fi

echo "[LibreCAD] Preparing AppImage metadata..."
DESKTOP_FILE="$(find "${APPDIR}/usr/share/applications" -name '*.desktop' | head -n 1 || true)"
if [[ -z "${DESKTOP_FILE}" ]]; then
    SRC_DESKTOP="$(find "${SRC_DIR}/desktop" -maxdepth 2 -name '*librecad*.desktop' 2>/dev/null | head -n 1 || true)"
    DESKTOP_FILE="${APPDIR}/usr/share/applications/librecad.desktop"
    if [[ -n "${SRC_DESKTOP}" && -f "${SRC_DESKTOP}" ]]; then
        cp -f "${SRC_DESKTOP}" "${DESKTOP_FILE}"
    else
        cat > "${DESKTOP_FILE}" <<'EOF'
[Desktop Entry]
Name=LibreCAD
Comment=2D CAD Drawing Application
Exec=librecad %F
Icon=librecad
Terminal=false
Type=Application
Categories=Graphics;Engineering;
EOF
    fi
fi

ICON_NAME="$(grep -m1 '^Icon=' "${DESKTOP_FILE}" | cut -d= -f2- || echo 'librecad')"
ICON_DEST=""
for size in 512x512 256x256 128x128 64x64 48x48 32x32 16x16; do
    CAND="${APPDIR}/usr/share/icons/hicolor/${size}/apps/${ICON_NAME}.png"
    if [[ -f "${CAND}" ]]; then
        ICON_DEST="${APPDIR}/${ICON_NAME}.png"
        cp -f "${CAND}" "${ICON_DEST}"
        ln -sf "${ICON_NAME}.png" "${APPDIR}/.DirIcon"
        break
    fi
done
if [[ -z "${ICON_DEST}" ]]; then
    ICON_FILE="$(find "${APPDIR}/usr/share/icons" "${SRC_DIR}/librecad/res" "${SRC_DIR}/desktop" \
        \( -name 'librecad*.svg' -o -name 'librecad*.png' \) 2>/dev/null | head -n 1 || true)"
    if [[ -n "${ICON_FILE}" && -f "${ICON_FILE}" ]]; then
        EXT="${ICON_FILE##*.}"
        ICON_DEST="${APPDIR}/${ICON_NAME}.${EXT}"
        cp -f "${ICON_FILE}" "${ICON_DEST}"
        ln -sf "${ICON_NAME}.${EXT}" "${APPDIR}/.DirIcon"
    fi
fi

echo "[LibreCAD] Bundling Qt6 plugins..."
MULTIARCH="$(gcc -dumpmachine 2>/dev/null || echo x86_64-linux-gnu)"
QT6_PLUGINS_SRC="/usr/lib/${MULTIARCH}/qt6/plugins"
if [[ -d "${QT6_PLUGINS_SRC}" ]]; then
    mkdir -p "${APPDIR}/usr/plugins"
    for pdir in \
        platforms \
        xcbglintegrations \
        egldeviceintegrations \
        imageformats \
        iconengines \
        platforminputcontexts \
        platformthemes \
        styles \
        printsupport \
        tls \
        generic \
        wayland-shell-integration \
        wayland-graphics-integration-client \
        wayland-decoration-client; do
        if [[ -d "${QT6_PLUGINS_SRC}/${pdir}" ]]; then
            cp -a "${QT6_PLUGINS_SRC}/${pdir}" "${APPDIR}/usr/plugins/"
        fi
    done
fi

cat > "${APPDIR}/usr/bin/qt.conf" <<'EOF'
[Paths]
Prefix = ..
Plugins = plugins
Libraries = lib
EOF

APPRUN_SCRIPT="${BUILD_DIR}/AppRun"
cat > "${APPRUN_SCRIPT}" <<EOF
#!/usr/bin/env bash
HERE="\$(dirname "\$(readlink -f "\${0}")")"
export LD_LIBRARY_PATH="\${HERE}/usr/lib:\${HERE}/usr/lib/${MULTIARCH}\${LD_LIBRARY_PATH:+:\${LD_LIBRARY_PATH}}"
export QT_PLUGIN_PATH="\${HERE}/usr/plugins"
if [[ -z "\${QT_QPA_PLATFORM:-}" ]]; then
    if [[ ! -f "\${HERE}/usr/plugins/platforms/libqwayland-generic.so" && ! -f "\${HERE}/usr/plugins/platforms/libqwayland-egl.so" ]]; then
        export QT_QPA_PLATFORM=xcb
    fi
fi
exec "\${HERE}/usr/bin/librecad" "\$@"
EOF
chmod +x "${APPRUN_SCRIPT}"

echo "[LibreCAD] Running linuxdeploy..."
MULTIARCH_LIB_DIR="${APPDIR}/usr/lib/${MULTIARCH}"
if [[ -d "${MULTIARCH_LIB_DIR}" ]]; then
    export LD_LIBRARY_PATH="${MULTIARCH_LIB_DIR}:${APPDIR}/usr/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
else
    export LD_LIBRARY_PATH="${APPDIR}/usr/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
fi

DEPLOY_DEPS_ARGS=()
if [[ -d "${APPDIR}/usr/plugins" ]]; then
    while IFS= read -r -d '' plugin_so; do
        DEPLOY_DEPS_ARGS+=(--deploy-deps-only "${plugin_so}")
    done < <(find "${APPDIR}/usr/plugins" -type f -name '*.so' -print0)
fi

linuxdeploy \
    --appdir "${APPDIR}" \
    --executable "${LIBRECAD_BIN}" \
    --desktop-file "${DESKTOP_FILE}" \
    --custom-apprun "${APPRUN_SCRIPT}" \
    ${ICON_DEST:+--icon-file "${ICON_DEST}"} \
    "${DEPLOY_DEPS_ARGS[@]}"

GIT_REV="$(git -C "${SRC_DIR}" rev-parse --short HEAD 2>/dev/null || echo 'local')"
DATE_TAG="$(date -u +%Y%m%d)"
ARCH="$(uname -m)"
OUT_FILE="${OUT_DIR}/LibreCAD-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"

echo "[LibreCAD] Packaging ${OUT_FILE}..."
ARCH="${ARCH}" appimagetool "${APPDIR}" "${OUT_FILE}"
chmod +x "${OUT_FILE}"

echo "[LibreCAD] Done: ${OUT_FILE}"
