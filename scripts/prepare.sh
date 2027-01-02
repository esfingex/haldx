#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Instala las dependencias del sistema, compila haldx (Release) y lo instala.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1
repo_root=$PWD

prefix="${HALD_X_INSTALL_PREFIX:-$HOME/.local/share/haldx}"
dxvk_include="${HALD_X_DXVK_INCLUDE_DIR:-}"
jobs="${HALD_X_JOBS:-}"
skip_deps=false
no_install=false
run_tests=false
no_link_bin=false

usage() {
    cat <<'USAGE'
usage: scripts/prepare.sh [options]

Prepara haldx: instala las librerías de compilación según el sistema
operativo, compila con el preset Release y lo instala en un prefijo.

Opciones:
  --prefix DIR          prefijo de instalación (default: ~/.local/share/haldx)
  --dxvk-include DIR    headers de DXVK Native (para el puente D3D9; si existe
                        ../nfsu2-haldx/work/dxvk-native se detecta solo)
  --jobs N              paralelismo de compilación
  --skip-deps           no instala paquetes del sistema
  --no-install          compila pero no instala
  --test                corre ctest --preset release después de compilar
  --no-link-bin         no crear enlaces simbólicos en ~/.local/bin
  -h, --help            muestra esta ayuda
USAGE
}

die() {
    echo "haldx prepare: $*" >&2
    exit 1
}

die_usage() {
    echo "haldx prepare: $*" >&2
    usage >&2
    exit 2
}

while (($#)); do
    case "$1" in
    --prefix)
        (($# >= 2)) || die_usage "--prefix needs a directory"
        prefix=$2
        shift 2
        ;;
    --dxvk-include)
        (($# >= 2)) || die_usage "--dxvk-include needs a directory"
        dxvk_include=$2
        shift 2
        ;;
    --jobs)
        (($# >= 2)) || die_usage "--jobs needs a positive number"
        jobs=$2
        shift 2
        ;;
    --skip-deps) skip_deps=true; shift ;;
    --no-install) no_install=true; shift ;;
    --test) run_tests=true; shift ;;
    --no-link-bin) no_link_bin=true; shift ;;
    -h | --help) usage; exit 0 ;;
    *) die_usage "unknown option: $1" ;;
    esac
done

if [[ -z $jobs ]]; then
    jobs="$(nproc 2>/dev/null || echo 2)"
fi
[[ $jobs =~ ^[1-9][0-9]*$ ]] || die_usage "--jobs must be a positive integer"

detect_pm() {
    if [[ $(uname -s) == Darwin ]]; then
        command -v brew >/dev/null 2>&1 && { echo brew; return; }
        echo none
    elif command -v pacman >/dev/null 2>&1; then
        echo pacman
    elif command -v apt-get >/dev/null 2>&1; then
        echo apt
    elif command -v dnf >/dev/null 2>&1; then
        echo dnf
    elif command -v zypper >/dev/null 2>&1; then
        echo zypper
    elif command -v apk >/dev/null 2>&1; then
        echo apk
    elif command -v xbps-install >/dev/null 2>&1; then
        echo xbps
    else
        echo none
    fi
}

run_privileged() {
    if [[ ${EUID:-$(id -u)} -eq 0 ]]; then
        "$@"
    elif command -v sudo >/dev/null 2>&1; then
        sudo "$@"
    else
        die "se necesitan permisos de root para instalar paquetes; corré como root o instalá las dependencias manualmente"
    fi
}

install_dependencies() {
    local pm os_name
    pm="$(detect_pm)"
    os_name="$(. /etc/os-release 2>/dev/null && echo "${PRETTY_NAME:-${NAME:-Linux}}" || echo Linux)"
    echo "[haldx] sistema: $os_name (gestor: $pm)"
    case "$pm" in
    pacman)
        run_privileged pacman -S --needed --noconfirm \
            base-devel clang cmake ninja git pkgconf python python-pip patch tar \
            rust zlib sdl3 vulkan-icd-loader
        ;;
    apt)
        run_privileged apt-get update
        run_privileged env DEBIAN_FRONTEND=noninteractive apt-get install -y \
            build-essential clang cmake ninja-build pkg-config git python3 python3-pip \
            patch tar zlib1g-dev libvulkan1 libsdl3-dev cargo rustc
        ;;
    dnf)
        run_privileged dnf install -y \
            clang cmake ninja-build pkgconf-pkg-config git python3 python3-pip \
            patch tar zlib-devel vulkan-loader SDL3-devel cargo rust
        ;;
    zypper)
        run_privileged zypper --non-interactive install \
            clang cmake ninja pkg-config git python3 python3-pip \
            patch tar zlib-devel libvulkan1 SDL3-devel cargo rust
        ;;
    apk)
        run_privileged apk add --no-cache \
            clang cmake ninja pkgconf git python3 py3-pip \
            patch tar zlib-dev vulkan-loader sdl3-dev cargo rust
        ;;
    xbps)
        run_privileged xbps-install -Sy \
            clang cmake ninja pkg-config git python3 python3-pip \
            patch tar zlib-devel vulkan-loader SDL3-devel cargo rust
        ;;
    brew)
        brew install cmake ninja pkg-config git python sdl3 rust
        ;;
    *)
        die "no reconozco el gestor de paquetes; instalá manualmente cmake, ninja, clang, pkg-config, git, python3, zlib y SDL3 (o usá --skip-deps)"
        ;;
    esac
    if command -v python3 >/dev/null 2>&1 &&
        ! python3 -c 'import capstone, pefile' >/dev/null 2>&1; then
        echo "[haldx] instalando módulos Python capstone y pefile..."
        python3 -m pip install --user --disable-pip-version-check capstone pefile ||
            python3 -m pip install --user --disable-pip-version-check --break-system-packages capstone pefile ||
            echo "[haldx] warning: no se pudieron instalar capstone/pefile; las herramientas de lift los necesitan" >&2
    fi
}

if ! $skip_deps; then
    install_dependencies
fi

for tool in cmake ninja clang clang++; do
    command -v "$tool" >/dev/null 2>&1 || die "falta '$tool'; instalá las dependencias o corré sin --skip-deps"
done

if [[ -z $dxvk_include ]]; then
    for candidate in \
        "$repo_root/../nfsu2-haldx/work/dxvk-native/usr/include/dxvk" \
        "$repo_root/work/dxvk-native/usr/include/dxvk"; do
        if [[ -f "$candidate/d3d9.h" ]]; then
            dxvk_include="$candidate"
            break
        fi
    done
fi
if [[ -n $dxvk_include && ! -f "$dxvk_include/d3d9.h" ]]; then
    die "--dxvk-include no contiene d3d9.h: $dxvk_include"
fi

echo "[haldx] configurando Release..."
cmake_args=(--preset release)
if [[ -n $dxvk_include ]]; then
    echo "[haldx] DXVK Native: $dxvk_include"
    cmake_args+=("-DHALD_X_DXVK_INCLUDE_DIR=$dxvk_include")
else
    echo "[haldx] DXVK Native no detectado; se compila haldx sin el puente D3D9"
fi
CC=clang CXX=clang++ cmake "${cmake_args[@]}"
cmake --build --preset release --parallel "$jobs"

if $run_tests; then
    ctest --preset release --output-on-failure
fi

if ! $no_install; then
    install_args=(--prefix "$prefix" --build-dir build/release)
    if $no_link_bin; then
        install_args+=(--no-link-bin)
    fi
    "$repo_root/scripts/install.sh" "${install_args[@]}"
    echo "[haldx] instalado en: $prefix"
fi
echo "[haldx] listo"
