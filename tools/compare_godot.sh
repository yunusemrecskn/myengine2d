#!/usr/bin/env bash
# MyEngine 2D ↔ Godot 4 render hızı kıyası (aynı makine, aynı sahneler).
#
# İki motor da aynı senaryoyu (bench/godot/bench.gd ↔ tests/render_bench.cpp
# --window) 1280×720 piksellik pencereye, VSync kapalı ve kare sınırı olmadan
# çizer. Her senaryo her motorda --reps kez, sırayla dönüşümlü çalıştırılır
# (ısınma/termal etki iki tarafa eşit dağılsın); her motorun EN İYİ koşusu
# raporlanır.
#
#   ./tools/compare_godot.sh                          # metal, 10k sprite, 3000 gövde
#   ./tools/compare_godot.sh --backends "metal vulkan opengl" --count 50000
#   GODOT=/yol/Godot ./tools/compare_godot.sh --scenarios "static rotated" --physics ""
#
# Fizik senaryolarında (--physics) --physics-count kadar dinamik gövde bir kaba
# dökülür ve her kare TAM BİR 1/60 sn adım atılır (Godot: --fixed-fps 60). Uyku
# iki motorda da kapalıdır: yerleşen gövdeler ölçümden düşmez.
#
# Sütunlar:
#   FPS ort   = 1000 / (toplam süre / kare) — kullanıcının gördüğü hız
#   p50 ms    = medyan kare süresi (pencere sunucusunun ara sıra beklettiği
#               kareleri dışarıda bırakır; motor maliyetini daha iyi gösterir)
#   CPU ms    = MyEngine: SceneRenderer süresi; Godot: render CPU + kare kurulumu
#   fizik ms  = MyEngine: Scene::onUpdate (adım + ECS eşitleme);
#               Godot: Performance.TIME_PHYSICS_PROCESS
set -euo pipefail
export LC_ALL=C   # awk/sort ondalık ayırıcı: nokta
cd "$(dirname "$0")/.."

BUILD="build/mac-release"
BACKENDS="metal"
SCENARIOS="empty static glow lights scaled rotated multitex tilemap text hierarchy overdraw"
COUNT=10000
PHYSICS="physics_boxes physics_circles"
PHYSICS_COUNT=3000
FRAMES=1200
REPS=3
GODOT="${GODOT:-}"

while [ $# -gt 0 ]; do
    case "$1" in
        --build)     BUILD="$2"; shift 2 ;;
        --backends)  BACKENDS="$2"; shift 2 ;;
        --scenarios) SCENARIOS="$2"; shift 2 ;;
        --count)     COUNT="$2"; shift 2 ;;
        --physics)   PHYSICS="$2"; shift 2 ;;
        --physics-count) PHYSICS_COUNT="$2"; shift 2 ;;
        --frames)    FRAMES="$2"; shift 2 ;;
        --reps)      REPS="$2"; shift 2 ;;
        --godot)     GODOT="$2"; shift 2 ;;
        *) echo "Bilinmeyen secenek: $1"; exit 2 ;;
    esac
done

if [ -z "$GODOT" ]; then
    for candidate in "$HOME/Desktop/Godot.app/Contents/MacOS/Godot" \
                     "/Applications/Godot.app/Contents/MacOS/Godot" \
                     "$(command -v godot 2>/dev/null || true)"; do
        [ -n "$candidate" ] && [ -x "$candidate" ] && { GODOT="$candidate"; break; }
    done
fi
[ -x "$GODOT" ] || { echo "Godot bulunamadi (GODOT=/yol/Godot verin)"; exit 1; }
BENCH="$BUILD/MyEngineRenderBench"
[ -x "$BENCH" ] || { echo "Bulunamadi: $BENCH (cmake --build --preset mac-release)"; exit 1; }

# Proje ilk kez açılıyorsa içe aktarma (.godot/) bir kez yapılır.
[ -d bench/godot/.godot ] || "$GODOT" --headless --path bench/godot --import >/dev/null 2>&1 || true

godot_args() {
    case "$1" in
        metal)  echo "--rendering-driver metal" ;;
        vulkan) echo "--rendering-driver vulkan" ;;
        opengl) echo "--rendering-method gl_compatibility --rendering-driver opengl3" ;;
    esac
}

# Aynı senaryonun koşuları içinden en iyisi (en düşük ortalama kare süresi).
best() { sort -t' ' -k3 -g | head -1; }

echo "Godot : $("$GODOT" --version 2>/dev/null | head -1)"
echo "Cihaz : $(sysctl -n machdep.cpu.brand_string 2>/dev/null || uname -m)"
echo "Ayar  : 1280x720 pencere, VSync kapali, $FRAMES kare, en iyi $REPS kosu"

# run <backend> <senaryo> <sayı> [godot ek argümanları] → "me_satırı|gd_satırı"
run_pair() {
    local backend="$1" sc="$2" count="$3"; shift 3
    local me_runs="" gd_runs="" line
    for _ in $(seq "$REPS"); do
        line=$("$BENCH" "$backend" --window --only "$sc" --frames "$FRAMES" \
                   --count "$count" 2>/dev/null | grep '^RESULT' || true)
        [ -n "$line" ] && me_runs+="$line"$'\n'
        # shellcheck disable=SC2046
        line=$("$GODOT" --path bench/godot --disable-vsync $(godot_args "$backend") "$@" \
                   -- --scenario="$sc" --frames="$FRAMES" --count="$count" 2>/dev/null \
                   | grep '^RESULT' || true)
        [ -n "$line" ] && gd_runs+="$line"$'\n'
    done
    printf "%s|%s" "$(printf "%s" "$me_runs" | grep RESULT | best || true)" \
                   "$(printf "%s" "$gd_runs" | grep RESULT | best || true)"
}

# row <senaryo> <me> <gd> <ms sütunu: 6 = render CPU, 7 = fizik>
row() {
    awk -v sc="$1" -v me="$2" -v gd="$3" -v col="$4" 'BEGIN {
        split(me, m, " "); split(gd, g, " ");
        mf = (me != "") ? m[5] : 0; gf = (gd != "") ? g[5] : 0;
        ratio = (mf > 0 && gf > 0) ? sprintf("%.2fx", mf / gf) : "-";
        printf "%-16s | %9s %9s %7s | %8s %8s | %9s %9s\n", sc,
               (me != "") ? sprintf("%.0f", mf) : "-", (gd != "") ? sprintf("%.0f", gf) : "-",
               ratio,
               (me != "") ? sprintf("%.3f", m[4]) : "-", (gd != "") ? sprintf("%.3f", g[4]) : "-",
               (me != "") ? sprintf("%.3f", m[col]) : "-", (gd != "") ? sprintf("%.3f", g[col]) : "-";
    }'
}

header() {
    printf "%-16s | %9s %9s %7s | %8s %8s | %9s %9s\n" "senaryo" "MyEngine" "Godot" "kat" \
           "ME p50" "Gd p50" "ME $1" "Gd $1"
    printf "%-16s | %9s %9s %7s | %8s %8s | %9s %9s\n" "" "FPS ort" "FPS ort" "" "ms" "ms" "ms" "ms"
}

for backend in $BACKENDS; do
    echo
    echo "── $backend · render (sprite $COUNT) ─────────────────────────────────────────────"
    header "CPU"
    for sc in $SCENARIOS; do
        pair=$(run_pair "$backend" "$sc" "$COUNT")
        row "$sc" "${pair%%|*}" "${pair#*|}" 6
    done
    if [ -n "$PHYSICS" ]; then
        echo
        echo "── $backend · fizik ($PHYSICS_COUNT govde, kare basina bir 1/60 sn adim) ──────────────"
        header "fizik"
        for sc in $PHYSICS; do
            pair=$(run_pair "$backend" "$sc" "$PHYSICS_COUNT" --fixed-fps 60)
            row "$sc" "${pair%%|*}" "${pair#*|}" 7
        done
    fi
done
echo
echo "kat = MyEngine FPS / Godot FPS (1'den buyuk: MyEngine daha hizli)"
