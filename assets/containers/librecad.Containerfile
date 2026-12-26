# LibreCAD AppImage builder container (Podman)
# Uses Debian Trixie for native Qt6, Boost, muParser, and FreeType dev deps.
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
    libboost-dev \
    libegl-dev \
    libfreetype-dev \
    libgl-dev \
    libicu-dev \
    libmuparser-dev \
    libopengl-dev \
    libxcb-cursor0 \
    libxkbcommon-dev \
    ninja-build \
    patchelf \
    pkg-config \
    qt6-base-dev \
    qt6-base-dev-tools \
    qt6-svg-dev \
    qt6-svg-plugins \
    qt6-tools-dev \
    qt6-tools-dev-tools \
    qt6-wayland \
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
