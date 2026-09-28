#!/usr/bin/env bash
# Vulkan shader'larini SPIR-V'ye derleyip C basligi olarak gomer.
# Derleme sirasinda CALISTIRILMAZ: uretilen basliklar kaynak agacinda tutulur,
# boylece glslc kurulu olmayan makinelerde de motor derlenir.
#
#   ./tools/compile_shaders.sh
set -euo pipefail
cd "$(dirname "$0")/.."
DIR=Renderer/RHI/shaders

command -v glslc >/dev/null || { echo "glslc bulunamadi (brew install shaderc)"; exit 1; }

for stage in vert frag; do
    case "$stage" in
        vert) name=Vert ;;
        frag) name=Frag ;;
    esac
    glslc -O -fshader-stage="$stage" "$DIR/batch.$stage" -o "/tmp/batch_$stage.spv"
    {
        echo "// OTOMATIK URETILDI — elle duzenlemeyin."
        echo "// Kaynak: Renderer/RHI/shaders/batch.$stage"
        echo "// Yeniden uretmek icin: ./tools/compile_shaders.sh"
        echo "#pragma once"
        echo "#include <cstdint>"
        echo ""
        echo "static const uint32_t kBatch${name}SPIRV[] = {"
        # Satir sonlarini DEGER sinirinda ver; fold kullanmak hex sabitlerini
        # ortadan bolerdi.
        od -An -tx4 -v "/tmp/batch_$stage.spv" \
            | awk 'BEGIN{n=0} {for(i=1;i<=NF;i++){
                     if(n%8==0) printf "\n    ";
                     printf "0x%s,", $i; n++ }} END{print ""}'

        echo "};"
    } > "$DIR/batch_$stage.spv.h"
    echo "uretildi: $DIR/batch_$stage.spv.h ($(wc -c < "/tmp/batch_$stage.spv") bayt SPIR-V)"
done
