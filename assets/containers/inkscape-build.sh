#!/usr/bin/env bash
set -euo pipefail

# Expected mounts provided by Podman AppImage Builder:
#   /src   - Inkscape git repository (https://gitlab.com/inkscape/inkscape.git)
#   /build - Persistent CMake build & ccache directory
#   /out   - Output directory for generated .AppImage

SRC_DIR="/src"
BUILD_DIR="/build"
OUT_DIR="/out"
CMAKE_DIR="${BUILD_DIR}/cmake"
APPDIR="${BUILD_DIR}/AppDir"
JOBS="$(nproc)"

export APPIMAGE_EXTRACT_AND_RUN=1
export LANG=C.UTF-8
export LC_ALL=C.UTF-8
export CCACHE_DIR="${BUILD_DIR}/ccache"
mkdir -p "${CMAKE_DIR}" "${CCACHE_DIR}" "${OUT_DIR}"

echo "[Inkscape] Ensuring git safe.directory..."
git config --global --add safe.directory "${SRC_DIR}" || true

if [[ -f "${SRC_DIR}/.gitmodules" ]]; then
    echo "[Inkscape] Initializing git submodules..."
    git -C "${SRC_DIR}" submodule update --init --recursive --depth 1
fi

echo "[Inkscape] Configuring CMake (${JOBS} jobs)..."
cmake -S "${SRC_DIR}" -B "${CMAKE_DIR}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DBUILD_TESTING=OFF

echo "[Inkscape] Building..."
cmake --build "${CMAKE_DIR}" --parallel "${JOBS}"

echo "[Inkscape] Installing into AppDir..."
rm -rf "${APPDIR}"
DESTDIR="${APPDIR}" cmake --install "${CMAKE_DIR}"

echo "[Inkscape] Preparing AppImage metadata..."
mkdir -p "${APPDIR}/usr/share/applications"

DESKTOP_FILE="$(find "${APPDIR}/usr/share/applications" -name '*.desktop' | head -n 1 || true)"
if [[ -z "${DESKTOP_FILE}" ]]; then
    DESKTOP_FILE="${APPDIR}/usr/share/applications/org.inkscape.Inkscape.desktop"
    cat > "${DESKTOP_FILE}" <<'EOF'
[Desktop Entry]
Name=Inkscape
Comment=Vector Graphics Editor
Exec=inkscape %F
Icon=org.inkscape.Inkscape
Terminal=false
Type=Application
Categories=Graphics;VectorGraphics;GTK;
EOF
fi

INKSCAPE_EXE="${APPDIR}/usr/bin/inkscape"
if [[ ! -f "${INKSCAPE_EXE}" ]]; then
    INKSCAPE_EXE="$(find "${APPDIR}/usr/bin" -maxdepth 1 -type f -name 'inkscape*' | head -n 1 || true)"
fi
if [[ -z "${INKSCAPE_EXE}" || ! -f "${INKSCAPE_EXE}" ]]; then
    echo "[Inkscape] ERROR: Could not locate Inkscape executable in ${APPDIR}/usr/bin"
    exit 1
fi

ICON_FILE="$(find "${APPDIR}/usr/share/icons" "${SRC_DIR}/share/branding" -name '*inkscape*.svg' -o -name '*Inkscape*.svg' -o -name '*inkscape*.png' 2>/dev/null | head -n 1 || true)"
if [[ -n "${ICON_FILE}" && -f "${ICON_FILE}" ]]; then
    EXT="${ICON_FILE##*.}"
    cp -f "${ICON_FILE}" "${APPDIR}/org.inkscape.Inkscape.${EXT}"
    ICON_ARG="--icon-file ${APPDIR}/org.inkscape.Inkscape.${EXT}"
else
    ICON_ARG=""
fi

echo "[Inkscape] Bundling runtime plugins and data..."
MULTIARCH="$(gcc -dumpmachine 2>/dev/null || echo x86_64-linux-gnu)"
HOST_LIBDIR="/usr/lib/${MULTIARCH}"
APP_LIBDIR="${APPDIR}/usr/lib/${MULTIARCH}"
mkdir -p "${APP_LIBDIR}"

# GDK-Pixbuf loaders
if [[ -d "${HOST_LIBDIR}/gdk-pixbuf-2.0" ]]; then
    rm -rf "${APP_LIBDIR}/gdk-pixbuf-2.0"
    cp -a "${HOST_LIBDIR}/gdk-pixbuf-2.0" "${APP_LIBDIR}/"
fi

# GIO modules
if [[ -d "${HOST_LIBDIR}/gio/modules" ]]; then
    mkdir -p "${APP_LIBDIR}/gio"
    rm -rf "${APP_LIBDIR}/gio/modules"
    cp -a "${HOST_LIBDIR}/gio/modules" "${APP_LIBDIR}/gio/"
fi

# GLib GSettings schemas
if [[ -d "/usr/share/glib-2.0/schemas" ]]; then
    mkdir -p "${APPDIR}/usr/share/glib-2.0/schemas"
    cp -an "/usr/share/glib-2.0/schemas/." "${APPDIR}/usr/share/glib-2.0/schemas/" || true
    if command -v glib-compile-schemas >/dev/null 2>&1; then
        glib-compile-schemas "${APPDIR}/usr/share/glib-2.0/schemas" || true
    fi
fi

GDK_PIXBUF_VER_DIR="$(find "${APP_LIBDIR}/gdk-pixbuf-2.0" -maxdepth 1 -type d -name '[0-9]*' | head -n 1 || true)"
GDK_PIXBUF_VER="$(basename "${GDK_PIXBUF_VER_DIR:-2.10.0}")"
INKSCAPE_EXE_NAME="$(basename "${INKSCAPE_EXE}")"

APPRUN_SCRIPT="${BUILD_DIR}/AppRun"
cat > "${APPRUN_SCRIPT}" <<EOF
#!/usr/bin/env bash
HERE="\$(dirname "\$(readlink -f "\${0}")")"
APP_LIBDIR="\${HERE}/usr/lib/${MULTIARCH}"

export PATH="\${HERE}/usr/bin\${PATH:+:\${PATH}}"
export LD_LIBRARY_PATH="\${HERE}/usr/lib:\${APP_LIBDIR}\${LD_LIBRARY_PATH:+:\${LD_LIBRARY_PATH}}"
export XDG_DATA_DIRS="\${HERE}/usr/share:\${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
export INKSCAPE_DATADIR="\${HERE}/usr/share"
export INKSCAPE_LOCALEDIR="\${HERE}/usr/share/locale"
export GSETTINGS_SCHEMA_DIR="\${HERE}/usr/share/glib-2.0/schemas"
export GIO_MODULE_DIR="\${APP_LIBDIR}/gio/modules"
export GDK_PIXBUF_MODULEDIR="\${APP_LIBDIR}/gdk-pixbuf-2.0/${GDK_PIXBUF_VER}/loaders"

if [[ -f "\${APP_LIBDIR}/gdk-pixbuf-2.0/${GDK_PIXBUF_VER}/loaders.cache" ]]; then
    CACHE_TMP="\${TMPDIR:-/tmp}/inkscape-appimage-gdk-pixbuf-loaders-\$\$.cache"
    sed "s|/usr/lib/${MULTIARCH}/gdk-pixbuf-2.0/|\${APP_LIBDIR}/gdk-pixbuf-2.0/|g" \
        "\${APP_LIBDIR}/gdk-pixbuf-2.0/${GDK_PIXBUF_VER}/loaders.cache" > "\${CACHE_TMP}" && \
        export GDK_PIXBUF_MODULE_FILE="\${CACHE_TMP}"
fi

exec "\${HERE}/usr/bin/${INKSCAPE_EXE_NAME}" "\$@"
EOF
chmod +x "${APPRUN_SCRIPT}"

echo "[Inkscape] Running linuxdeploy..."
if [[ -d "${APP_LIBDIR}" ]]; then
    export LD_LIBRARY_PATH="${APP_LIBDIR}:${APPDIR}/usr/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
else
    export LD_LIBRARY_PATH="${APPDIR}/usr/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
fi

DEPLOY_DEPS_ARGS=()
for d in \
    "${APP_LIBDIR}/gdk-pixbuf-2.0/${GDK_PIXBUF_VER}/loaders" \
    "${APP_LIBDIR}/gio/modules" \
    "${APP_LIBDIR}/inkscape"; do
    if [[ -d "${d}" ]]; then
        while IFS= read -r -d '' plugin_so; do
            DEPLOY_DEPS_ARGS+=(--deploy-deps-only "${plugin_so}")
        done < <(find "${d}" -type f -name '*.so*' -print0)
    fi
done

# shellcheck disable=SC2086
linuxdeploy \
    --appdir "${APPDIR}" \
    --executable "${INKSCAPE_EXE}" \
    --desktop-file "${DESKTOP_FILE}" \
    --custom-apprun "${APPRUN_SCRIPT}" \
    ${ICON_ARG} \
    "${DEPLOY_DEPS_ARGS[@]}"

GIT_REV="$(git -C "${SRC_DIR}" rev-parse --short HEAD 2>/dev/null || echo 'local')"
DATE_TAG="$(date -u +%Y%m%d)"
ARCH="$(uname -m)"
OUT_FILE="${OUT_DIR}/Inkscape-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"

echo "[Inkscape] Packaging ${OUT_FILE}..."
ARCH="${ARCH}" appimagetool "${APPDIR}" "${OUT_FILE}"
chmod +x "${OUT_FILE}"

echo "[Inkscape] Done: ${OUT_FILE}"
