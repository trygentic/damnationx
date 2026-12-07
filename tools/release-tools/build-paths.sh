# shellcheck shell=bash
# Sourced by build-host-macos.sh, build-host-linux.sh, build-web.sh and ../build-wasm-host.sh after they set
# $repo. No build machine path may ship: Rust and C/C++ source paths under the repository, the home folder and
# Cargo's home read as /damnationx-source, /home and /cargo, and the host's build.rs names its checkout fallback
# folders under the same prefix. check_build_paths fails the release when one is left anyway.
# Windows (build-host-windows.ps1) remaps the Rust paths the same way; MSVC has no equivalent for C++.
: "${repo:?build-paths.sh needs \$repo, the repository root}"
export DAMNATIONX_REMAP_PATH_PREFIX=/damnationx-source
cargo_home=${CARGO_HOME:-$HOME/.cargo}
# rustc and the C compilers apply the last prefix that matches, so the most specific comes last.
export RUSTFLAGS="--remap-path-prefix=$HOME=/home --remap-path-prefix=$cargo_home=/cargo --remap-path-prefix=$repo=$DAMNATIONX_REMAP_PATH_PREFIX"
export CFLAGS="-ffile-prefix-map=$HOME=/home -ffile-prefix-map=$repo=$DAMNATIONX_REMAP_PATH_PREFIX"
export CXXFLAGS=$CFLAGS

# ARCHIVE (.tar.gz) or FOLDER: fail when any file in it names the repository, the home folder or Cargo's home.
check_build_paths() {
  local dir tmp='' found prefix patterns=(-e "$repo")
  # The home folders only as a folder, with the / after them: in the Linux container $HOME is /root, which
  # ordinary text also holds (root_type/root_obj, %s/roots, a certificate's /root-ca.crt, libsystemd's own /root).
  for prefix in "$HOME" "$cargo_home"; do
    if [[ ${#prefix} -gt 1 ]]; then patterns+=(-e "$prefix/"); fi
  done
  if [[ -d $1 ]]; then dir=$1; else tmp=$(mktemp -d); dir=$tmp; tar -xzf "$1" -C "$dir"; fi
  found=$(cd "$dir" && grep -r -a -l -F "${patterns[@]}" . || true)
  [[ -z $tmp ]] || rm -rf "$tmp"
  if [[ -n $found ]]; then
    printf 'These files in %s name a build machine path (%s):\n%s\n' "$(basename "$1")" "${patterns[*]}" "$found" >&2
    echo 'Rebuild them with build-paths.sh sourced (cached binaries from before it need DAMNATIONX_PACKAGE_ONLY=false).' >&2
    return 1
  fi
}
