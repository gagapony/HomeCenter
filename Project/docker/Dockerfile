# Build environment for HomeCtl. Two stages:
#   dev     - ubuntu 24.04 + cmake/ninja + lvgl + all three cross toolchains
#   runtime - self-contained app tree (no compiler, X11, SDL or framebuffer)
ARG LVGL_REF=v9.6.0

FROM ubuntu:24.04 AS dev
ARG DEBIAN_FRONTEND=noninteractive
ARG LVGL_REF
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git ca-certificates pkg-config \
        libdrm-dev libgbm-dev \
        gcc-x86-64-linux-gnu g++-x86-64-linux-gnu libc6-dev-amd64-cross \
        gcc-aarch64-linux-gnu g++-aarch64-linux-gnu libc6-dev-arm64-cross \
        gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf libc6-dev-armhf-cross \
        qemu-user-static \
        fonts-droid-fallback procps \
    && rm -rf /var/lib/apt/lists/*

RUN git clone --depth 1 -b "${LVGL_REF}" https://github.com/lvgl/lvgl.git /opt/lvgl
# NanoVG only needs the stencil, not 4x MSAA.  A 900x480..1280x800 full-screen
# redraw is fill-rate bound on the Mali-G52; select the non-MSAA ES2 config.
COPY docker/patches/ /tmp/homectl-patches/
RUN git -C /opt/lvgl apply --whitespace=nowarn /tmp/homectl-patches/lvgl-egl-no-msaa.patch
ENV LVGL_DIR=/opt/lvgl
WORKDIR /work
CMD ["bash"]

# Clean, reproducible build straight from the sources in this folder.
FROM dev AS build
COPY . /work
RUN arch="$(uname -m)" \
 && ./build.sh "$arch" \
 && cmake --install "build/$arch" --prefix /work/out

FROM ubuntu:24.04 AS runtime
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates libdrm2 libgbm1 \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY --from=build /work/out/ /app/
ENV HOMECTL_PORT=10800 HOMECTL_WEB=/app/web HOMECTL_ASSETS=/app/assets HOMECTL_FONT=/app/font.ttf
EXPOSE 10800
ENTRYPOINT ["/app/homectl"]

# Bridge runtime: direct Bambu LAN (paho-mqtt) + camera resize (Pillow).
FROM python:3.12-slim AS bridge
WORKDIR /work
COPY services/bridge/requirements.txt /tmp/homectl-bridge-requirements.txt
RUN pip install --no-cache-dir -r /tmp/homectl-bridge-requirements.txt
CMD ["python3", "services/bridge/bridge.py"]
