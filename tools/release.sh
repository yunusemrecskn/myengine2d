#!/bin/zsh
# ══════════════════════════════════════════════════════════════════════════════
#  Yeni sürüm yayınlama: GitHub Release v<sürüm> + kurulum dosyaları
#
#    dist/MyEngine2D-<sürüm>-macOS.dmg              (tools/package_mac.sh)
#    dist/MyEngine2D-<sürüm>-Windows-x64-Setup.exe  (Windows paketi iş akışı)
#    dist/MyEngine2D-<sürüm>-Windows-x64.zip        (Windows paketi iş akışı)
#
#  Editörlerin güncelleme denetimi (Editor/UpdateChecker) bu deponun
#  "releases/latest" adresine bakar: yayınlanan sürüm, eski sürümü kullananlara
#  GÜNCELLEME düğmesi olarak görünür. Depo gizliyse GitHub bu adresi yalnız
#  oturum açmış kişilere verir; kullanıcılar bildirimi göremez (README >
#  Güncelleme ve veri güvenliği).
#
#  Adımlar: sürüm CMakeLists.txt'ten okunur; HEAD gönderilmiş olmalıdır.
#  Windows dosyaları, HEAD için başarıyla biten "Windows paketi" çalıştırmasından
#  indirilir (yoksa: gh workflow run windows.yml, bitince bu betiği yeniden
#  çalıştırın). dmg yoksa ya da eskiyse package_mac.sh çalıştırılır.
#
#    ./tools/release.sh            taslak sürüm oluşturur (yalnız siz görürsünüz)
#    ./tools/release.sh --publish  doğrudan yayınlar
#  Notlar CHANGELOG_v3.md'deki "# v<ana.alt>" bölümünden alınır.
# ══════════════════════════════════════════════════════════════════════════════
set -euo pipefail

ROOT="${0:A:h:h}"
cd "$ROOT"
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"

PUBLISH=0
[[ "${1:-}" == "--publish" ]] && PUBLISH=1

VERSION=$(sed -n 's/^project(MyEngine2D VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
TAG="v$VERSION"
DMG="dist/MyEngine2D-$VERSION-macOS.dmg"
SETUP="dist/MyEngine2D-$VERSION-Windows-x64-Setup.exe"
ZIP="dist/MyEngine2D-$VERSION-Windows-x64.zip"

step() { print -P "%F{cyan}==>%f $1"; }
fail() { print -P "%F{red}$1%f"; exit 1; }

step "Sürüm $VERSION ($TAG)"
[[ -z "$(git status --porcelain)" ]] || fail "Kaydedilmemiş değişiklikler var; önce commit edin."
git fetch -q origin
HEAD_SHA=$(git rev-parse HEAD)
[[ "$HEAD_SHA" == "$(git rev-parse '@{u}')" ]] || fail "HEAD gönderilmemiş (git push)."
if gh release view "$TAG" > /dev/null 2>&1; then
    fail "$TAG sürümü zaten var. Yeni sürüm için CMakeLists.txt'teki project(... VERSION) değerini artırın."
fi

step "Windows kurulum dosyaları"
RUN_ID=$(gh run list --workflow windows.yml --status success --limit 20 \
    --json databaseId,headSha --jq "map(select(.headSha == \"$HEAD_SHA\")) | .[0].databaseId // empty")
[[ -n "$RUN_ID" ]] || fail "Bu commit için başarılı Windows paketi yok. Başlatın: gh workflow run windows.yml"
rm -rf dist/windows-artifacts
gh run download "$RUN_ID" -D dist/windows-artifacts
mkdir -p dist
cp dist/windows-artifacts/*/MyEngine2D-$VERSION-Windows-x64-Setup.exe "$SETUP"
cp dist/windows-artifacts/*/MyEngine2D-$VERSION-Windows-x64.zip "$ZIP"
rm -rf dist/windows-artifacts

step "macOS disk görüntüsü"
if [[ ! -f "$DMG" || -n "$(git log -1 --format=%H --since="$(stat -f %Sm -t %Y-%m-%dT%H:%M:%S "$DMG")")" ]]; then
    ./tools/package_mac.sh
fi

step "Sürüm notları"
NOTES=$(mktemp)
MAJOR_MINOR=${VERSION%.*}
awk -v hdr="# v$MAJOR_MINOR " 'index($0, hdr) == 1 { on = 1; next } on && /^# v/ { exit } on' \
    CHANGELOG_v3.md > "$NOTES"
cat >> "$NOTES" <<EOF

---
**Kurulum:** macOS için \`.dmg\` (MyEngine'i Uygulamalar'a sürükleyin), Windows için \`Setup.exe\`.
Kurulumsuz Windows kullanımı için \`.zip\`. Güncellemek için yeni sürümü aynı şekilde kurun;
projeleriniz ve ayarlarınız korunur.
EOF

step "GitHub sürümü"
FLAGS=(--draft)
(( PUBLISH )) && FLAGS=()
gh release create "$TAG" --target "$HEAD_SHA" --title "MyEngine 2D $VERSION" \
    --notes-file "$NOTES" "${FLAGS[@]}" "$DMG" "$SETUP" "$ZIP"
rm -f "$NOTES"
if (( PUBLISH )); then
    print "Yayınlandı: $TAG"
else
    print "Taslak oluşturuldu: $TAG (GitHub > Releases'ten gözden geçirip yayınlayın)"
fi
