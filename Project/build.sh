#!/usr/bin/env bash
# Runs INSIDE the dev container (no docker here):
#
#   docker compose exec dev ./build.sh x86
#   docker compose exec dev ./build.sh run --w 1280 --h 800
#   docker compose exec dev ./build.sh run-bg
#   docker compose exec dev ./build.sh logs
#   docker compose exec dev ./build.sh stop
#   docker compose exec dev ./build.sh selftest
set -euo pipefail
cd "$(dirname "$0")"

JOBS=${JOBS:-$(nproc)}
PORT=${PORT:-10800}

configure() { # x86 | arm64 | noweb
    local extra=()
    case "$1" in
    arm64) extra=(-DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64.cmake) ;;
    noweb) extra=(-DHOMECTL_WITH_WEB=OFF) ;;
    esac
    cmake -S . -B "build/$1" -G Ninja -DCMAKE_BUILD_TYPE=Release "${extra[@]}" >/dev/null
    cmake --build "build/$1" -j "$JOBS"
}

selftest_all() {
    echo "== x86"
    ./build/x86/homectl --selftest --display none
    echo "== aarch64 (qemu)"
    qemu-aarch64-static -L /usr/aarch64-linux-gnu ./build/arm64/homectl --selftest --display none
    echo "== no-web build (decoupling check)"
    ./build/noweb/homectl --selftest --display none
}

case "${1:-help}" in
x86 | arm64 | noweb) configure "$1" ;;
both) configure x86 && configure arm64 ;;
all) configure x86 && configure arm64 && configure noweb ;;

run)
    shift
    configure x86
    exec ./build/x86/homectl --port "$PORT" "$@"
    ;;

run-bg)
    shift
    configure x86
    nohup ./build/x86/homectl --port "$PORT" "$@" >>build/run.log 2>&1 &
    echo "started (pid $!), log: build/run.log"
    ;;

logs) tail -f build/run.log ;;

stop)
    pkill -x homectl && echo "app stopped" || echo "app not running"
    ;;

selftest)
    configure x86 && configure arm64 && configure noweb
    selftest_all
    ;;

clean) rm -rf build && echo "build/ removed" ;;

*)
    cat <<EOF
usage: ./build.sh <command>          (run inside the container)

  x86 | arm64 | noweb | both | all   compile into build/<name>
  run [--w N --h N ...]              compile x86 and run (foreground)
  run-bg [args]                      compile x86 and run in the background
  logs                               follow build/run.log
  stop                               stop the app
  selftest                           x86 + aarch64(qemu) + no-web
  clean                              remove build/

env: PORT=$PORT JOBS=$JOBS
EOF
    ;;
esac
