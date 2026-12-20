#!/usr/bin/env bash
# Runs inside the Linux dev container (Docker or Apple container).
#
# Target architectures are explicit and always compile into their own build
# directory; a cached build from another architecture/toolchain is refused.
#
#   ./build.sh x86_64 | aarch64 | armv7l
#   ./build.sh package x86_64 | all
#   ./build.sh selftest [arch|all]
#   ./build.sh run --w 1280 --h 800
set -euo pipefail
cd "$(dirname "$0")"

JOBS=${JOBS:-$(nproc)}
PORT=${PORT:-10800}
ARCHES="x86_64 aarch64 armv7l"

die() {
    echo "build.sh: $*" >&2
    exit 1
}

# Canonical labels used for build directories, plugins and release archives.
# The short historical names remain aliases, but never select the host
# architecture implicitly.
canonical_arch() {
    case "${1:-}" in
    x86_64 | amd64 | x86) printf 'x86_64' ;;
    aarch64 | arm64) printf 'aarch64' ;;
    armv7l | armv7 | armhf | arm) printf 'armv7l' ;;
    *) return 1 ;;
    esac
}

host_arch() {
    case "$(uname -m)" in
    x86_64 | amd64) printf 'x86_64' ;;
    aarch64 | arm64) printf 'aarch64' ;;
    armv7l | armv7* | armhf) printf 'armv7l' ;;
    *) printf 'unknown' ;;
    esac
}

toolchain_for() {
    case "$1" in
    x86_64) printf '%s' "$PWD/cmake/toolchain-x86_64.cmake" ;;
    aarch64) printf '%s' "$PWD/cmake/toolchain-aarch64.cmake" ;;
    armv7l) printf '%s' "$PWD/cmake/toolchain-armv7l.cmake" ;;
    *) return 1 ;;
    esac
}

# Refuse to mix architectures/toolchains in one CMake cache. This is what
# keeps an aarch64 build from silently being reused as an x86_64 artifact.
check_build_dir() {
    local dir=$1 arch=$2 toolchain=$3
    [ -f "$dir/CMakeCache.txt" ] || return 0

    local cached_arch cached_toolchain
    cached_arch=$(sed -n 's/^HOMECTL_TARGET_ARCH:STRING=//p' "$dir/CMakeCache.txt" | head -n 1)
    cached_toolchain=$(sed -n 's/^CMAKE_TOOLCHAIN_FILE:[^=]*=//p' "$dir/CMakeCache.txt" | head -n 1)
    if [ "$cached_arch" != "$arch" ] || [ "$cached_toolchain" != "$toolchain" ]; then
        die "refusing to reuse $dir (cached arch='${cached_arch:-none}', toolchain='${cached_toolchain:-none}'); remove it with './build.sh clean' or 'rm -rf $dir'"
    fi
}

configure() { # arch [noweb]
    local arch=$1 mode=${2:-release}
    local build_dir toolchain
    if [ "$mode" = "noweb" ]; then
        build_dir=build/noweb
    else
        build_dir="build/$arch"
    fi
    toolchain=$(toolchain_for "$arch") || die "unsupported architecture: $arch"
    [ -f "$toolchain" ] || die "missing toolchain file: $toolchain"
    check_build_dir "$build_dir" "$arch" "$toolchain"

    echo "== configure $arch ($mode) -> $build_dir"
    if [ "$mode" = "noweb" ]; then
        cmake -S . -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DHOMECTL_WITH_WEB=OFF
    else
        cmake -S . -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_TOOLCHAIN_FILE="$toolchain"
    fi

    local configured_arch
    configured_arch=$(sed -n 's/^HOMECTL_TARGET_ARCH:STRING=//p' "$build_dir/CMakeCache.txt" | head -n 1)
    [ "$configured_arch" = "$arch" ] || die "configured architecture '${configured_arch:-none}' does not match requested '$arch'"
    cmake --build "$build_dir" -j "$JOBS"
}

configure_soft() { # host software simulation (no DRM/GPU), e.g. the dev container
    local arch=$1
    local build_dir="build/${arch}-soft"
    local toolchain
    toolchain=$(toolchain_for "$arch") || die "unsupported architecture: $arch"
    [ -f "$toolchain" ] || die "missing toolchain file: $toolchain"
    check_build_dir "$build_dir" "$arch" "$toolchain"
    echo "== configure $arch (software simulation) -> $build_dir"
    cmake -S . -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DHOMECTL_GPU=OFF
    local configured_arch
    configured_arch=$(sed -n 's/^HOMECTL_TARGET_ARCH:STRING=//p' "$build_dir/CMakeCache.txt" | head -n 1)
    [ "$configured_arch" = "$arch" ] || die "configured architecture '${configured_arch:-none}' does not match requested '$arch'"
    cmake --build "$build_dir" -j "$JOBS"
}

qemu_for() {
    case "$1" in
    x86_64) printf 'qemu-x86_64-static' ;;
    aarch64) printf 'qemu-aarch64-static' ;;
    armv7l) printf 'qemu-arm-static' ;;
    *) return 1 ;;
    esac
}

sysroot_for() {
    case "$1" in
    x86_64) printf '/usr/x86_64-linux-gnu' ;;
    aarch64) printf '/usr/aarch64-linux-gnu' ;;
    armv7l) printf '/usr/arm-linux-gnueabihf' ;;
    *) return 1 ;;
    esac
}

run_target() {
    local arch=$1
    shift
    local host
    host=$(host_arch)
    if [ "$arch" = "$host" ]; then
        "./build/$arch/homectl" "$@"
        return
    fi

    local qemu sysroot
    qemu=$(qemu_for "$arch") || die "cannot run architecture: $arch"
    sysroot=$(sysroot_for "$arch") || die "no sysroot for architecture: $arch"
    command -v "$qemu" >/dev/null 2>&1 || die "missing $qemu (install qemu-user-static)"
    [ -d "$sysroot" ] || die "missing cross sysroot: $sysroot"
    "$qemu" -L "$sysroot" "./build/$arch/homectl" "$@"
}

selftest_target() {
    local arch=$1
    configure "$arch"
    if [ "$arch" = "$(host_arch)" ]; then
        echo "== $arch (native)"
    else
        echo "== $arch (qemu)"
    fi
    run_target "$arch" --selftest --display none
}

selftest_noweb() {
    local arch
    arch=$(host_arch)
    [ "$arch" != "unknown" ] || die "unsupported host architecture: $(uname -m)"
    configure "$arch" noweb
    echo "== no-web ($arch)"
    ./build/noweb/homectl --selftest --display none
}

package_target() {
    local arch=$1
    configure "$arch"
    mkdir -p dist
    cpack -G TGZ --config "build/$arch/CPackConfig.cmake" -B dist
    rm -rf dist/_CPack_Packages
}

usage() {
    cat <<HELP
usage: ./build.sh <command>          (run inside the Linux dev container)

  x86_64 | aarch64 | armv7l          compile one architecture into build/<arch>
  all                                compile all three release architectures
  package <arch|all>                 build and create dist/homectl-*.tar.gz
  selftest [<arch>|all]              build and run self-tests (default: all + no-web)
  run [--w N --h N ...]              compile the host architecture and run it
  run-bg [args]                      compile the host architecture and run in background
  logs / stop                        follow build/run.log / stop the app
  noweb                              host architecture with HOMECTL_WITH_WEB=OFF
  clean                              remove build/ and dist/ (including all packages)

  aliases: x86 -> x86_64, arm64 -> aarch64, arm -> armv7l
  each target uses its own toolchain and build directory; stale caches are refused

env: PORT=$PORT JOBS=$JOBS
HELP
}

cmd=${1:-help}
[ $# -gt 0 ] && shift

case "$cmd" in
help | -h | --help)
    usage
    ;;

x86_64 | x86 | amd64 | aarch64 | arm64 | armv7l | armv7 | armhf | arm)
    arch=$(canonical_arch "$cmd") || die "unsupported architecture: $cmd"
    configure "$arch"
    ;;

all)
    for arch in $ARCHES; do
        configure "$arch"
    done
    ;;

both)
    # Historical name from the two-architecture tree.
    configure x86_64
    configure aarch64
    ;;

noweb)
    arch=$(host_arch)
    [ "$arch" != "unknown" ] || die "unsupported host architecture: $(uname -m)"
    configure "$arch" noweb
    ;;

package)
    [ $# -gt 0 ] || die "usage: ./build.sh package <arch|all>"
    for spec in "$@"; do
        if [ "$spec" = "all" ]; then
            for arch in $ARCHES; do
                package_target "$arch"
            done
        else
            arch=$(canonical_arch "$spec") || die "unsupported architecture: $spec"
            package_target "$arch"
        fi
    done
    ;;

run)
    arch=$(host_arch)
    [ "$arch" != "unknown" ] || die "unsupported host architecture: $(uname -m)"
    if [ "$arch" = aarch64 ] && [ ! -e /dev/dri/card0 ]; then
        # A GPU build falls back to a flat fullscreen slide (LVGL's matrix path
        # needs the Mali backend). Use the software-NanoVG-off build so the
        # simulator shows the same two-card scaled deck as the board.
        configure_soft "$arch"
        HOMECTL_BLUR=off exec "./build/${arch}-soft/homectl" --port "$PORT" "$@"
    fi
    configure "$arch"
    exec "./build/$arch/homectl" --port "$PORT" "$@"
    ;;

run-bg)
    arch=$(host_arch)
    [ "$arch" != "unknown" ] || die "unsupported host architecture: $(uname -m)"
    if [ "$arch" = aarch64 ] && [ ! -e /dev/dri/card0 ]; then
        configure_soft "$arch"
        HOMECTL_BLUR=off nohup "./build/${arch}-soft/homectl" --port "$PORT" "$@" >>build/run.log 2>&1 &
        echo "started (pid $!), log: build/run.log"
        exit 0
    fi
    configure "$arch"
    nohup "./build/$arch/homectl" --port "$PORT" "$@" >>build/run.log 2>&1 &
    echo "started (pid $!), log: build/run.log"
    ;;

logs) tail -f build/run.log ;;

stop)
    pkill -x homectl && echo "app stopped" || echo "app not running"
    ;;

selftest)
    if [ $# -eq 0 ] || [ "$1" = "all" ]; then
        for arch in $ARCHES; do
            selftest_target "$arch"
        done
        selftest_noweb
    else
        for spec in "$@"; do
            arch=$(canonical_arch "$spec") || die "unsupported architecture: $spec"
            selftest_target "$arch"
        done
    fi
    ;;

clean) rm -rf build dist && echo "build/ and dist/ removed" ;;

*)
    usage >&2
    echo >&2
    echo "unknown command: $cmd" >&2
    exit 2
    ;;
esac
