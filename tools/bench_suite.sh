#!/usr/bin/env bash
# Kanıtlı render ölçümü: MyEngine 2D ↔ Godot 4 (ve isteğe bağlı MyEngine'in eski bir
# derlemesi), aynı makinede, aynı sahneler, aynı piksel boyutu.
#
#   ./tools/bench_suite.sh --out bench/results/2026-10-20            # Godot kıyası
#   ./tools/bench_suite.sh --out <dizin> --baseline <eski/MyEngineRenderBench>  # sürüm kıyası
#
# compare_godot.sh'tan farkı: her koşunun ham sonucu saklanır (raw.csv), ortam
# kaydedilir (env.txt), iki tarafın son kareleri piksel piksel karşılaştırılır
# (images.txt), sıra her turda değişir (A-B, B-A, ...), koşular arasında kısa
# bekleme vardır ve her koşudan önce/sonra termal durum yazılır. Rapor:
#   python3 tools/bench_report.py <dizin>
#
# Koşullar (betik denetler ve env.txt'ye yazar): prizde, düşük güç modu kapalı,
# Release derleme, ölçüm sırasında başka ağır süreç yok.
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."

BUILD="build/mac-release"
BACKEND="metal"
SCENARIOS="empty static glow lights scaled rotated multitex tilemap text hierarchy overdraw"
PHYSICS="physics_boxes physics_circles"
COUNT=10000
PHYSICS_COUNTS="1000 3000"   # 1000: iki çözücü de yığını tutar (eşit şart); 3000: zorlama
FRAMES=1200
REPS=5
PAUSE=2
OUT=""
BASELINE=""      # verilirse Godot yerine bu ölçüm aracıyla kıyaslanır
GODOT="${GODOT:-$HOME/Desktop/Godot.app/Contents/MacOS/Godot}"

while [ $# -gt 0 ]; do
    case "$1" in
        --out)        OUT="$2"; shift 2 ;;
        --build)      BUILD="$2"; shift 2 ;;
        --backend)    BACKEND="$2"; shift 2 ;;
        --scenarios)  SCENARIOS="$2"; shift 2 ;;
        --physics)    PHYSICS="$2"; shift 2 ;;
        --physics-counts) PHYSICS_COUNTS="$2"; shift 2 ;;
        --count)      COUNT="$2"; shift 2 ;;
        --reps)       REPS="$2"; shift 2 ;;
        --frames)     FRAMES="$2"; shift 2 ;;
        --pause)      PAUSE="$2"; shift 2 ;;
        --baseline)   BASELINE="$2"; shift 2 ;;
        --godot)      GODOT="$2"; shift 2 ;;
        *) echo "Bilinmeyen secenek: $1"; exit 2 ;;
    esac
done
[ -n "$OUT" ] || { echo "--out <dizin> gerekli"; exit 2; }
BENCH="$BUILD/MyEngineRenderBench"
[ -x "$BENCH" ] || { echo "Bulunamadi: $BENCH"; exit 1; }
if [ -n "$BASELINE" ]; then
    [ -x "$BASELINE" ] || { echo "Bulunamadi: $BASELINE"; exit 1; }
    B_NAME="MyEngine-eski"
else
    [ -x "$GODOT" ] || { echo "Godot bulunamadi: $GODOT"; exit 1; }
    B_NAME="Godot"
fi
mkdir -p "$OUT/shots"
OUT="$(cd "$OUT" && pwd)"   # Godot görüntüyü göreli yolla kendi dizinine yazardı

# ── Koşullar ─────────────────────────────────────────────────────────────────
power=$(pmset -g batt | awk 'NR==1')
lowpower=$(pmset -g | awk '/lowpowermode/ {print $2}')
case "$power" in *"AC Power"*) ;; *) echo "UYARI: prizde degil ($power) — sonuc yayinlanamaz"; exit 3 ;; esac
[ "${lowpower:-0}" = "0" ] || { echo "UYARI: dusuk guc modu acik"; exit 3; }
grep -q "CMAKE_BUILD_TYPE:STRING=Release" "$BUILD/CMakeCache.txt" || { echo "Release degil: $BUILD"; exit 3; }

{
    echo "tarih        : $(date '+%Y-%m-%d %H:%M:%S %Z')"
    echo "commit       : $(git rev-parse --short HEAD) ($(git log -1 --format=%s))"
    echo "calisma agaci: $(git status --porcelain | wc -l | tr -d ' ') degismis dosya"
    echo "model        : $(sysctl -n hw.model) · $(sysctl -n machdep.cpu.brand_string) · $(($(sysctl -n hw.memsize) / 1073741824)) GB"
    echo "cekirdek     : $(sysctl -n hw.perflevel0.physicalcpu 2>/dev/null) performans + $(sysctl -n hw.perflevel1.physicalcpu 2>/dev/null) verim"
    echo "isletim sist.: $(sw_vers -productName) $(sw_vers -productVersion) ($(sw_vers -buildVersion))"
    echo "ekran        : $(system_profiler SPDisplaysDataType 2>/dev/null | awk -F': ' '/Resolution|Refresh/ {printf "%s; ", $2}')"
    echo "guc          : $power; dusuk guc modu=$lowpower"
    echo "termal       : $(pmset -g therm | tr '\n' ' ')"
    echo "olcum araci  : $BENCH (Release, $(stat -f '%Sm' "$BENCH"))"
    if [ -n "$BASELINE" ]; then
        echo "karsilastirma: $BASELINE"
    else
        echo "karsilastirma: Godot $("$GODOT" --version 2>/dev/null | awk 'NR==1') ($GODOT)"
    fi
    echo "ayar         : arka uc $BACKEND, 1280x720 piksel pencere, VSync kapali, $FRAMES kare (+isinma), sprite $COUNT, govde $PHYSICS_COUNTS, $REPS tekrar, sira her turda degisir, kosular arasi ${PAUSE}s"
    echo "--- olcum oncesi en yogun surecler (CPU %) ---"
    ps -Ao pcpu,comm -r | awk 'NR<=8'
} > "$OUT/env.txt"
cat "$OUT/env.txt"

godot_args() {
    case "$1" in
        metal)  echo "--rendering-driver metal" ;;
        vulkan) echo "--rendering-driver vulkan" ;;
        opengl) echo "--rendering-method gl_compatibility --rendering-driver opengl3" ;;
    esac
}
[ -n "$BASELINE" ] || [ -d bench/godot/.godot ] || "$GODOT" --headless --path bench/godot --import >/dev/null 2>&1 || true

# run_a/run_b <senaryo> <sayı> [ek] [shot] → RESULT satırı
run_a() {
    local sc="$1" n="$2"
    "$BENCH" "$BACKEND" --window --only "$sc" --frames "$FRAMES" --count "$n" \
        2>"$OUT/last_err.txt" | grep '^RESULT' || true
}
# Son kare: pencere kipinde yüzey okunamaz (geri okuma yalnız eşitleme içindir);
# aynı sahne aynı 1280×720 hedefe, aynı kare sayısıyla ekran dışında çizilip yazılır.
shot_a() {
    local bench="$1" sc="$2" n="$3" dir="$4"
    "$bench" "$BACKEND" --only "$sc" --frames "$FRAMES" --count "$n" --shots "$dir" >/dev/null 2>&1 || true
}
run_b() {
    local sc="$1" n="$2" shots="${3:-}" extra="${4:-}"
    if [ -n "$BASELINE" ]; then
        "$BASELINE" "$BACKEND" --window --only "$sc" --frames "$FRAMES" --count "$n" \
            2>"$OUT/last_err.txt" | grep '^RESULT' || true
    else
        # shellcheck disable=SC2046,SC2086
        "$GODOT" --path bench/godot --disable-vsync $(godot_args "$BACKEND") $extra \
            -- --scenario="$sc" --frames="$FRAMES" --count="$n" ${shots:+--shot="$shots/$sc.png"} \
            2>"$OUT/last_err.txt" | grep '^RESULT' || true
    fi
}

# Çalıştırılacak işler: "senaryo" ya da fizikte "senaryo@sayı" (etiket).
ALL="$SCENARIOS"
for sc in $PHYSICS; do for n in $PHYSICS_COUNTS; do ALL="$ALL $sc@$n"; done; done
scen_of()  { echo "${1%@*}"; }
count_for() { case "$1" in *@*) echo "${1#*@}" ;; *) echo "$COUNT" ;; esac; }
extra_for() { case "$1" in *@*) echo "--fixed-fps 60" ;; *) echo "" ;; esac; }

# ── 1) Aynı görüntü: son kareler (fizik senaryoları rastgele değil ama çözücüler farklı: atlanır) ──
echo
echo "== Son karelerin karsilastirilmasi =="
mkdir -p "$OUT/shots/a" "$OUT/shots/b"
: > "$OUT/images.txt"
for sc in $SCENARIOS; do
    n=$(count_for "$sc")
    shot_a "$BENCH" "$sc" "$n" "$OUT/shots/a"
    if [ -n "$BASELINE" ]; then shot_a "$BASELINE" "$sc" "$n" "$OUT/shots/b"
    else run_b "$sc" "$n" "$OUT/shots/b" >/dev/null; fi
    if [ -f "$OUT/shots/a/$sc.png" ] && [ -f "$OUT/shots/b/$sc.png" ]; then
        res=$("$BENCH" compare "$OUT/shots/a/$sc.png" "$OUT/shots/b/$sc.png" 0 "$OUT/shots/diff_$sc.png" 2>&1 | tail -1 || true)
    else
        res="goruntu yok"
    fi
    printf "%-12s %s\n" "$sc" "$res" | tee -a "$OUT/images.txt"
    sleep "$PAUSE"
done
# Fizik: çözücüler farklı olduğu için görüntüler eşit olamaz; son kare yığının
# kapta kalıp kalmadığının kanıtı olarak saklanır (shots/a|b/<senaryo>@<sayı>.png).
for job in $ALL; do
    case "$job" in *@*) ;; *) continue ;; esac
    sc=$(scen_of "$job"); n=$(count_for "$job")
    shot_a "$BENCH" "$sc" "$n" "$OUT/shots/a/tmp" && mv "$OUT/shots/a/tmp/$sc.png" "$OUT/shots/a/$job.png" 2>/dev/null || true
    if [ -n "$BASELINE" ]; then
        shot_a "$BASELINE" "$sc" "$n" "$OUT/shots/b/tmp" && mv "$OUT/shots/b/tmp/$sc.png" "$OUT/shots/b/$job.png" 2>/dev/null || true
    else
        # shellcheck disable=SC2046
        "$GODOT" --path bench/godot --disable-vsync $(godot_args "$BACKEND") --fixed-fps 60 \
            -- --scenario="$sc" --frames="$FRAMES" --count="$n" --shot="$OUT/shots/b/$job.png" >/dev/null 2>&1 || true
    fi
    echo "fizik son kare: $job"
    sleep "$PAUSE"
done
rm -rf "$OUT/shots/a/tmp" "$OUT/shots/b/tmp"

# ── 2) Zamanlama: tur tur, sıra dönüşümlü ────────────────────────────────────
echo
echo "== Zamanlama ($REPS tur) =="
echo "zaman,tur,sira,motor,senaryo,kare_ort_ms,kare_p50_ms,fps,cpu_p50_ms,guncelleme_p50_ms,gpu_p50_ms,termal" > "$OUT/raw.csv"
record() {   # <tur> <sira> <motor> <etiket> <RESULT satırı>
    local label="$4" line="$5" therm
    therm=$( { pmset -g therm | grep -v '^Note' || true; } | tr '\n' ' ' | sed 's/,/;/g')
    [ -z "$therm" ] && therm="uyari yok"
    if [ -z "$line" ]; then
        echo "$(date +%H:%M:%S),$1,$2,$3,$label,,,,,,,$therm" >> "$OUT/raw.csv"
        echo "  [$3] SONUC YOK: $(tail -2 "$OUT/last_err.txt" | tr '\n' ' ')"
        return
    fi
    # RESULT sc avg p50 fps cpu upd [gpu]
    echo "$line" | awk -v t="$(date +%H:%M:%S)" -v r="$1" -v o="$2" -v m="$3" -v l="$label" -v th="$therm" '{
        gpu = (NF >= 8) ? $8 : "";
        printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n", t, r, o, m, l, $3, $4, $5, $6, $7, gpu, th }' >> "$OUT/raw.csv"
}
for rep in $(seq "$REPS"); do
    for job in $ALL; do
        sc=$(scen_of "$job"); n=$(count_for "$job"); extra=$(extra_for "$job")
        if [ $((rep % 2)) -eq 1 ]; then
            record "$rep" 1 MyEngine "$job" "$(run_a "$sc" "$n")"; sleep "$PAUSE"
            record "$rep" 2 "$B_NAME" "$job" "$(run_b "$sc" "$n" "" "$extra")"; sleep "$PAUSE"
        else
            record "$rep" 1 "$B_NAME" "$job" "$(run_b "$sc" "$n" "" "$extra")"; sleep "$PAUSE"
            record "$rep" 2 MyEngine "$job" "$(run_a "$sc" "$n")"; sleep "$PAUSE"
        fi
    done
    echo "  tur $rep bitti ($(date +%H:%M:%S))"
done
{
    echo "--- olcum sonrasi ---"
    echo "bitis : $(date '+%Y-%m-%d %H:%M:%S')"
    echo "guc   : $(pmset -g batt | awk 'NR==1')"
    echo "termal: $(pmset -g therm | tr '\n' ' ')"
} >> "$OUT/env.txt"
rm -f "$OUT/last_err.txt"
echo
echo "Ham veri: $OUT/raw.csv · rapor: python3 tools/bench_report.py $OUT"
