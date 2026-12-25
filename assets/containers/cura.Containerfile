# UltiMaker Cura AppImage builder container (Podman)
# Uses Debian Trixie with Conan 2, CMake, Ninja, Python 3, and AppImage packaging tools.
FROM debian:trixie-slim

ENV DEBIAN_FRONTEND=noninteractive
ENV APPIMAGE_EXTRACT_AND_RUN=1
ENV LANG=C.UTF-8
ENV LC_ALL=C.UTF-8

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
        build-essential \
        ca-certificates \
        ccache \
        cmake \
        curl \
        desktop-file-utils \
        file \
        fuse3 \
        git \
        libegl1 \
        libfontconfig1 \
        libgl1 \
        libglib2.0-0 \
        libglu1-mesa-dev \
        libopengl0 \
        libpulse0 \
        libx11-dev \
        libx11-xcb1 \
        libxcb-cursor0 \
        libxcb-icccm4 \
        libxcb-image0 \
        libxcb-keysyms1 \
        libxcb-randr0 \
        libxcb-render-util0 \
        libxcb-shape0 \
        libxcb-xinerama0 \
        libxkbcommon-x11-0 \
        ninja-build \
        patchelf \
        pkg-config \
        python3 \
        python3-dev \
        python3-pip \
        python3-venv \
        squashfs-tools \
        wget \
        zstd && \
    rm -rf /var/lib/apt/lists/*

# Install Conan 2 and Jinja2 (used by UltiMaker's packaging templates)
RUN pip3 install --no-cache-dir --break-system-packages \
        "conan>=2.7.0,<3" \
        jinja2 \
        pyinstaller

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
