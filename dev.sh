#!/usr/bin/env bash
# One-shot entry point: ./dev.sh <cmd> [args] runs inside the dev container.
#
#   ./dev.sh x86_64              compile (x86_64 | aarch64 | armv7l | noweb | all)
#   ./dev.sh package all         build release archives in Project/dist/
#   ./dev.sh run --w 1280 --h 800
#   ./dev.sh run-bg              background, prints the url
#   ./dev.sh logs | stop | selftest | clean
#   ./dev.sh shell               bash inside the container
#   ./dev.sh up | down | rebuild | deploy | status
#   ./dev.sh -- <any command>    raw docker compose exec (e.g. -- ls -la build)
#   ./dev.sh <any command>       same, without the --
#
# It only ever execs; the image is built on the first `up` (or `rebuild`).
set -euo pipefail
cd "$(dirname "$0")"

PORT=${PORT:-10800}
ENV_ARGS=()
for v in PORT JOBS HOMECTL_W HOMECTL_H HOMECTL_DISPLAY HOMECTL_WEB HOMECTL_FONT HOMECTL_ASSETS; do
    [ -n "${!v:-}" ] && ENV_ARGS+=(-e "$v=${!v}")
done

# docker compose exec needs -T when there is no terminal on stdin
exec_in() {
    if [ -t 0 ]; then
        docker compose exec "${ENV_ARGS[@]}" dev "$@"
    else
        docker compose exec -T "${ENV_ARGS[@]}" dev "$@"
    fi
}

container_running() {
    [ -n "$(docker compose ps --status running -q dev 2>/dev/null)" ]
}

ensure_up() {
    container_running || docker compose up -d
}

host_ip() {
    local ip
    ip=$(ip -4 route get 1.1.1.1 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i=="src"){print $(i+1); exit}}')
    [ -n "$ip" ] || ip=$(hostname -I 2>/dev/null | awk '{print $1}')
    printf '%s' "${ip:-localhost}"
}

usage() {
    cat <<EOF
usage: ./dev.sh <command> [args]     (everything runs inside the dev container)

  x86_64 | aarch64 | armv7l | all    compile one architecture or all
  package <arch|all>                 build and create dist/homectl-*.tar.gz
  run [--w N --h N ...]              compile the host architecture and run it
  run-bg [args]                      compile the host architecture and run in background
  logs | stop | clean                follow log / stop app / remove build/ and dist/
  selftest [<arch>|all]              build and run self-tests
  shell                              bash inside the container
  up | down | rebuild | deploy | status
  bridge                             start the 小禾 bridge (mock mode, port 8787)
  -- <cmd> ...                       raw command inside the container

  screen: http://$(host_ip):$PORT/     (PORT=$PORT)

env passed into the container: PORT JOBS HOMECTL_W HOMECTL_H HOMECTL_DISPLAY
HOMECTL_WEB HOMECTL_FONT HOMECTL_ASSETS
EOF
}

cmd=${1:-help}
[ $# -gt 0 ] && shift

case "$cmd" in
help | -h | --help) usage ;;

up) docker compose up -d && echo "screen: http://$(host_ip):$PORT/" ;;
down) docker compose down ;;
rebuild) docker compose build dev && docker compose up -d ;;
deploy) docker compose --profile deploy up -d --build app ;;
bridge)
    docker compose --profile ai up -d bridge
    echo "bridge: http://localhost:8787/health   logs: docker compose --profile ai logs -f bridge"
    ;;

shell)
    ensure_up
    exec_in bash
    ;;

status)
    docker compose ps --format 'container: {{.Name}} {{.State}} {{.Ports}}' 2>/dev/null || true
    echo "screen:    http://$(host_ip):$PORT/"
    ;;

--)
    ensure_up
    exec_in "$@"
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
        echo "screen: http://$(host_ip):$PORT/"
    fi
    ;;

*)
    # anything else is a raw command inside the container
    ensure_up
    exec_in "$cmd" "$@"
    ;;
esac
