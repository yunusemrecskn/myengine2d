#!/bin/bash
# ASan + UBSan ile bütün testler ve fuzz hedefleri (C5.1).
#
#   tools/sanitize.sh            # derle + ctest + her fuzz hedefi 30 sn
#   tools/sanitize.sh 120        # fuzz süresi (sn)
#
# Bellek hatası (taşma, serbest bırakılmış belleğe erişim, yığın taşması) ya da
# tanımsız davranış (işaretli taşma, hizasız erişim, geçersiz enum/bool...)
# bulunduğunda test o satırda durur ve yığın izini yazar. Derleme klasörü:
# build/mac-asan (yaklaşık 2 GB; işiniz bitince silebilirsiniz).
set -euo pipefail
cd "$(dirname "$0")/.."
SECONDS_PER_TARGET="${1:-30}"

cmake --preset mac-asan
cmake --build --preset mac-asan
ctest --preset mac-asan

export ASAN_OPTIONS="detect_leaks=0:abort_on_error=1:strict_string_checks=1:detect_stack_use_after_return=1"
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"
B=build/mac-asan
"$B/MyEngineFuzz_scene" --seconds "$SECONDS_PER_TARGET" tests/golden templates/sonfener/prefabs templates/sonfener/Level1.json
"$B/MyEngineFuzz_pak" --seconds "$SECONDS_PER_TARGET"
"$B/MyEngineFuzz_project" --seconds "$SECONDS_PER_TARGET" templates/sonfener/project.json templates/empty/project.json
echo "Sanitizer koşusu temiz."
