# Embed built libraries into the runtime so installed apps need no build paths.
file(WRITE "${OUTPUT}" "// Generated Metal libraries. Do not edit.\n#pragma once\n")
foreach(VARIANT IN ITEMS batch ordinary indexed cull bloom)
    file(READ "${LIBRARY_DIR}/${VARIANT}.metallib" HEXDATA HEX)
    string(REGEX REPLACE "(..)" "0x\\1," BYTES "${HEXDATA}")
    file(APPEND "${OUTPUT}" "static const unsigned char kMetalLibrary_${VARIANT}[] = {${BYTES}};\n")
endforeach()
