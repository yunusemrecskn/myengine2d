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

# batch.* → kBatch{Vert,Frag}SPIRV, post.* → kPost{Vert,Frag}SPIRV,
# mesh.vert → kMeshVertSPIRV (fragment aşaması batch.frag)
for shader in batch post mesh; do
for stage in vert frag; do
    [ -f "$DIR/$shader.$stage" ] || continue
    case "$stage" in
        vert) name=Vert ;;
        frag) name=Frag ;;
    esac
    case "$shader" in
        batch) prefix=Batch ;;
        post)  prefix=Post ;;
        mesh)  prefix=Mesh ;;
    esac
    tmp=$(mktemp)
    glslc -O -fshader-stage="$stage" "$DIR/$shader.$stage" -o "$tmp"
    {
        echo "// OTOMATIK URETILDI — elle duzenlemeyin."
        echo "// Kaynak: Renderer/RHI/shaders/$shader.$stage"
        echo "// Yeniden uretmek icin: ./tools/compile_shaders.sh"
        echo "#pragma once"
        echo "#include <cstdint>"
        echo ""
        echo "static const uint32_t k${prefix}${name}SPIRV[] = {"
        # Satir sonlarini DEGER sinirinda ver; fold kullanmak hex sabitlerini
        # ortadan bolerdi.
        od -An -tx4 -v "$tmp" \
            | awk 'BEGIN{n=0} {for(i=1;i<=NF;i++){
                     if(n%8==0) printf "\n    ";
                     printf "0x%s,", $i; n++ }} END{print ""}'

        echo "};"
    } > "$DIR/${shader}_$stage.spv.h"
    echo "uretildi: $DIR/${shader}_$stage.spv.h ($(wc -c < "$tmp") bayt SPIR-V)"
    rm -f "$tmp"
done
done
