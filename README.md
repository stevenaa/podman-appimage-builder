# Podman AppImage Builder

A C++20 / Dear ImGui desktop tool for managing Git repositories and building standalone **AppImages** inside persistent **Podman** containers. Pre-configured with **FreeCAD**, and includes container recipes for **GIMP**, **Inkscape**, **Rayforge**, **UltiMaker Cura**, **LibreCAD**, **CADCraft**, and a generic template.

![Podman AppImage Builder](main.png)

## Features

- **Repositories (N) tab** with live count, auto-adjusting column widths, expanding/wrapping **Actions** column (`Update`, `Rebuild Image`, `Build`, `Log`, `Edit`, and a trashcan icon button to remove the repository), live status, **last built**, and **last updated** timestamps
- **Persistent Podman containers** (`<id>`) reused across builds with `ccache` and SELinux-safe `:Z` bind mounts; containers are stopped automatically when a build succeeds and on exit
- **Running Containers (N) tab** with live running count, `Show stopped (-a)` enabled by default, and per-container `Logs`, `Start` / `Stop`, `Delete`, and `Terminal` actions
- **Add / Edit / Remove repositories** with resizable modal, wrapped multiline inputs, optional **Base Image** override (`--from`) with presets (`debian:trixie-slim`, `debian:bookworm-slim`, `ubuntu:24.04`, `ubuntu:22.04`, `fedora:41`), custom Containerfile, image tag, build script, or inline custom command
- **Resizable layout splitters** between the repository table, word-wrapped details pane (showing the active `Base Image` from the Containerfile or override), and build output window
- **Live Build Output window** with per-repo log switching (auto-switches to **All Output** on **Update All Repos**), persistent log files (`Load Last Log`), filtering, auto-scroll, theme-aware color coding, optional selectable text mode, copy, and clear
- **Toolbar shortcuts**: `+ Add Repo`, `Update All Repos`, `Cancel`, `Open AppImages` (opens `<workspace>/appimages` via `xdg-open`), and live **CPU & RAM usage** readouts (updated once per second)
- **Themes, Settings & Window State**: `System` / `Dark` / `Light` theme selector, a **Settings** window for system font (`.ttf`/`.otf`) and font size, and saved window size/position/maximized state restored on startup

## Container Recipes

| Target | Containerfile | Build Script |
| --- | --- | --- |
| FreeCAD (`main`, Qt6) | `assets/containers/freecad.Containerfile` | `assets/containers/freecad-build.sh` |
| GIMP 3 | `assets/containers/gimp.Containerfile` | `assets/containers/gimp-build.sh` |
| Inkscape (`1.4.x`) | `assets/containers/inkscape.Containerfile` | `assets/containers/inkscape-build.sh` |
| Rayforge (`main`, GTK4/Pixi) | `assets/containers/rayforge.Containerfile` | `assets/containers/rayforge-build.sh` |
| UltiMaker Cura (`main`, Conan 2) | `assets/containers/cura.Containerfile` | `assets/containers/cura-build.sh` |
| LibreCAD (`master`, Qt6) | `assets/containers/librecad.Containerfile` | `assets/containers/librecad-build.sh` |
| CADCraft (`main`, Rust) | `assets/containers/cadcraft.Containerfile` | `assets/containers/cadcraft-build.sh` |
| Generic template | `assets/containers/generic.Containerfile` | *(custom command)* |

## Dependencies

- `g++` (C++20)
- `make`
- `pkg-config`
- `glfw3`, OpenGL (`gl`), and `libpng` dev headers
- `nlohmann-json` header (`<nlohmann/json.hpp>`)
- `git`
- `podman`
- Dear ImGui v1.91.8 (vendored in `third_party/imgui`)

## Build & Run

Clone with submodules (Dear ImGui is vendored as a submodule at `third_party/imgui`):

```bash
git clone --recursive https://github.com/stevenaa/podman-appimage-builder.git
cd podman-appimage-builder
```

```bash
make          # Build release binary -> build/bin/podman-appimage-builder
make debug    # Build debug binary   -> build/bin/podman-appimage-builder-debug
make test     # Build & run unit tests -> build/bin/test_core
make install  # Install binary, assets, icon & desktop file (default PREFIX=~/.local)
make uninstall # Remove installed files from PREFIX
make clean    # Remove build/
```

Launch the GUI:

```bash
./build/bin/podman-appimage-builder   # or: podman-appimage-builder (if ~/.local/bin is on PATH)
```

`make install` installs the binary, bundled `assets/`, 512×512 icon, and portable `podman-appimage-builder.desktop` entry so both **X11 / XWayland** and **Wayland** pick up the app icon automatically. Override `PREFIX` (e.g. `make install PREFIX=/usr/local`) for a system-wide install.

## Project Layout

```text
include/podman_appimage_builder/  # Public C++ headers (namespace podman_appimage_builder)
src/                              # Application and backend implementation
tests/test_core.cpp               # Core unit tests
assets/containers/                # Containerfiles and build scripts
assets/icon.png                   # Application icon (512x512 transparent RGBA PNG)
assets/podman-appimage-builder.desktop  # Linux / Wayland desktop entry
third_party/imgui/                # Vendored Dear ImGui v1.91.8
build/                            # Generated objects and binaries (gitignored)
```

## Runtime Data Layout

By default, state is stored under `$XDG_DATA_HOME/podman-appimage-builder` (or `~/.local/share/podman-appimage-builder`):

- `repos.json` — Configured repositories, timestamps, theme/font/window settings, and last build artifacts
- `assets/` — Local copy of container recipes and build scripts (seeded automatically from bundled `assets/` on startup without overwriting existing edits)
- `repos/<id>/` — Cloned git repositories
- `builds/<id>/` — Persistent container build caches & `ccache`
- `logs/<id>/` — Timestamped build, update, and container logs
- `appimages/` — Output `.AppImage` artifacts

## FreeCAD Container Notes

The first FreeCAD build builds the `localhost/freecad:latest` Podman image from `assets/containers/freecad.Containerfile` (`debian:trixie-slim` with `C.UTF-8` locale, Qt6, `qt6-svg-plugins`, `qt6-wayland`, PySide6, Shiboken6, Python 3.13, `python3-defusedxml`, OpenCASCADE, Coin, VTK9, Boost, HarfBuzz, `python3-lark`, `linuxdeploy`, and `appimagetool`). Then `assets/containers/freecad-build.sh` initializes git submodules, configures CMake with Ninja and `ccache` (with tests disabled), compiles FreeCAD, installs into `AppDir`, sets up the PNG icon and `.DirIcon` from the desktop entry's `Icon=` key (falling back to SVG), bundles Python 3.13 stdlib/`dist-packages` and Qt6 runtime plugins with `qt.conf` and a custom `AppRun` (`PYTHONHOME`, `PYTHONPATH`, `PYTHONDONTWRITEBYTECODE=1`, and `xcb` fallback if the Wayland plugin is absent), runs `linuxdeploy` with multiarch `LD_LIBRARY_PATH` and per-plugin `--deploy-deps-only`, and packages an `.AppImage` into `~/.local/share/podman-appimage-builder/appimages/`. Subsequent builds reuse the image, container, and CMake/`ccache` build directory.

On Wayland, FreeCAD may log a harmless `Coin warning in glxglue_isdirect(): Couldn't get current GLX context.` message; run with `QT_QPA_PLATFORM=xcb` if you prefer XWayland/GLX.

## GIMP 3 Container Notes

The GIMP 3 recipe uses `assets/containers/gimp.Containerfile` (`debian:trixie-slim` with `apt-get build-dep gimp`, `libappstream-dev`, `meson`, `ninja-build`, `ccache`, `linuxdeploy`, and `appimagetool`) to build `localhost/gimp:latest`. `assets/containers/gimp-build.sh` initializes git submodules (including `gimp-data`), configures Meson with `-Dgi-docgen=disabled`, installs into `AppDir`, bundles runtime plugins and data (`babl-0.1`, `gegl-0.4`, `gdk-pixbuf-2.0`, `gio/modules`, merged `girepository-1.0` typelibs, and compiled `glib-2.0/schemas`), generates a custom `AppRun` (`PATH`, `LD_LIBRARY_PATH`, `XDG_DATA_DIRS`, `BABL_PATH`, `GEGL_PATH`, `GIMP3_*`, `GSETTINGS_SCHEMA_DIR`, `GI_TYPELIB_PATH`, `GIO_MODULE_DIR`, and runtime-relocated `GDK_PIXBUF_MODULE_FILE`), runs `linuxdeploy` with multiarch `LD_LIBRARY_PATH` and per-plugin `--deploy-deps-only`, and packages the `.AppImage` into `~/.local/share/podman-appimage-builder/appimages/`.

*(On KDE Plasma, GTK may log harmless `Failed to load module "colorreload-gtk-module"` / `"window-decorations-gtk-module"` messages from host `GTK_MODULES`.)*

## UltiMaker Cura Container Notes

The UltiMaker Cura recipe uses `assets/containers/cura.Containerfile` (`debian:trixie-slim` with `python-is-python3`, `libnsl-dev`, `conan>=2.7.0,<3`, `gitpython`, `jinja2`, `pyinstaller`, `setuptools`, `sip`, `wheel`, and `appimagetool`) to build `localhost/cura:latest`. `assets/containers/cura-build.sh` installs UltiMaker's Conan config, builds and deploys `cura/<version>` with `-o "cura/*:skip_licenses_download=True"` (avoiding slow upstream license repo clones/downloads), sources `conanrun.sh` for Conan's runtime `LD_LIBRARY_PATH`, activates `cura_venv` (installing PyInstaller into the venv if missing), bundles `UltiMaker-Cura.spec` via `python3 -m PyInstaller`, stages metadata via `create_appimage.copy_metadata_files`, links `.DirIcon`, and packages the `.AppImage` with `appimagetool` (skipping GPG signing).

*(On newer host distros, running the Cura AppImage may log harmless Fontconfig warnings from `/etc/fonts/conf.d/` and upstream Qt 6.10 `qt.qml.list.incompatible` messages.)*

## License

This project is licensed under the MIT License — see [LICENSE](LICENSE) for details.
