#!/bin/zsh
# ══════════════════════════════════════════════════════════════════════════════
#  Dağıtım bağımlılıkları (macOS): SDL2, Box2D, GLM, GLEW, glslang, SPIRV-Cross
#
#  Hepsi sabit sürümle kaynaktan, STATİK ve EVRENSEL (arm64 + x86_64) olarak,
#  macOS 12.0 hedefiyle derlenip build/deps-mac/prefix altına kurulur. Böylece
#  dağıtılan MyEngine.app ve dışa aktarılan oyunlar Homebrew'a ya da başka bir
#  kütüphaneye ihtiyaç duymaz; yalnız macOS'un kendi framework'lerini kullanır.
#
#  Kullanım:  ./tools/build_deps_mac.sh          (bir kez; sonra atlanır)
#             FORCE=1 ./tools/build_deps_mac.sh   (yeniden derle)
# ══════════════════════════════════════════════════════════════════════════════
set -euo pipefail

ROOT="${0:A:h:h}"
OUT="$ROOT/build/deps-mac"
PREFIX="$OUT/prefix"
SRC="$OUT/src"
DEPLOY="${MYENGINE_MACOS_TARGET:-12.0}"
ARCHS="${MYENGINE_MACOS_ARCHS:-arm64;x86_64}"
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"

SDL2_VERSION=2.32.10
BOX2D_VERSION=3.1.1
GLM_VERSION=1.0.1
GLSLANG_VERSION=16.0.0
SPIRV_CROSS_TAG=vulkan-sdk-1.4.350.1
GLEW_VERSION=2.3.1      # OpenGL arka ucu (Metal'in yanında seçilebilir)

STAMP="$PREFIX/.versions"
WANT="rev=3 sdl2=$SDL2_VERSION box2d=$BOX2D_VERSION glm=$GLM_VERSION glew=$GLEW_VERSION glslang=$GLSLANG_VERSION spirv-cross=$SPIRV_CROSS_TAG target=$DEPLOY archs=$ARCHS"
if [[ -z "${FORCE:-}" && -f "$STAMP" && "$(cat "$STAMP")" == "$WANT" ]]; then
    print "Bağımlılıklar hazır: $PREFIX"
    exit 0
fi

rm -rf "$PREFIX"
mkdir -p "$SRC" "$PREFIX"

fetch() {   # ad url → $SRC/ad (açılmış kaynak)
    local name=$1 url=$2
    local archive="$SRC/$name.tar.gz"
    if [[ ! -d "$SRC/$name" ]]; then
        print "İndiriliyor: $name"
        curl -fsSL --retry 3 -o "$archive" "$url"
        mkdir -p "$SRC/$name"
        tar -xzf "$archive" -C "$SRC/$name" --strip-components 1
    fi
}

build() {   # ad [cmake seçenekleri...]
    local name=$1; shift
    print "Derleniyor: $name"
    rm -rf "$OUT/build-$name"
    cmake -S "$SRC/$name" -B "$OUT/build-$name" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES="$ARCHS" \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="$DEPLOY" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_PREFIX_PATH="$PREFIX" \
        -DCMAKE_IGNORE_PREFIX_PATH="/opt/homebrew;/usr/local" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DBUILD_SHARED_LIBS=OFF \
        "$@" > "$OUT/build-$name.log" 2>&1 || { tail -30 "$OUT/build-$name.log"; exit 1; }
    cmake --build "$OUT/build-$name" --parallel >> "$OUT/build-$name.log" 2>&1 \
        || { tail -30 "$OUT/build-$name.log"; exit 1; }
    cmake --install "$OUT/build-$name" >> "$OUT/build-$name.log" 2>&1 \
        || { tail -30 "$OUT/build-$name.log"; exit 1; }
}

fetch SDL2 "https://github.com/libsdl-org/SDL/releases/download/release-$SDL2_VERSION/SDL2-$SDL2_VERSION.tar.gz"
fetch box2d "https://github.com/erincatto/box2d/archive/refs/tags/v$BOX2D_VERSION.tar.gz"
fetch glm "https://github.com/g-truc/glm/archive/refs/tags/$GLM_VERSION.tar.gz"
fetch glslang "https://github.com/KhronosGroup/glslang/archive/refs/tags/$GLSLANG_VERSION.tar.gz"
fetch spirv-cross "https://github.com/KhronosGroup/SPIRV-Cross/archive/refs/tags/$SPIRV_CROSS_TAG.tar.gz"
fetch glew "https://github.com/nigels-com/glew/releases/download/glew-$GLEW_VERSION/glew-$GLEW_VERSION.tgz"

build SDL2 -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_TESTS=OFF
# box2d_EXPORTS: statik derlemede de API görünür kalsın (Box2D aksi halde
# sembolleri gizler; script'ler motorun kullanmadığı fonksiyonları çağırabilir).
build box2d -DBOX2D_SAMPLES=OFF -DBOX2D_BENCHMARKS=OFF -DBOX2D_DOCS=OFF -DBOX2D_UNIT_TESTS=OFF \
    -DCMAKE_C_FLAGS=-Dbox2d_EXPORTS
build glm -DGLM_BUILD_TESTS=OFF -DGLM_BUILD_INSTALL=ON -DGLM_BUILD_LIBRARY=OFF
# GLEW'in CMake projesi build/cmake altındadır; yalnız statik kütüphane.
build_glew() {
    print "Derleniyor: glew"
    rm -rf "$OUT/build-glew"
    cmake -S "$SRC/glew/build/cmake" -B "$OUT/build-glew" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES="$ARCHS" \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="$DEPLOY" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DBUILD_UTILS=OFF -DBUILD_SHARED_LIBS=OFF -DGLEW_X11=OFF -DGLEW_EGL=OFF \
        > "$OUT/build-glew.log" 2>&1 || { tail -30 "$OUT/build-glew.log"; exit 1; }
    cmake --build "$OUT/build-glew" --target glew_s --parallel >> "$OUT/build-glew.log" 2>&1 \
        || { tail -30 "$OUT/build-glew.log"; exit 1; }
    mkdir -p "$PREFIX/lib" "$PREFIX/include/GL"
    cp "$OUT"/build-glew/lib/libGLEW*.a "$PREFIX/lib/libGLEW.a"
    cp "$SRC"/glew/include/GL/*.h "$PREFIX/include/GL/"
}
build_glew
build glslang -DENABLE_OPT=OFF -DGLSLANG_TESTS=OFF -DENABLE_GLSLANG_BINARIES=OFF \
    -DENABLE_HLSL=OFF -DBUILD_EXTERNAL=OFF -DGLSLANG_ENABLE_INSTALL=ON
build spirv-cross -DSPIRV_CROSS_CLI=OFF -DSPIRV_CROSS_ENABLE_TESTS=OFF \
    -DSPIRV_CROSS_ENABLE_HLSL=OFF -DSPIRV_CROSS_ENABLE_CPP=OFF -DSPIRV_CROSS_ENABLE_REFLECT=OFF \
    -DSPIRV_CROSS_ENABLE_C_API=OFF -DSPIRV_CROSS_ENABLE_UTIL=OFF -DSPIRV_CROSS_SHARED=OFF \
    -DSPIRV_CROSS_STATIC=ON

print -r -- "$WANT" > "$STAMP"
print "Bağımlılıklar kuruldu: $PREFIX"
