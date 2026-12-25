# Rayforge AppImage builder container (Podman)
# Uses Debian Trixie with Pixi, GTK4/Libadwaita, and Python/native build dependencies.
FROM debian:trixie-slim

ENV DEBIAN_FRONTEND=noninteractive
ENV APPIMAGE_EXTRACT_AND_RUN=1
ENV LANG=C.UTF-8
ENV LC_ALL=C.UTF-8
ENV PATH="/usr/local/bin:/root/.pixi/bin:${PATH}"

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
        libadwaita-1-dev \
        libcairo2-dev \
        libgdk-pixbuf-2.0-dev \
        libgirepository-2.0-dev \
        libgl1 \
        libglib2.0-dev \
        libgtk-4-dev \
        libopencv-dev \
        librsvg2-dev \
        libvips-dev \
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

# Install Pixi (Rayforge's primary environment and task runner)
RUN curl -fsSL https://pixi.sh/install.sh | PIXI_HOME=/usr/local sh && \
    chmod +x /usr/local/bin/pixi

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
