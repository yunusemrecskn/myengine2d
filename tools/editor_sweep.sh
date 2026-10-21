#!/usr/bin/env bash
# Editör taraması: editörün bütün yüzeylerini (her sahne ve prefab, her
# nesnenin Inspector'ı, bütün bileşenler, Ayarlar sayfaları, paneller,
# listeler, kod editörü, Oynat/duraklat/durdur) otomatik açar. Debug
# derlemede ImGui'nin yapı doğrulamaları açıktır: bozuk bir yüzey (eşleşmeyen
# Begin/End, Push/Pop) çökme raporuyla yakalanır. Ayrıntı: Editor/App/Sweep.cpp.
#
#   ./tools/editor_sweep.sh                     # Metal, iki pencere boyu, bütün şablonlar
#   ./tools/editor_sweep.sh --backends "metal opengl vulkan"
#   ./tools/editor_sweep.sh --build build/mac-asan
#
# Kullanıcının editör tercihlerine dokunmaz (MYENGINE_EDITOR_NO_PERSIST);
# şablonlar geçici bir kopyada açılır.
set -euo pipefail
cd "$(dirname "$0")/.."

BUILD="build/mac-debug"
BACKENDS="metal"
SIZES="1600x1000 1000x700"
while [ $# -gt 0 ]; do
    case "$1" in
        --build)    BUILD="$2"; shift 2 ;;
        --backends) BACKENDS="$2"; shift 2 ;;
        --sizes)    SIZES="$2"; shift 2 ;;
        *) echo "Bilinmeyen seçenek: $1"; exit 2 ;;
    esac
done

APP="$BUILD/MyEngine.app/Contents/MacOS/MyEngine"
[ -x "$APP" ] || APP="$BUILD/MyEngine"
[ -x "$APP" ] || { echo "Editör bulunamadı: $BUILD (önce derleyin)"; exit 1; }

OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
status=0
for tpl in templates/*/; do
    name=$(basename "$tpl")
    for backend in $BACKENDS; do
        for size in $SIZES; do
            rm -rf "$OUT/proje"
            cp -R "$tpl" "$OUT/proje"
            log="$OUT/$name-$backend-$size.log"
            if MYENGINE_EDITOR_SWEEP=1 MYENGINE_EDITOR_NO_PERSIST=1 MYENGINE_MUTE=1 \
               MYENGINE_PROJECT="$OUT/proje" MYENGINE_RHI="$backend" MYENGINE_WINDOW_SIZE="$size" \
               "$APP" > "$log" 2>&1 && grep -q "\[TARAMA\] bitti" "$log"; then
                echo "  ✓ $name · $backend · $size — $(grep -o 'bitti: [0-9]* adım' "$log")"
            else
                echo "  ✗ $name · $backend · $size"
                grep -E "Assertion|COKME|\[TARAMA\]" "$log" | tail -6 | sed 's/^/      /'
                cp "$log" "$BUILD/editor_sweep_$name-$backend-$size.log"
                echo "      günlük: $BUILD/editor_sweep_$name-$backend-$size.log"
                status=1
            fi
            grep -E "^\[(ERROR|WARN)\]" "$log" | grep -v "No content root" | sort | uniq -c | sed 's/^/      /' || true
        done
    done
done
[ $status -eq 0 ] && echo "Editör taraması temiz." || echo "Editör taramasında sorun var."
exit $status
