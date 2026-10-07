// Windows test süreçleri: bir hata pencere açıp beklemez, süreç hemen çıkar.
// Debug CRT'nin abort()/assert iletişim kutuları ve "program çalışmayı
// durdurdu" penceresi ctest'i zaman aşımına kadar bekletirdi; iletiler
// stderr'e yazılır, yakalanmamış istisna metniyle birlikte raporlanır.
#if defined(_WIN32)
#include <windows.h>
#include <crtdbg.h>
#include <cstdio>
#include <cstdlib>
#include <exception>

namespace {

struct NoErrorDialogs {
    NoErrorDialogs() {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
        const int reportTypes[] = { _CRT_WARN, _CRT_ERROR, _CRT_ASSERT };
        for (const int type : reportTypes) {
            _CrtSetReportMode(type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
            _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
            (void)type;   // Release'te yukarıdaki makrolar boştur
        }
        std::set_terminate([] {
            if (const std::exception_ptr error = std::current_exception()) {
                try {
                    std::rethrow_exception(error);
                } catch (const std::exception& e) {
                    std::fprintf(stderr, "yakalanmamış istisna: %s\n", e.what());
                } catch (...) {
                    std::fprintf(stderr, "yakalanmamış istisna\n");
                }
            }
            std::fflush(stdout);
            std::fflush(stderr);
            std::_Exit(3);
        });
    }
};

const NoErrorDialogs g_noErrorDialogs;

} // namespace
#endif
