#!/bin/zsh
# ══════════════════════════════════════════════════════════════════════════════
#  Geliştirme kurulumu: güncel kaynaktan Release derler ve
#  /Applications/MyEngine.app olarak kurar. Launchpad, Spotlight ve Dock'taki
#  MyEngine böylece hep bu kaynak ağacının son halini açar.
#
#  Dağıtım paketi değildir: kurulan uygulama şablonları ve script başlıklarını
#  bu kaynak ağacından okur. Başka bir bilgisayar için tools/package_mac.sh.
#
#  Kullanım:  ./tools/install_mac.sh
#  Önceki kurulum bu betikten geldiyse yerine yazılır. Başka bir kurulum
#  (ör. eski bir .dmg'den) silinmez, Çöp Sepeti'ne taşınır. Editör açıksa
#  hiçbir şeye dokunmaz.
# ══════════════════════════════════════════════════════════════════════════════
set -euo pipefail

ROOT="${0:A:h:h}"
cd "$ROOT"
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"

DEST="${MYENGINE_INSTALL_DIR:-/Applications}/MyEngine.app"
BUILT="$ROOT/build/mac-release/MyEngine.app"
LOG="$ROOT/build/mac-release/install.log"
MARK="Contents/Resources/dev_install.txt"   # bu betiğin kurduğunu gösterir

step() { print -P "%F{cyan}==>%f $1"; }
version() { defaults read "$1/Contents/Info.plist" CFBundleShortVersionString 2>/dev/null || print "?"; }

# Çalışan uygulamanın altından dosyaları çekmemek için.
if pgrep -qf "$DEST/Contents/MacOS/MyEngine"; then
    print -u2 "MyEngine açık; kapatıp yeniden çalıştırın."
    exit 1
fi

step "Derleme (mac-release)"
cmake --preset mac-release > /dev/null
mkdir -p "${LOG:h}"
cmake --build --preset mac-release --parallel > "$LOG" 2>&1 \
    || { tail -30 "$LOG"; print -u2 "Derleme başarısız (ayrıntı: $LOG)"; exit 1; }

step "Kuruluyor: $DEST"
if [[ -e "$DEST" ]]; then
    if [[ -f "$DEST/$MARK" ]]; then
        rm -rf "$DEST"
    else
        TRASH="$HOME/.Trash/MyEngine $(version "$DEST").app"
        [[ -e "$TRASH" ]] && TRASH="${TRASH:r} $(date +%H%M%S).app"
        mv "$DEST" "$TRASH"
        print "    önceki kurulum Çöp Sepeti'ne taşındı: ${TRASH:t}"
    fi
fi
ditto "$BUILT" "$DEST"

COMMIT=$(git rev-parse --short HEAD 2>/dev/null || print "?")
[[ -n "$(git status --porcelain 2>/dev/null)" ]] && COMMIT+=" + kaydedilmemiş değişiklikler"
print -l "kaynak: $ROOT" "commit: $COMMIT" "kurulum: $(date '+%Y-%m-%d %H:%M')" > "$DEST/$MARK"

# Finder ve Launchpad yeni sürümü hemen tanısın.
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister \
    -f "$DEST" 2>/dev/null || true

step "Hazır: MyEngine $(version "$DEST") ($COMMIT)"
