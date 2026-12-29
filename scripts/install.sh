#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Installs a built haldx Release tree (host, libraries, headers, CMake package,
# lift tools and Rust CLI tools) into a self-contained prefix.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

prefix="${HALD_X_INSTALL_PREFIX:-$HOME/.local/share/haldx}"
build_dir="build/release"
link_bin="${HALD_X_LINK_DIR:-$HOME/.local/bin}"
skip_tools=false
no_link=false
uninstall_prefix=""

usage() {
    cat <<'USAGE'
usage: scripts/install.sh [options]

Instala el build Release de haldx (host, librerías, headers, paquete CMake,
herramientas de lift y CLIs Rust) en un prefijo autocontenido y crea enlaces
simbólicos opcionales en ~/.local/bin.

Opciones:
  --prefix DIR          prefijo de instalación (default ~/.local/share/haldx)
  --build-dir DIR       árbol de build de CMake (default build/release)
  --link-bin DIR        directorio de enlaces simbólicos (default ~/.local/bin)
  --no-link-bin         no crear enlaces simbólicos en ~/.local/bin
  --skip-tools          no compilar ni instalar haldx-forge/haldx-cartridge-check
  --uninstall [PREFIX]  elimina una instalación y sus enlaces simbólicos
  -h, --help            muestra esta ayuda
USAGE
}

die() {
    echo "haldx install: $*" >&2
    exit 1
}

die_usage() {
    echo "haldx install: $*" >&2
    usage >&2
    exit 2
}

abspath() {
    python3 -c 'import os, sys; print(os.path.abspath(os.path.expanduser(sys.argv[1])))' "$1"
}

while (($#)); do
    case "$1" in
    --prefix)
        (($# >= 2)) || die_usage "--prefix needs a directory"
        prefix=$2
        shift 2
        ;;
    --build-dir)
        (($# >= 2)) || die_usage "--build-dir needs a directory"
        build_dir=$2
        shift 2
        ;;
    --link-bin)
        (($# >= 2)) || die_usage "--link-bin needs a directory"
        link_bin=$2
        no_link=false
        shift 2
        ;;
    --no-link-bin)
        no_link=true
        shift
        ;;
    --skip-tools)
        skip_tools=true
        shift
        ;;
    --uninstall)
        if (($# >= 2)) && [[ $2 != -* ]]; then
            uninstall_prefix=$2
            shift 2
        else
            uninstall_prefix=$prefix
            shift
        fi
        ;;
    -h | --help)
        usage
        exit 0
        ;;
    *)
        die_usage "unknown option: $1 (see --help)"
        ;;
    esac
done

prefix="$(abspath "$prefix")"
link_bin="$(abspath "$link_bin")"
build_dir="$(abspath "$build_dir")"

tools=(haldx haldx-console haldx-forge haldx-cartridge-check)

remove_links() {
    local target_prefix=$1 tool link target
    for tool in "${tools[@]}"; do
        link="$link_bin/$tool"
        [[ -L $link ]] || continue
        target="$(readlink "$link")"
        if [[ $target == "$target_prefix/bin/$tool" ]]; then
            rm -f "$link"
            echo "haldx install: removed link $link"
        fi
    done
}

is_haldx_prefix() {
    local dir=$1
    [[ -f "$dir/lib/cmake/haldx/haldxConfig.cmake" && -x "$dir/bin/haldx" ]]
}

if [[ -n $uninstall_prefix ]]; then
    uninstall_prefix="$(abspath "$uninstall_prefix")"
    [[ -d $uninstall_prefix ]] || die "prefix does not exist: $uninstall_prefix"
    is_haldx_prefix "$uninstall_prefix" ||
        die "refusing to remove '$uninstall_prefix': it does not look like a haldx install"
    remove_links "$uninstall_prefix"
    rm -rf "$uninstall_prefix"
    echo "haldx install: removed $uninstall_prefix"
    exit 0
fi

# --- Sources ---------------------------------------------------------------

[[ -f "$build_dir/CMakeCache.txt" ]] ||
    die "no CMake build found at $build_dir
       run: ./scripts/bootstrap.sh
       or:  cmake --preset release && cmake --build --preset release"
[[ -x "$build_dir/bin/haldx" ]] ||
    die "haldx is not built at $build_dir/bin/haldx
       run: cmake --build --preset release"
[[ -x "$build_dir/bin/haldx-console" ]] ||
    die "haldx-console is not built at $build_dir/bin/haldx-console
       build the full release tree first"

if [[ -e $prefix ]]; then
    is_haldx_prefix "$prefix" || [[ -z "$(ls -A "$prefix" 2>/dev/null)" ]] ||
        die "refusing to use '$prefix': it exists and is not a haldx install"
fi

# --- CMake install ----------------------------------------------------------

mkdir -p "$prefix"
cmake --install "$build_dir" --prefix "$prefix"

# --- Rust CLI tools ---------------------------------------------------------

if ! $skip_tools; then
    if ! command -v cargo >/dev/null 2>&1; then
        die "cargo not found; instala Rust o usá --skip-tools"
    fi
    echo "haldx install: compiling haldx-forge and haldx-cartridge-check..."
    cargo build --release --manifest-path crates/haldx-tools/Cargo.toml
    for tool in haldx-forge haldx-cartridge-check; do
        tool_bin="crates/haldx-tools/target/release/$tool"
        [[ -x $tool_bin ]] || die "missing built tool $tool_bin"
        install -m 755 "$tool_bin" "$prefix/bin/$tool"
    done
fi

# --- PATH symlinks ----------------------------------------------------------

if ! $no_link; then
    mkdir -p "$link_bin"
    for tool in "${tools[@]}"; do
        [[ -x "$prefix/bin/$tool" ]] || continue
        link="$link_bin/$tool"
        if [[ -e $link && ! -L $link ]]; then
            echo "haldx install: keeping existing file $link (not a symlink)" >&2
            continue
        fi
        ln -sfn "$prefix/bin/$tool" "$link"
    done
    echo "haldx install: tools linked in $link_bin"
fi

# --- Smoke test -------------------------------------------------------------

smoke_tools=(haldx haldx-console)
$skip_tools || smoke_tools+=(haldx-forge haldx-cartridge-check)
for tool in "${smoke_tools[@]}"; do
    [[ -x "$prefix/bin/$tool" ]] || die "installed tool missing: $prefix/bin/$tool"
    "$prefix/bin/$tool" --help >/dev/null 2>&1 ||
        die "installed tool failed smoke test: $prefix/bin/$tool --help"
done

echo "haldx install: done -> $prefix"
echo "haldx install: consume with cmake -DCMAKE_PREFIX_PATH=\"$prefix\""
if ! $no_link; then
    echo "haldx install: add '$link_bin' to PATH to use haldx, haldx-console, haldx-forge"
fi
