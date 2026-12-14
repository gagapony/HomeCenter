# Build environment for HomeCtl. Two stages:
#   dev     - ubuntu 24.04 + cmake/ninja + lvgl checkout + aarch64 cross compiler
#   runtime - just the binary and the web ui (libc only, no X11/SDL/framebuffer)
ARG LVGL_REF=v9.6.0

FROM ubuntu:24.04 AS dev
ARG DEBIAN_FRONTEND=noninteractive
ARG LVGL_REF
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git ca-certificates pkg-config \
        gcc-aarch64-linux-gnu g++-aarch64-linux-gnu libc6-dev-arm64-cross qemu-user-static \
        fonts-droid-fallback procps \
    && rm -rf /var/lib/apt/lists/*

RUN git clone --depth 1 -b "${LVGL_REF}" https://github.com/lvgl/lvgl.git /opt/lvgl
ENV LVGL_DIR=/opt/lvgl
WORKDIR /work
CMD ["bash"]

# Clean, reproducible build straight from the sources in this folder.
FROM dev AS build
COPY . /work
RUN cmake -S /work -B /work/build/x86 -G Ninja -DCMAKE_BUILD_TYPE=Release \
 && cmake --build /work/build/x86 -j "$(nproc)"

FROM ubuntu:24.04 AS runtime
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY --from=build /work/build/x86/homectl /app/homectl
COPY --from=build /usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf /app/font.ttf
COPY web /app/web
COPY assets /app/assets
ENV HOMECTL_PORT=10800 HOMECTL_WEB=/app/web HOMECTL_ASSETS=/app/assets HOMECTL_FONT=/app/font.ttf
EXPOSE 10800
ENTRYPOINT ["/app/homectl"]
