#!/usr/bin/env bash
# Build the browser release:
#   tools/release-tools/build-web.sh VERSION OUTPUT
# OUTPUT/DamnationX-VERSION-web.zip (with .sha256) holds the classic WebGPU game, its D2R sound importer and the
# browser launcher, for the GitHub release. OUTPUT/wasm-host is the 3D host for the website only.
# Source the 4.0.11 emsdk's emsdk_env.sh in this shell first. CMake accepts any newer emsdk, but the classic game
# built with one compiles, links and starts, then shows a black screen ("WebGPU frame presentation failed").
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
version=${1:?version}
output=$(mkdir -p "${2:?output dir}" && cd "$2" && pwd)
jobs=${CARGO_BUILD_JOBS:-4}
build=${DAMNATIONX_WEB_BUILD_DIR:-$repo/build-webgpu}
[[ $(emcc --version) == *") 4.0.11 "* ]] \
  || { echo 'emcc must be 4.0.11: source the 4.0.11 emsdk_env.sh in this shell' >&2; exit 2; }
# shellcheck source=build-paths.sh
source "$repo/tools/release-tools/build-paths.sh"
cd "$repo"

emcmake cmake -S "$repo" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DDEVILUTIONX_WEBGPU=ON -DDEVILUTIONX_DISABLE_EXCEPTIONS=OFF
cmake --build "$build" -j "$jobs"
(cd tools/launcher && CARGO_BUILD_JOBS=$jobs trunk build --release --dist "$build/launcher")

name=DamnationX-$version-web
rm -rf "$output/web" "$output/$name.zip"
mkdir -p "$output/web"
python3 tools/lobby/package_public.py "$build" "$output/web/$name"
check_build_paths "$output/web/$name"
(cd "$output/web" && zip -q -r -X "../$name.zip" "$name")
(cd "$output" && shasum -a 256 "$name.zip" > "$name.zip.sha256")

tools/build-wasm-host.sh --out-dir "$output/wasm-host" --jobs "$jobs"
echo "$output/$name.zip"
