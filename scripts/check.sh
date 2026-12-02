#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail

cd "$(dirname "$0")/.."

cmake --preset dev
cmake --build --preset dev
ctest --preset dev

scripts/format.sh --check

cargo test --manifest-path crates/haldx-tools/Cargo.toml

echo "check: all gates passed"
