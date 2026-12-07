# Local Linux release builder, matching the ubuntu-24.04 runners in
# .github/workflows/native-engine-release.yml. Used by build-host-linux-docker.sh.
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN sed -i 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/ubuntu.sources \
 && apt-get update -qq \
 && apt-get install -y --no-install-recommends ca-certificates curl git sudo python3 dpkg-dev \
    build-essential g++-14 cmake ninja-build pkg-config gettext libboost-dev libsdl2-dev libsdl2-image-dev \
    libsodium-dev libpng-dev libbz2-dev libasound2-dev libudev-dev libwayland-dev libxkbcommon-dev \
    libxkbcommon-x11-0 libx11-dev libxi-dev libxcursor-dev libxrandr-dev libxinerama-dev libxcb-render0-dev \
    libxcb-shape0-dev libxcb-xfixes0-dev libegl1-mesa-dev libgl1-mesa-dev libssl-dev libspeechd-dev \
    libclang-dev xvfb xauth mesa-vulkan-drivers patchelf xdotool x11-utils \
 && rm -rf /var/lib/apt/lists/*
ENV RUSTUP_HOME=/opt/rustup CARGO_HOME=/opt/cargo PATH=/opt/cargo/bin:$PATH
RUN curl -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal --default-toolchain 1.99.0 \
 && cargo install cargo-about --locked --features cli \
 && rm -rf /opt/cargo/registry
RUN git config --system --add safe.directory '*'
