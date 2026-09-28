#!/bin/zsh

# Finder'dan çift tıklayarak MyEngine 2D editörünü derleyip başlatır.
# Terminal'den seçenek vermek de mümkündür:
#   MYENGINE_RHI=opengl ./MyEngine.command
#   MYENGINE_VSYNC=0 ./MyEngine.command
#   MYENGINE_PRESET=mac-release ./MyEngine.command

set -u

PROJECT_DIR="${0:A:h}"
PRESET="${MYENGINE_PRESET:-mac-debug}"
export PATH="/opt/homebrew/bin:/usr/local/bin:${PATH}"

fail() {
    print ""
    print -u2 "MyEngine başlatılamadı: $1"
    print -u2 "Ayrıntı için yukarıdaki CMake çıktısına bakın."
    read "?Bu pencereyi kapatmak için Enter'a basın..."
    exit 1
}

cd "$PROJECT_DIR" || fail "Proje klasörüne girilemedi."
command -v cmake >/dev/null 2>&1 || \
    fail "CMake bulunamadı. Önce Terminal'de: brew install cmake ninja"

case "$PRESET" in
    mac-debug|mac-release) ;;
    *) fail "macOS için MYENGINE_PRESET mac-debug veya mac-release olmalı." ;;
esac

print "MyEngine 2D hazırlanıyor ($PRESET)..."
cmake --preset "$PRESET" || fail "CMake yapılandırması başarısız."
cmake --build --preset "$PRESET" --parallel || fail "Derleme başarısız."

ENGINE_BIN="$PROJECT_DIR/build/$PRESET/MyEngine.app/Contents/MacOS/MyEngine"
[[ -x "$ENGINE_BIN" ]] || fail "Derlenen uygulama bulunamadı: $ENGINE_BIN"

LOG_FILE="$PROJECT_DIR/build/$PRESET/MyEngine.log"

# Motor Terminal'den BAĞIMSIZ başlatılır: nohup SIGHUP'ı yok sayar, disown
# işi kabuğun iş tablosundan düşürür. Böylece bu pencereyi kapatmak (veya
# Terminal'den çıkmak) çalışan editörü kapatmaz.
: > "$LOG_FILE"
nohup "$ENGINE_BIN" >>"$LOG_FILE" 2>&1 &
ENGINE_PID=$!
disown %% 2>/dev/null

# Açılışta hemen çöken bir yapıda kullanıcı boş bir pencereyle kalmasın.
sleep 2
if ! kill -0 "$ENGINE_PID" 2>/dev/null; then
    print ""
    print -u2 "MyEngine açılır açılmaz kapandı. Günlüğün son satırları:"
    print -u2 ""
    tail -n 25 "$LOG_FILE" >&2
    read "?Bu pencereyi kapatmak için Enter'a basın..."
    exit 1
fi

print ""
print "MyEngine 2D açıldı (bağımsız çalışıyor, PID $ENGINE_PID)."
print "Loglar: $LOG_FILE"
print "Bu pencereyi kapatabilirsiniz; motor açık kalır."
print ""
