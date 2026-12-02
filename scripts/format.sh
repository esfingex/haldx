#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

mode="write"
if [[ ${1:-} == "--check" ]]; then
    mode="check"
fi

if ! command -v clang-format >/dev/null 2>&1; then
    echo "format: clang-format not found" >&2
    exit 1
fi

if git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    mapfile -t cpp_files < <(git ls-files '*.c' '*.h' '*.cpp' '*.hpp')
else
    mapfile -t cpp_files < <(find . -path ./build -prune -o \
        \( -name '*.c' -o -name '*.h' -o -name '*.cpp' -o -name '*.hpp' \) -print)
fi

if ((${#cpp_files[@]})); then
    if [[ $mode == "check" ]]; then
        clang-format --dry-run --Werror "${cpp_files[@]}"
    else
        clang-format -i "${cpp_files[@]}"
    fi
fi

if [[ -f crates/haldx-tools/Cargo.toml ]]; then
    if ! command -v cargo >/dev/null 2>&1; then
        echo "format: cargo not found" >&2
        exit 1
    fi
    if [[ $mode == "check" ]]; then
        cargo fmt --manifest-path crates/haldx-tools/Cargo.toml --check
    else
        cargo fmt --manifest-path crates/haldx-tools/Cargo.toml
    fi
fi

echo "format: ${mode} ok"
