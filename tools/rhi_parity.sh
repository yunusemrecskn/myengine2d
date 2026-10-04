#!/usr/bin/env bash
# Uc render backend'inin AYNI goruntuyu urettigini dogrular.
#
# MyEngineRhiParity ayni deterministik sahneyi offscreen bir hedefe cizer ve
# PNG'ye yazar. Her kanalda en fazla 1/255 fark kabul edilir: Metal fragment
# shader'i Apple GPU'larinda iki kat hizli calisan yarim hassasiyetle (half)
# hesaplar, sonuc digerlerinden en cok 1 birim ayrilabilir (gozle gorulmez).
# Daha buyuk fark bir backend'in shader/koordinat/harmanlama davranisinin
# ayristigini gosterir.
#
#   ./tools/rhi_parity.sh [build-dizini]
set -euo pipefail
cd "$(dirname "$0")/.."

BUILD="${1:-build/mac-debug}"
TOOL="$BUILD/MyEngineRhiParity"
COMPARE="$BUILD/MyEngineRenderBench"
TOLERANCE=1
[ -x "$TOOL" ] || { echo "Bulunamadi: $TOOL (once BUILD_TESTING=ON ile derle)"; exit 1; }
[ -x "$COMPARE" ] || { echo "Bulunamadi: $COMPARE"; exit 1; }

OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

status=0
# İki sahne: düz batch yolu ve ekran efektleri (HDR + parlama + renk ayarı + vinyet).
for mode in batch post; do
    echo "[$mode]"
    produced=()
    for backend in opengl metal vulkan; do
        arg=""
        [ "$mode" = post ] && arg=post
        if "$TOOL" "$backend" "$OUT/$mode-$backend.png" $arg >/dev/null 2>&1; then
            echo "  ✓ $backend"
            produced+=("$backend")
        else
            echo "  – $backend (bu platformda yok / baslatilamadi)"
        fi
    done

    [ ${#produced[@]} -ge 2 ] || { echo "Karsilastirma icin en az iki backend gerekir."; exit 1; }

    reference="${produced[0]}"
    for backend in "${produced[@]:1}"; do
        a="$OUT/$mode-$reference.png"; b="$OUT/$mode-$backend.png"
        if cmp -s "$a" "$b"; then
            echo "  = $backend, $reference ile birebir ayni"
        elif "$COMPARE" compare "$a" "$b" "$TOLERANCE" >/dev/null; then
            echo "  ≈ $backend, $reference ile ayni (kanal farki <= $TOLERANCE)"
        else
            echo "  ! $backend, $reference ile FARKLI"
            "$COMPARE" compare "$a" "$b" "$TOLERANCE" | sed 's/^/    /'
            status=1
        fi
    done
done

[ $status -eq 0 ] && echo "Gorsel esitlik dogrulandi (${#produced[@]} backend, 2 sahne)." \
                  || echo "Gorsel esitlik BOZUK."
exit $status
