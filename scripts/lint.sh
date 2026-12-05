#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Static quality gate: format, clang-tidy, cargo clippy, shellcheck, yamllint.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

if [[ ! -f build/dev/compile_commands.json ]]; then
    cmake --preset dev >/dev/null
fi

scripts/format.sh --check

mapfile -t cpp_files < <(git ls-files '*.c' '*.cpp')
if ((${#cpp_files[@]})); then
    if ! command -v clang-tidy >/dev/null 2>&1; then
        echo "lint: clang-tidy not found" >&2
        exit 1
    fi
    # Optional targets (SDL3) are absent on some hosts. Lint only translation
    # units that the configured build actually knows about instead of feeding
    # clang-tidy a file without flags and headers.
    mapfile -t cpp_files < <(python3 - "${cpp_files[@]}" <<'PY'
import json
import os
import sys

with open("build/dev/compile_commands.json", encoding="utf-8") as handle:
    entries = json.load(handle)
compiled = {os.path.realpath(entry["file"]) for entry in entries}
for path in sys.argv[1:]:
    if os.path.realpath(path) in compiled:
        print(path)
    else:
        print(f"lint: skipping {path} (not in compile_commands.json)", file=sys.stderr)
PY
)
    if ((${#cpp_files[@]})); then
        clang-tidy -p build/dev --quiet --warnings-as-errors='*' "${cpp_files[@]}"
    fi
fi

if ! command -v cargo >/dev/null 2>&1; then
    echo "lint: cargo not found" >&2
    exit 1
fi
cargo clippy --manifest-path crates/haldx-tools/Cargo.toml --all-targets -- -D warnings

if command -v shellcheck >/dev/null 2>&1; then
    mapfile -t shell_files < <(git ls-files '*.sh')
    if ((${#shell_files[@]})); then
        shellcheck "${shell_files[@]}"
    fi
else
    echo "lint: shellcheck not installed; skipped locally (CI enforces it)"
fi

if command -v yamllint >/dev/null 2>&1; then
    mapfile -t yaml_files < <(git ls-files '*.yml' '*.yaml')
    if ((${#yaml_files[@]})); then
        yamllint --strict "${yaml_files[@]}"
    fi
else
    echo "lint: yamllint not installed; validating YAML syntax with PyYAML if available"
    python3 - <<'PY'
import glob
import sys

try:
    import yaml
except ImportError:
    sys.exit(0)

for path in sorted(glob.glob(".github/workflows/*.yml") + glob.glob(".github/workflows/*.yaml")):
    with open(path, encoding="utf-8") as handle:
        yaml.safe_load(handle)
    print(f"yaml ok: {path}")
PY
fi

echo "lint: all gates passed"
