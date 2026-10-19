#!/usr/bin/env bash
# Uc render backend'inin AYNI goruntuyu urettigini dogrular.
#
# MyEngineRhiParity ayni deterministik sahneyi offscreen bir hedefe cizer ve
# PNG'ye yazar. Her kanalda en fazla 1/255 fark kabul edilir (aydinlatma
# sahnesinde 2/255): Metal fragment shader'i Apple GPU'larinda iki kat hizli
# calisan yarim hassasiyetle (half) ve hizli matematikle hesaplar; sonuc
# digerlerinden en cok 1-2 birim ayrilabilir (gozle gorulmez). Fark
# goruntusu icin: MyEngineRenderBench compare a.png b.png 1 fark.png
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
# Sahneler: düz batch yolu, ekran efektleri (HDR + parlama + renk ayarı +
# vinyet), 2D aydınlatma (ışıklar, gölge, normal map, ışıksız quad), şekiller
# (çokgen, çizgi, 9 dilim, parallax), kullanıcı shader'ları ve alt görüntü.
for mode in batch post light shapes shader viewport; do
    echo "[$mode]"
    produced=()
    for backend in opengl metal vulkan; do
        arg=""
        [ "$mode" != batch ] && arg=$mode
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
        TOLERANCE=1
        [ "$mode" = light ] && TOLERANCE=2
        if cmp -s "$a" "$b"; then
            echo "  = $backend, $reference ile birebir ayni"
        elif "$COMPARE" compare "$a" "$b" "$TOLERANCE" >/dev/null; then
            echo "  ≈ $backend, $reference ile ayni (kanal farki <= $TOLERANCE)"
        else
            echo "  ! $backend, $reference ile FARKLI"
            "$COMPARE" compare "$a" "$b" "$TOLERANCE" | sed 's/^/    /' || true
            status=1
        fi
    done
done

[ $status -eq 0 ] && echo "Gorsel esitlik dogrulandi (${#produced[@]} backend, 5 sahne)." \
                  || echo "Gorsel esitlik BOZUK."
exit $status
