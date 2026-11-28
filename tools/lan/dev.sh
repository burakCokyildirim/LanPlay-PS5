#!/usr/bin/env bash
# Run upstream make targets inside the pinned Ubuntu 24.04 build container.
#
#   tools/lan/dev.sh                # make app   (folder build into dist/)
#   tools/lan/dev.sh test           # host unit tests
#   tools/lan/dev.sh deploy         # build + FTP upload (needs PS5_HOST)
#   tools/lan/dev.sh shell          # interactive shell in the container
#
# macOS/Apple Silicon: runs linux/amd64 under Rosetta, matching CI.
# Linux/WSL hosts with clang-18 installed can call `make <target>` directly.
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
image=${LANPLAY_BUILD_IMAGE:-lanplay-build:24.04}
platform=${LANPLAY_BUILD_PLATFORM:-linux/amd64}

command -v docker >/dev/null || { echo "docker is required (Docker Desktop or OrbStack on macOS)" >&2; exit 2; }

if ! docker image inspect "$image" >/dev/null 2>&1 || [[ ${LANPLAY_REBUILD_IMAGE:-0} == 1 ]]; then
    echo "==> building $image ($platform) from Dockerfile.build"
    docker build --platform "$platform" -t "$image" -f "$root/Dockerfile.build" "$root"
fi

mkdir -p "$root/.deps/home"
tty_flags=()
[[ -t 0 && -t 1 ]] && tty_flags=(-it)

run() {
    # ${arr[@]+...} keeps macOS bash 3.2 happy with `set -u` and an empty array.
    docker run --rm ${tty_flags[@]+"${tty_flags[@]}"} --platform "$platform" \
        --user "$(id -u):$(id -g)" \
        -e HOME=/workspace/.deps/home \
        -e BUILD_JOBS="${BUILD_JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}" \
        -e PS5_HOST -e FTP_PORT -e PS5_FTP_USER -e PS5_FTP_PASSWORD -e DEPLOY_FORMAT \
        -v "$root:/workspace" -w /workspace \
        "$image" "$@"
}

if [[ ${1:-} == shell ]]; then
    run bash
else
    run make --no-print-directory "${@:-app}"
fi
