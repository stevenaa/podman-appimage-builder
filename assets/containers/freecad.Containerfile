# FreeCAD AppImage builder container (Podman)
# Uses Debian Trixie for native Qt6/PySide6/Shiboken6/Coin/OCCT/Boost/VTK dev deps.
FROM debian:trixie-slim

ENV DEBIAN_FRONTEND=noninteractive
ENV APPIMAGE_EXTRACT_AND_RUN=1
ENV LANG=C.UTF-8
ENV LC_ALL=C.UTF-8

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    ca-certificates \
    ccache \
    cmake \
    curl \
    desktop-file-utils \
    file \
    fuse3 \
    git \
    libboost-date-time-dev \
    libboost-filesystem-dev \
    libboost-graph-dev \
    libboost-iostreams-dev \
    libboost-program-options-dev \
    libboost-python-dev \
    libboost-regex-dev \
    libboost-serialization-dev \
    libboost-thread-dev \
    libcoin-dev \
    libcups2-dev \
    libeigen3-dev \
    libfreetype-dev \
    libgts-dev \
    libharfbuzz-dev \
    libkdtree++-dev \
    libmedc-dev \
    libocct-data-exchange-dev \
    libocct-draw-dev \
    libocct-foundation-dev \
    libocct-modeling-algorithms-dev \
    libocct-modeling-data-dev \
    libocct-ocaf-dev \
    libocct-visualization-dev \
    libproj-dev \
    libfmt-dev \
    libpyside6-dev \
    libshiboken6-dev \
    libspnav-dev \
    libvtk9-dev \
    libwebp-dev \
    libxerces-c-dev \
    libxkbcommon-dev \
    libyaml-cpp-dev \
    libzipios++-dev \
    ninja-build \
    patchelf \
    pkg-config \
    pybind11-dev \
    pyside6-tools \
    python3-defusedxml \
    python3-dev \
    python3-lark \
    python3-matplotlib \
    python3-packaging \
    python3-pivy \
    python3-ply \
    python3-pyside6.qtcore \
    python3-pyside6.qtgui \
    python3-pyside6.qtnetwork \
    python3-pyside6.qtopengl \
    python3-pyside6.qtopenglwidgets \
    python3-pyside6.qtsvg \
    python3-pyside6.qtsvgwidgets \
    python3-pyside6.qtuitools \
    python3-pyside6.qtwidgets \
    python3-pyside6.qtxml \
    python3-yaml \
    qt6-base-dev \
    qt6-base-dev-tools \
    qt6-svg-dev \
    qt6-svg-plugins \
    qt6-tools-dev \
    qt6-tools-dev-tools \
    qt6-wayland \
    qt6-webengine-dev \
    shiboken6 \
    swig \
    wget \
    zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

# Install appimagetool for packaging the AppDir into a standalone AppImage
RUN ARCH="$(uname -m)" && \
    curl -fsSL -o /usr/local/bin/appimagetool \
    "https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-${ARCH}.AppImage" && \
    chmod +x /usr/local/bin/appimagetool

# Install linuxdeploy for bundling shared libraries into the AppDir
RUN ARCH="$(uname -m)" && \
    curl -fsSL -o /usr/local/bin/linuxdeploy \
    "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-${ARCH}.AppImage" && \
    chmod +x /usr/local/bin/linuxdeploy

WORKDIR /src
