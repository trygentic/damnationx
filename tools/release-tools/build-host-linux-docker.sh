#!/usr/bin/env bash
# Build the Linux release packages in Docker on this machine, one per platform:
#   tools/release-tools/build-host-linux-docker.sh VERSION OUTPUT [linux-arm64] [linux-x64]
# arm64 runs natively on Apple Silicon; x64 runs under emulation and is much slower.
# Build trees and caches live in OUTPUT/linux-build/<platform>, outside the repository.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
version=${1:?version}
output=$(mkdir -p "${2:?output dir}" && cd "$2" && pwd)
shift 2
[[ $# -gt 0 ]] && platforms=("$@") || platforms=(linux-arm64 linux-x64)
inputs=${DAMNATIONX_RELEASE_INPUTS:?set DAMNATIONX_RELEASE_INPUTS to the release inputs folder}
top=$(git -C "$repo" rev-parse --show-toplevel)
common=$(cd "$repo" && cd "$(git rev-parse --git-common-dir)" && pwd)
jobs=${CARGO_BUILD_JOBS:-6}
for platform in "${platforms[@]}"; do
  case $platform in
    linux-arm64) docker_platform=linux/arm64 ;;
    linux-x64) docker_platform=linux/amd64 ;;
    *) echo "Unknown platform $platform" >&2; exit 2 ;;
  esac
  image=damnationx-linux-builder:$platform
  docker build --platform "$docker_platform" -t "$image" -f "$repo/tools/release-tools/linux-builder.Dockerfile" "$repo/tools/release-tools"
  work=$output/linux-build/$platform
  mkdir -p "$work/cargo-registry"
  # The checkout and git directory are mounted at their own paths so a worktree's
  # .git file still resolves; the shared git directory is read-only. DAMNATIONX_SENTRY_DSN goes in only when it is
  # set here, empty included; otherwise build-host-linux.sh uses its default.
  docker run --rm --platform "$docker_platform" \
    -v "$top:$top" -v "$common:$common:ro" -v "$inputs:$inputs:ro" -v "$output:$output" \
    -v "$work/cargo-registry:/opt/cargo/registry" \
    -e DAMNATIONX_RELEASE_INPUTS="$inputs" -e CARGO_BUILD_JOBS="$jobs" \
    -e DAMNATIONX_LINUX_BUILD_DIR="$work/build" -e CARGO_TARGET_DIR="$work/target" \
    -e DAMNATIONX_D2R_HELPER_CACHE="$work/d2r-helper" -e DAMNATIONX_STRIP_SYMBOLS="${DAMNATIONX_STRIP_SYMBOLS:-1}" \
    -e DAMNATIONX_SENTRY_DSN \
    -w "$repo" "$image" bash tools/release-tools/build-host-linux.sh "$version" "$output" \
    2>&1 | tee "$output/build-$platform.log"
done
