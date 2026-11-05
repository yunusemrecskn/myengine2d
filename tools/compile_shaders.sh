#!/usr/bin/env bash
# Generate checked-in SPIR-V headers. No shader compiler is needed by users
# building the engine; run this tool after changing built-in shader sources.
set -euo pipefail
cd "$(dirname "$0")/.."
DIR=Engine/RHI/shaders
command -v glslc >/dev/null || { echo "glslc bulunamadi (brew install shaderc)"; exit 1; }
compile_shader() {
    local source="$1" stage="$2" symbol="$3" output="$4" tmp
    shift 4
    tmp=$(mktemp)
    glslc -O -fshader-stage="$stage" "$@" "$DIR/$source" -o "$tmp"
    {
        echo "// OTOMATIK URETILDI — elle duzenlemeyin."
        echo "// Kaynak: RHI/shaders/$source"
        echo "// Yeniden uretmek icin: ./tools/compile_shaders.sh"
        echo "#pragma once"
        echo "#include <cstdint>"
        echo ""
        echo "static const uint32_t k${symbol}SPIRV[] = {"
        od -An -tx4 -v "$tmp" | awk 'BEGIN{n=0} {for(i=1;i<=NF;i++){
            if(n%8==0) printf "\n    "; printf "0x%s,",$i; n++ }} END{print ""}'
        echo "};"
    } > "$DIR/$output"
    echo "uretildi: $DIR/$output ($(wc -c < "$tmp") bayt SPIR-V)"
    rm -f "$tmp"
}
compile_shader batch.vert vert BatchVert batch_vert.spv.h
compile_shader batch.vert vert SpriteVert sprite_vert.spv.h -DMYENGINE_SPRITE_STREAMS=1
compile_shader batch.frag frag BatchFrag batch_frag.spv.h
compile_shader batch.frag frag BatchHalfFrag batch_half_frag.spv.h -DMYENGINE_HALF_UNLIT=1
compile_shader mesh.vert vert MeshVert mesh_vert.spv.h
compile_shader post.vert vert PostVert post_vert.spv.h
compile_shader post.frag frag PostFrag post_frag.spv.h
compile_shader cull.comp comp CullComp cull_comp.spv.h
compile_shader bloom.comp comp BloomComp bloom_comp.spv.h
compile_shader batch.frag frag IndexedFrag indexed_frag.spv.h -DMYENGINE_INDEXED_TEXTURES=1
compile_shader batch.frag frag IndexedHalfFrag indexed_half_frag.spv.h -DMYENGINE_INDEXED_TEXTURES=1 -DMYENGINE_HALF_UNLIT=1

compile_shader batch.vert vert BatchIoVert batch_io_vert.spv.h -DMYENGINE_HALF_IO=1
compile_shader batch.vert vert SpriteIoVert sprite_io_vert.spv.h -DMYENGINE_HALF_IO=1 -DMYENGINE_SPRITE_STREAMS=1
compile_shader mesh.vert vert MeshIoVert mesh_io_vert.spv.h -DMYENGINE_HALF_IO=1
compile_shader batch.frag frag BatchIoFrag batch_io_frag.spv.h -DMYENGINE_HALF_IO=1
compile_shader batch.frag frag BatchIoHalfFrag batch_io_half_frag.spv.h -DMYENGINE_HALF_IO=1 -DMYENGINE_HALF_UNLIT=1
compile_shader batch.frag frag IndexedIoFrag indexed_io_frag.spv.h -DMYENGINE_HALF_IO=1 -DMYENGINE_INDEXED_TEXTURES=1
compile_shader batch.frag frag IndexedIoHalfFrag indexed_io_half_frag.spv.h -DMYENGINE_HALF_IO=1 -DMYENGINE_INDEXED_TEXTURES=1 -DMYENGINE_HALF_UNLIT=1

compile_shader batch.vert vert SpritePullVert sprite_pull_vert.spv.h -DMYENGINE_SPRITE_STREAMS=1 -DMYENGINE_PULL_SPRITES=1
compile_shader batch.vert vert SpritePullIoVert sprite_pull_io_vert.spv.h -DMYENGINE_SPRITE_STREAMS=1 -DMYENGINE_PULL_SPRITES=1 -DMYENGINE_HALF_IO=1

# Optional ordinary-sprite color IO experiments. FP32 arithmetic is retained.
compile_shader batch.vert vert SpriteFlatVert sprite_flat_vert.spv.h -DMYENGINE_SPRITE_STREAMS=1 -DMYENGINE_FLAT_SPRITE_COLOR=1
compile_shader batch.frag frag SpriteFlatFrag sprite_flat_frag.spv.h -DMYENGINE_FLAT_SPRITE_COLOR=1
compile_shader batch.vert vert SpritePackedVert sprite_packed_vert.spv.h -DMYENGINE_SPRITE_STREAMS=1 -DMYENGINE_PACKED_SPRITE_COLOR=1
compile_shader batch.frag frag SpritePackedFrag sprite_packed_frag.spv.h -DMYENGINE_PACKED_SPRITE_COLOR=1
compile_shader batch.vert vert SpritePullFlatVert sprite_pull_flat_vert.spv.h -DMYENGINE_SPRITE_STREAMS=1 -DMYENGINE_PULL_SPRITES=1 -DMYENGINE_FLAT_SPRITE_COLOR=1
compile_shader batch.vert vert SpritePullPackedVert sprite_pull_packed_vert.spv.h -DMYENGINE_SPRITE_STREAMS=1 -DMYENGINE_PULL_SPRITES=1 -DMYENGINE_PACKED_SPRITE_COLOR=1
compile_shader solid_sprite.vert vert SolidSpriteVert solid_sprite_vert.spv.h
compile_shader solid_sprite.frag frag SolidSpriteFrag solid_sprite_frag.spv.h
