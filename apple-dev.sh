#!/usr/bin/env bash
# Apple `container` development workflow (macOS / Apple silicon).
#
# Apple's container CLI has no Compose implementation, so this is the native
# equivalent of dev.sh:
#
#   ./apple-dev.sh x86_64              compile one architecture (aarch64/armv7l too)
#   ./apple-dev.sh package x86_64      create dist/homectl-*.tar.gz
#   ./apple-dev.sh run --w 1280 --h 800
#   ./apple-dev.sh run-bg              background, prints the URL
#   ./apple-dev.sh logs | stop | selftest | clean
#   ./apple-dev.sh shell               bash inside the dev container
#   ./apple-dev.sh up | down | rebuild | status
#   ./apple-dev.sh bridge              start the optional Python bridge
#   ./apple-dev.sh -- <any command>    raw container exec
#
# The dev container is created once and then reused via `container exec`.
set -euo pipefail
cd "$(dirname "$0")"

PORT=${PORT:-10800}
BRIDGE_PORT=${BRIDGE_PORT:-8787}
DEV_CONTAINER=homectl-dev
DEV_IMAGE=homectl-dev:latest
BRIDGE_CONTAINER=homectl-bridge
BRIDGE_IMAGE=homectl-bridge:latest
DEV_MEMORY=${DEV_MEMORY:-2G}
BUILD_MEMORY=${BUILD_MEMORY:-4G}

ENV_FILE=$(mktemp "${TMPDIR:-/tmp}/homectl-apple-app.XXXXXX")
BRIDGE_ENV_FILE=$(mktemp "${TMPDIR:-/tmp}/homectl-apple-bridge.XXXXXX")
trap 'rm -f "$ENV_FILE" "$BRIDGE_ENV_FILE"' EXIT

need_apple_container() {
    if ! command -v container >/dev/null 2>&1; then
        echo "Apple container is not installed. Run: brew install container" >&2
        exit 1
    fi
    if [ "$(uname -s)" != "Darwin" ] || [ "$(uname -m)" != "arm64" ]; then
        echo "Apple container requires macOS on Apple silicon." >&2
        exit 1
    fi
    if ! container system status >/dev/null 2>&1; then
        echo "Starting Apple container..." >&2
        container system start --enable-kernel-install
    fi
}

container_image_exists() {
    container image list --quiet 2>/dev/null | grep -qx "$DEV_IMAGE"
}

container_exists() {
    [ -n "$(container list --all --quiet 2>/dev/null | grep -x "$1" || true)" ]
}

container_running() {
    [ -n "$(container list --quiet 2>/dev/null | grep -x "$1" || true)" ]
}

# Gateway of the container's vmnet, used to reach services published on macOS.
# Fall back to the default Apple container subnet.
container_gateway() {
    local gw
    gw=$(container inspect "$DEV_CONTAINER" 2>/dev/null \
        | sed -n 's/.*"ipv4Gateway"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' \
        | head -n 1)
    printf '%s' "${gw:-192.168.64.1}"
}

# Environment passed to commands inside the dev container. The bridge URL is
# resolved to the container's host gateway, where `homectl-bridge` publishes
# 8787. An explicit HOMECTL_BRIDGE always wins.
write_app_env() {
    : >"$ENV_FILE"
    local v value
    for v in PORT JOBS HOMECTL_W HOMECTL_H HOMECTL_DISPLAY HOMECTL_WEB \
        HOMECTL_FONT HOMECTL_ASSETS HOMECTL_BRIDGE; do
        value=${!v:-}
        if [ -n "$value" ]; then
            printf '%s=%s\n' "$v" "$value" >>"$ENV_FILE"
        fi
    done
    if [ -z "${HOMECTL_BRIDGE:-}" ]; then
        printf 'HOMECTL_BRIDGE=http://%s:%s\n' \
            "$(container_gateway)" "$BRIDGE_PORT" >>"$ENV_FILE"
    fi
}

write_bridge_env() {
    : >"$BRIDGE_ENV_FILE"
    local v value
    printf 'BRIDGE_PORT=8787\n' >>"$BRIDGE_ENV_FILE"
    for v in BRIDGE_MOCK HA_URL HA_TOKEN DEEPSEEK_API_KEY ASR_URL ASR_KEY; do
        value=${!v:-}
        if [ -n "$value" ]; then
            printf '%s=%s\n' "$v" "$value" >>"$BRIDGE_ENV_FILE"
        fi
    done
}

exec_in() {
    write_app_env
    if [ -t 0 ] && [ -t 1 ]; then
        container exec -it --env-file "$ENV_FILE" --workdir /work \
            "$DEV_CONTAINER" "$@"
    else
        container exec --env-file "$ENV_FILE" --workdir /work \
            "$DEV_CONTAINER" "$@"
    fi
}

build_dev_image() {
    echo "Building $DEV_IMAGE (this first run downloads Ubuntu, the toolchain and LVGL)..."
    container build --arch arm64 --target dev --tag "$DEV_IMAGE" \
        --file Project/docker/Dockerfile --memory "$BUILD_MEMORY" Project
}

create_dev_container() {
    container run -d --name "$DEV_CONTAINER" --init \
        --label homectl.role=dev \
        --user "$(id -u):$(id -g)" \
        --memory "$DEV_MEMORY" \
        --workdir /work \
        --env HOME=/tmp \
        --env PORT="$PORT" \
        --volume "$PWD/Project:/work" \
        --volume /etc/localtime:/etc/localtime:ro \
        --publish "${PORT}:${PORT}" \
        "$DEV_IMAGE" sleep infinity
}

ensure_up() {
    if ! container_exists "$DEV_CONTAINER"; then
        container_image_exists || build_dev_image
        create_dev_container
    elif ! container_running "$DEV_CONTAINER"; then
        container start "$DEV_CONTAINER"
    fi
}

host_ip() {
    local iface ip
    iface=$(route -n get default 2>/dev/null | awk '/interface:/{print $2; exit}')
    if [ -n "$iface" ]; then
        ip=$(ipconfig getifaddr "$iface" 2>/dev/null || true)
        [ -n "$ip" ] && { printf '%s' "$ip"; return; }
    fi
    for iface in en0 en1 en2; do
        ip=$(ipconfig getifaddr "$iface" 2>/dev/null || true)
        [ -n "$ip" ] && { printf '%s' "$ip"; return; }
    done
    printf 'localhost'
}

build_bridge_image() {
    echo "Building $BRIDGE_IMAGE (Python bridge runtime + paho-mqtt + Pillow)..."
    container build --arch arm64 --target bridge --tag "$BRIDGE_IMAGE" \
        --file Project/docker/Dockerfile --memory "$BUILD_MEMORY" Project
}

bridge_image_exists() {
    container image list --quiet 2>/dev/null | grep -qx "$BRIDGE_IMAGE"
}

start_bridge() {
    if container_exists "$BRIDGE_CONTAINER"; then
        container_running "$BRIDGE_CONTAINER" || container start "$BRIDGE_CONTAINER"
    else
        bridge_image_exists || build_bridge_image
        write_bridge_env
        container run -d --name "$BRIDGE_CONTAINER" \
            --label homectl.role=bridge \
            --workdir /work \
            --volume "$PWD/Project:/work" \
            --publish "${BRIDGE_PORT}:8787" \
            --env-file "$BRIDGE_ENV_FILE" \
            "$BRIDGE_IMAGE" python3 services/bridge/bridge.py
    fi
    echo "bridge: http://localhost:${BRIDGE_PORT}/health   logs: ./apple-dev.sh bridge-logs"
}

usage() {
    cat <<EOF
usage: ./apple-dev.sh <command> [args]   (Apple container; runs inside a Linux VM)

  x86_64 | aarch64 | armv7l          compile one architecture into build/<arch>
  all                                compile all three release architectures
  package <arch|all>                 build and create dist/homectl-*.tar.gz
  run [--w N --h N ...]              compile the host architecture and run it
  run-bg [args]                      compile the host architecture and run in background
  logs | stop | clean                follow log / stop app / remove build/ and dist/
  selftest [<arch>|all]              self-test one architecture or all + no-web
  shell                              bash inside the dev container
  up | down | rebuild | status       manage the persistent dev container
  bridge                             start the optional Python bridge (port 8787)
  bridge-logs | bridge-stop          follow / remove the bridge container
  -- <cmd> ...                       raw command inside the container

  screen:   http://localhost:$PORT/
  admin:    http://localhost:$PORT/admin
  from LAN: http://$(host_ip):$PORT/

env: PORT JOBS HOMECTL_W HOMECTL_H HOMECTL_DISPLAY HOMECTL_WEB
     HOMECTL_FONT HOMECTL_ASSETS HOMECTL_BRIDGE
EOF
}

cmd=${1:-help}
[ $# -gt 0 ] && shift

case "$cmd" in
help | -h | --help)
    usage
    exit 0
    ;;
esac

need_apple_container

case "$cmd" in
up)
    ensure_up
    echo "screen: http://localhost:$PORT/"
    echo "admin:  http://localhost:$PORT/admin"
    ;;

down)
    if container_exists "$DEV_CONTAINER"; then
        container_running "$DEV_CONTAINER" && container stop "$DEV_CONTAINER"
        container delete "$DEV_CONTAINER"
        echo "dev container removed"
    else
        echo "dev container not found"
    fi
    ;;

rebuild)
    build_dev_image
    if container_exists "$DEV_CONTAINER"; then
        container_running "$DEV_CONTAINER" && container stop "$DEV_CONTAINER"
        container delete "$DEV_CONTAINER"
    fi
    ensure_up
    echo "screen: http://localhost:$PORT/"
    ;;

status)
    echo "container:"
    container list --all | awk -v n="$DEV_CONTAINER" 'NR==1 || $1==n'
    echo "screen:  http://localhost:$PORT/"
    echo "admin:   http://localhost:$PORT/admin"
    echo "LAN:     http://$(host_ip):$PORT/"
    ;;

shell)
    ensure_up
    exec_in bash
    ;;

x86_64 | x86 | amd64 | aarch64 | arm64 | armv7l | armv7 | armhf | arm | noweb | both | all | selftest | clean)
    ensure_up
    exec_in ./build.sh "$cmd" "$@"
    ;;

package)
    ensure_up
    exec_in ./build.sh package "$@"
    ;;

run | run-bg | logs | stop)
    ensure_up
    exec_in ./build.sh "$cmd" "$@"
    if [ "$cmd" = "run-bg" ]; then
        sleep 1
        echo "screen: http://localhost:$PORT/"
    fi
    ;;

bridge)
    start_bridge
    ;;

bridge-logs)
    container logs --follow "$BRIDGE_CONTAINER"
    ;;

bridge-stop)
    if container_exists "$BRIDGE_CONTAINER"; then
        container_running "$BRIDGE_CONTAINER" && container stop "$BRIDGE_CONTAINER"
        container delete "$BRIDGE_CONTAINER"
        echo "bridge container removed"
    else
        echo "bridge container not found"
    fi
    ;;

--)
    ensure_up
    exec_in "$@"
    ;;

*)
    ensure_up
    exec_in "$cmd" "$@"
    ;;
esac
