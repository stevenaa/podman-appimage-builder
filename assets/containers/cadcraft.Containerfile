# CADCraft AppImage builder container (Podman)
# Uses Debian Trixie with Rust (via rustup) and native X11/Wayland/OpenGL/GTK deps.
FROM debian:trixie-slim

ENV DEBIAN_FRONTEND=noninteractive
ENV APPIMAGE_EXTRACT_AND_RUN=1
ENV LANG=C.UTF-8
ENV LC_ALL=C.UTF-8
ENV RUSTUP_HOME=/usr/local/rustup
ENV CARGO_HOME=/usr/local/cargo
ENV PATH="/usr/local/cargo/bin:${PATH}"

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    ca-certificates \
    curl \
    desktop-file-utils \
    file \
    fuse3 \
    git \
    libasound2-dev \
    libfontconfig1-dev \
    libgl1-mesa-dev \
    libglib2.0-dev \
    libgtk-3-dev \
    libssl-dev \
    libwayland-dev \
    libx11-dev \
    libxcb-shape0-dev \
    libxcb-xfixes0-dev \
    libxkbcommon-dev \
    libxkbcommon-x11-dev \
    patchelf \
    pkg-config \
    wget \
    && rm -rf /var/lib/apt/lists/*

# Install latest stable Rust toolchain (CADCraft requires Rust >= 1.95)
RUN curl -fsSL https://sh.rustup.rs | sh -s -- -y --no-modify-path --profile minimal --default-toolchain stable && \
    rustc --version && \
    cargo --version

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
