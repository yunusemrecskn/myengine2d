#!/usr/bin/env bash
# Uc render backend'inin AYNI goruntuyu urettigini dogrular.
#
# MyEngineRhiParity ayni deterministik sahneyi offscreen bir hedefe cizer ve
# PNG'ye yazar. Ciktilarin byte-byte ayni olmasi beklenir; farklilik bir
# backend'in shader/koordinat/harmanlama davranisinin ayristigini gosterir.
#
#   ./tools/rhi_parity.sh [build-dizini]
set -euo pipefail
cd "$(dirname "$0")/.."

BUILD="${1:-build/mac-debug}"
TOOL="$BUILD/MyEngineRhiParity"
[ -x "$TOOL" ] || { echo "Bulunamadi: $TOOL (once BUILD_TESTING=ON ile derle)"; exit 1; }

OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

produced=()
for backend in opengl metal vulkan; do
    if "$TOOL" "$backend" "$OUT/$backend.png" >/dev/null 2>&1; then
        echo "  ✓ $backend"
        produced+=("$backend")
    else
        echo "  – $backend (bu platformda yok / baslatilamadi)"
    fi
done

[ ${#produced[@]} -ge 2 ] || { echo "Karsilastirma icin en az iki backend gerekir."; exit 1; }

reference="${produced[0]}"
status=0
for backend in "${produced[@]:1}"; do
    if cmp -s "$OUT/$reference.png" "$OUT/$backend.png"; then
        echo "  = $backend, $reference ile ayni"
    else
        echo "  ! $backend, $reference ile FARKLI"
        status=1
    fi
done

[ $status -eq 0 ] && echo "Gorsel esitlik dogrulandi (${#produced[@]} backend)." \
                  || echo "Gorsel esitlik BOZUK."
exit $status
