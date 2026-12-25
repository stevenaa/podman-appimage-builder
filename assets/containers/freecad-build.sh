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
export LANG=C.UTF-8
export LC_ALL=C.UTF-8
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

ICON_NAME="$(grep -m1 '^Icon=' "${DESKTOP_FILE}" | cut -d= -f2- || echo 'org.freecad.FreeCAD')"
ICON_PNG=""
for size in 512x512 256x256 128x128 64x64 48x48 32x32 16x16; do
    CAND="${APPDIR}/usr/share/icons/hicolor/${size}/apps/${ICON_NAME}.png"
    if [[ -f "${CAND}" ]]; then
        ICON_PNG="${CAND}"
        break
    fi
done
ICON_DEST=""
if [[ -n "${ICON_PNG}" ]]; then
    ICON_DEST="${APPDIR}/${ICON_NAME}.png"
    cp -f "${ICON_PNG}" "${ICON_DEST}"
    ln -sf "${ICON_NAME}.png" "${APPDIR}/.DirIcon"
else
    ICON_FILE="$(find "${APPDIR}/usr/share/icons" "${SRC_DIR}/src/Gui/Icons" -name '*freecad*.svg' -o -name '*FreeCAD*.svg' 2>/dev/null | head -n 1 || true)"
    if [[ -n "${ICON_FILE}" && -f "${ICON_FILE}" ]]; then
        ICON_DEST="${APPDIR}/${ICON_NAME}.svg"
        cp -f "${ICON_FILE}" "${ICON_DEST}"
        ln -sf "${ICON_NAME}.svg" "${APPDIR}/.DirIcon"
    fi
fi

echo "[FreeCAD] Bundling Python stdlib and site packages..."
PY_VER="$(/usr/bin/python3 -c 'import sys; print(f"{sys.version_info.major}.{sys.version_info.minor}")')"
mkdir -p "${APPDIR}/usr/lib/python3"
if [[ -d "/usr/lib/python${PY_VER}" ]]; then
    cp -a "/usr/lib/python${PY_VER}" "${APPDIR}/usr/lib/"
fi
if [[ -d "/usr/lib/python3/dist-packages" ]]; then
    cp -a "/usr/lib/python3/dist-packages" "${APPDIR}/usr/lib/python3/"
fi

echo "[FreeCAD] Bundling Qt6 plugins..."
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
        sqldrivers \
        tls \
        networkinformation \
        position \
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
export QML2_IMPORT_PATH="\${HERE}/usr/qml"
export PYTHONHOME="\${HERE}/usr"
export PYTHONPATH="\${HERE}/usr/lib/python3/dist-packages\${PYTHONPATH:+:\${PYTHONPATH}}"
export PYTHONDONTWRITEBYTECODE=1
if [[ -z "\${QT_QPA_PLATFORM:-}" ]]; then
    if [[ ! -f "\${HERE}/usr/plugins/platforms/libqwayland-generic.so" && ! -f "\${HERE}/usr/plugins/platforms/libqwayland-egl.so" ]]; then
        export QT_QPA_PLATFORM=xcb
    fi
fi
exec "\${HERE}/usr/bin/FreeCAD" "\$@"
EOF
chmod +x "${APPRUN_SCRIPT}"

echo "[FreeCAD] Running linuxdeploy..."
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
    --executable "${APPDIR}/usr/bin/FreeCAD" \
    --desktop-file "${DESKTOP_FILE}" \
    --custom-apprun "${APPRUN_SCRIPT}" \
    ${ICON_DEST:+--icon-file "${ICON_DEST}"} \
    "${DEPLOY_DEPS_ARGS[@]}"

GIT_REV="$(git -C "${SRC_DIR}" rev-parse --short HEAD 2>/dev/null || echo 'local')"
DATE_TAG="$(date -u +%Y%m%d)"
ARCH="$(uname -m)"
OUT_FILE="${OUT_DIR}/FreeCAD-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"

echo "[FreeCAD] Packaging ${OUT_FILE}..."
ARCH="${ARCH}" appimagetool "${APPDIR}" "${OUT_FILE}"
chmod +x "${OUT_FILE}"

echo "[FreeCAD] Done: ${OUT_FILE}"
