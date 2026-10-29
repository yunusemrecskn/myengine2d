#!/usr/bin/env bash
# Strict parity + retained/indirect lifetime checks, preserving logs and PNGs.
#   tools/rhi_parity.sh [build-directory] [output-directory]
set -euo pipefail
cd "$(dirname "$0")/.."
exec python3 tools/render_checks.py --build "${1:-build/mac-debug}" --out "${2:-build/render-checks}"
