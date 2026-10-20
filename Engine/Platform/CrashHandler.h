#pragma once
#include <filesystem>
#include <string>

// ══════════════════════════════════════════════════════════════════════════════
//  CrashHandler — çökme raporu (C5.5)
//
//  Bellek hatası, abort, sıfıra bölme ya da yakalanmamış istisnada yığın izini
//  stderr'e ve (verildiyse) rapor dosyasına yazar; dialog açıksa oyuncuya
//  "beklenmedik şekilde kapandı" penceresi gösterir ve süreç kapanır.
//
//  macOS/Linux: sinyaller (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT) ayrı bir
//  sinyal yığınında yakalanır (yığın taşması da raporlanır); iz backtrace ile.
//  Windows: yakalanmamış istisna süzgeci; iz StackWalk64 + dbghelp sembolleri.
//  Sanitizer'lı derlemede kurulmaz (ASan kendi raporunu yazar).
// ══════════════════════════════════════════════════════════════════════════════
namespace CrashHandler {

// appName rapor başlığında görünür. reportFile boşsa yalnız stderr.
void install(const std::string& appName, const std::filesystem::path& reportFile = {}, bool dialog = false);
bool installed();

} // namespace CrashHandler
