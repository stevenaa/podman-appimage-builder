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

if [[ -f "${SRC_DIR}/.gitmodules" ]]; then
    echo "[GIMP] Initializing git submodules..."
    git -C "${SRC_DIR}" submodule update --init --recursive --depth 1
fi

if [[ ! -f "${MESON_DIR}/build.ninja" ]]; then
    echo "[GIMP] Configuring Meson (${JOBS} jobs)..."
    meson setup "${MESON_DIR}" "${SRC_DIR}" \
        --prefix=/usr \
        --buildtype=release \
        -Dgi-docgen=disabled
else
    echo "[GIMP] Reconfiguring existing Meson build..."
    meson setup --reconfigure "${MESON_DIR}" "${SRC_DIR}" \
        --prefix=/usr \
        --buildtype=release \
        -Dgi-docgen=disabled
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

echo "[GIMP] Bundling runtime plugins and data..."
MULTIARCH="$(gcc -dumpmachine 2>/dev/null || echo x86_64-linux-gnu)"
HOST_LIBDIR="/usr/lib/${MULTIARCH}"
APP_LIBDIR="${APPDIR}/usr/lib/${MULTIARCH}"
mkdir -p "${APP_LIBDIR}"

# BABL extensions & GEGL operations (required at runtime)
for plugdir in babl-0.1 gegl-0.4; do
    if [[ -d "${HOST_LIBDIR}/${plugdir}" ]]; then
        rm -rf "${APP_LIBDIR:?}/${plugdir}"
        cp -a "${HOST_LIBDIR}/${plugdir}" "${APP_LIBDIR}/"
    fi
done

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

# Merge host GObject Introspection typelibs without overwriting GIMP's own
if [[ -d "${HOST_LIBDIR}/girepository-1.0" ]]; then
    mkdir -p "${APP_LIBDIR}/girepository-1.0"
    cp -an "${HOST_LIBDIR}/girepository-1.0/." "${APP_LIBDIR}/girepository-1.0/" || true
fi

# GLib GSettings schemas
if [[ -d "/usr/share/glib-2.0/schemas" ]]; then
    mkdir -p "${APPDIR}/usr/share/glib-2.0/schemas"
    cp -an "/usr/share/glib-2.0/schemas/." "${APPDIR}/usr/share/glib-2.0/schemas/" || true
    if command -v glib-compile-schemas >/dev/null 2>&1; then
        glib-compile-schemas "${APPDIR}/usr/share/glib-2.0/schemas" || true
    fi
fi

# Detect versioned directories inside AppDir (e.g. gimp/3.0, babl-0.1, gegl-0.4)
BABL_DIR_NAME="$(basename "$(find "${APP_LIBDIR}" -maxdepth 1 -type d -name 'babl-*' | head -n 1 || echo babl-0.1)")"
GEGL_DIR_NAME="$(basename "$(find "${APP_LIBDIR}" -maxdepth 1 -type d -name 'gegl-*' | head -n 1 || echo gegl-0.4)")"
GDK_PIXBUF_VER_DIR="$(find "${APP_LIBDIR}/gdk-pixbuf-2.0" -maxdepth 1 -type d -name '[0-9]*' | head -n 1 || true)"
GDK_PIXBUF_VER="$(basename "${GDK_PIXBUF_VER_DIR:-2.10.0}")"
GIMP_EXE_NAME="$(basename "${GIMP_EXE}")"

APPRUN_SCRIPT="${BUILD_DIR}/AppRun"
cat > "${APPRUN_SCRIPT}" <<EOF
#!/usr/bin/env bash
HERE="\$(dirname "\$(readlink -f "\${0}")")"
APP_LIBDIR="\${HERE}/usr/lib/${MULTIARCH}"

export PATH="\${HERE}/usr/bin\${PATH:+:\${PATH}}"
export LD_LIBRARY_PATH="\${HERE}/usr/lib:\${APP_LIBDIR}\${LD_LIBRARY_PATH:+:\${LD_LIBRARY_PATH}}"
export XDG_DATA_DIRS="\${HERE}/usr/share:\${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
export BABL_PATH="\${APP_LIBDIR}/${BABL_DIR_NAME}"
export GEGL_PATH="\${APP_LIBDIR}/${GEGL_DIR_NAME}"
export GIMP3_DATADIR="\${HERE}/usr/share/gimp/3.0"
export GIMP3_LOCALEDIR="\${HERE}/usr/share/locale"
export GIMP3_SYSCONFDIR="\${HERE}/etc/gimp/3.0"
export GIMP3_PLUGINDIR="\${APP_LIBDIR}/gimp/3.0"
export GSETTINGS_SCHEMA_DIR="\${HERE}/usr/share/glib-2.0/schemas"
export GI_TYPELIB_PATH="\${APP_LIBDIR}/girepository-1.0\${GI_TYPELIB_PATH:+:\${GI_TYPELIB_PATH}}"
export GIO_MODULE_DIR="\${APP_LIBDIR}/gio/modules"
export GDK_PIXBUF_MODULEDIR="\${APP_LIBDIR}/gdk-pixbuf-2.0/${GDK_PIXBUF_VER}/loaders"

if [[ -f "\${APP_LIBDIR}/gdk-pixbuf-2.0/${GDK_PIXBUF_VER}/loaders.cache" ]]; then
    CACHE_TMP="\${TMPDIR:-/tmp}/gimp-appimage-gdk-pixbuf-loaders-\$\$.cache"
    sed "s|/usr/lib/${MULTIARCH}/gdk-pixbuf-2.0/|\${APP_LIBDIR}/gdk-pixbuf-2.0/|g" \
        "\${APP_LIBDIR}/gdk-pixbuf-2.0/${GDK_PIXBUF_VER}/loaders.cache" > "\${CACHE_TMP}" && \
        export GDK_PIXBUF_MODULE_FILE="\${CACHE_TMP}"
fi

exec "\${HERE}/usr/bin/${GIMP_EXE_NAME}" "\$@"
EOF
chmod +x "${APPRUN_SCRIPT}"

echo "[GIMP] Running linuxdeploy..."
if [[ -d "${APP_LIBDIR}" ]]; then
    export LD_LIBRARY_PATH="${APP_LIBDIR}:${APPDIR}/usr/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
else
    export LD_LIBRARY_PATH="${APPDIR}/usr/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
fi

DEPLOY_DEPS_ARGS=()
for d in \
    "${APP_LIBDIR}/${BABL_DIR_NAME}" \
    "${APP_LIBDIR}/${GEGL_DIR_NAME}" \
    "${APP_LIBDIR}/gdk-pixbuf-2.0/${GDK_PIXBUF_VER}/loaders" \
    "${APP_LIBDIR}/gio/modules" \
    "${APP_LIBDIR}/gimp/3.0/modules"; do
    if [[ -d "${d}" ]]; then
        while IFS= read -r -d '' plugin_so; do
            DEPLOY_DEPS_ARGS+=(--deploy-deps-only "${plugin_so}")
        done < <(find "${d}" -type f -name '*.so*' -print0)
    fi
done

# shellcheck disable=SC2086
linuxdeploy \
    --appdir "${APPDIR}" \
    --executable "${GIMP_EXE}" \
    --desktop-file "${DESKTOP_FILE}" \
    --custom-apprun "${APPRUN_SCRIPT}" \
    ${ICON_ARG} \
    "${DEPLOY_DEPS_ARGS[@]}"

GIT_REV="$(git -C "${SRC_DIR}" rev-parse --short HEAD 2>/dev/null || echo 'local')"
DATE_TAG="$(date -u +%Y%m%d)"
ARCH="$(uname -m)"
OUT_FILE="${OUT_DIR}/GIMP-${DATE_TAG}-${GIT_REV}-${ARCH}.AppImage"

echo "[GIMP] Packaging ${OUT_FILE}..."
ARCH="${ARCH}" appimagetool "${APPDIR}" "${OUT_FILE}"
chmod +x "${OUT_FILE}"

echo "[GIMP] Done: ${OUT_FILE}"
