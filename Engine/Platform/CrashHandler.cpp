#include "Platform/CrashHandler.h"
#include <SDL2/SDL_messagebox.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>

#if defined(_WIN32)
#include <windows.h>
#include <dbghelp.h>
#include <csignal>
#pragma comment(lib, "dbghelp.lib")
#else
#include <csignal>
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>
#endif

#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(undefined_behavior_sanitizer) || __has_feature(thread_sanitizer)
#define MYENGINE_SANITIZED 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#define MYENGINE_SANITIZED 1
#endif

namespace CrashHandler {
namespace {

// Çökme anında bellek ayırmamak için her şey önceden sabit tamponlarda.
char s_app[128] = "MyEngine";
char s_reportPath[1024] = "";
#if defined(_WIN32)
wchar_t s_reportPathW[1024] = L"";
LPTOP_LEVEL_EXCEPTION_FILTER s_previousFilter = nullptr;   // CRT'nin süzgeci
#endif
bool s_dialog = false;
bool s_installed = false;
std::atomic<bool> s_crashing{ false };

// ── Sinyal güvenli yazım yardımcıları ───────────────────────────────────────
struct Out {
#if defined(_WIN32)
    HANDLE file = INVALID_HANDLE_VALUE;
    void raw(const char* text, size_t n) {
        DWORD written = 0;
        if (HANDLE err = GetStdHandle(STD_ERROR_HANDLE); err && err != INVALID_HANDLE_VALUE)
            WriteFile(err, text, static_cast<DWORD>(n), &written, nullptr);
        if (file != INVALID_HANDLE_VALUE) WriteFile(file, text, static_cast<DWORD>(n), &written, nullptr);
    }
#else
    int file = -1;
    void raw(const char* text, size_t n) {
        (void)!::write(STDERR_FILENO, text, n);
        if (file >= 0) (void)!::write(file, text, n);
    }
#endif
    void str(const char* text) { raw(text, std::strlen(text)); }
    void hex(unsigned long long value) {
        char buf[19] = "0x";
        char digits[16];
        int n = 0;
        do { digits[n++] = "0123456789abcdef"[value & 0xf]; value >>= 4; } while (value && n < 16);
        for (int i = 0; i < n; ++i) buf[2 + i] = digits[n - 1 - i];
        raw(buf, static_cast<size_t>(2 + n));
    }
    void dec(long long value) {
        char buf[24];
        int n = 0;
        const bool negative = value < 0;
        unsigned long long v = negative ? 0ull - static_cast<unsigned long long>(value) : static_cast<unsigned long long>(value);
        do { buf[n++] = static_cast<char>('0' + v % 10); v /= 10; } while (v && n < 22);
        if (negative) buf[n++] = '-';
        for (int i = 0; i < n / 2; ++i) { const char t = buf[i]; buf[i] = buf[n - 1 - i]; buf[n - 1 - i] = t; }
        raw(buf, static_cast<size_t>(n));
    }
};

Out openOut() {
    Out out;
#if defined(_WIN32)
    if (s_reportPathW[0])
        out.file = CreateFileW(s_reportPathW, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
#else
    if (s_reportPath[0]) out.file = ::open(s_reportPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
#endif
    return out;
}

void closeOut(Out& out) {
#if defined(_WIN32)
    if (out.file != INVALID_HANDLE_VALUE) CloseHandle(out.file);
#else
    if (out.file >= 0) ::close(out.file);
#endif
}

void header(Out& out, const char* reason) {
    out.str("\n=== COKME / CRASH: ");
    out.str(s_app);
    out.str(" — ");
    out.str(reason);
    out.str(" ===\n");
}

// Oyuncuya son söz (sinyal güvenli değil; süreç zaten kapanıyor).
void showDialog() {
    if (!s_dialog) return;
    char text[1400];
    std::snprintf(text, sizeof(text), "%s beklenmedik şekilde kapandı.%s%s", s_app,
                  s_reportPath[0] ? "\n\nAyrıntılar: " : "", s_reportPath);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, s_app, text, nullptr);
}

// Yakalanmamış istisna: metni yaz, abort çökme yoluna girer.
void onTerminate() {
    if (const std::exception_ptr error = std::current_exception()) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "Yakalanmamış istisna: %s\n", e.what());
        } catch (...) {
            std::fprintf(stderr, "Yakalanmamış istisna\n");
        }
    }
    std::fflush(stdout);
    std::fflush(stderr);
    std::abort();
}

#if defined(_WIN32)
// ── Windows ─────────────────────────────────────────────────────────────────
void writeTrace(Out& out, CONTEXT* context) {
    HANDLE process = GetCurrentProcess();
    HANDLE thread = GetCurrentThread();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);
    CONTEXT local{};
    if (!context) {
        RtlCaptureContext(&local);
        context = &local;
    }
    STACKFRAME64 frame{};
    DWORD machine = IMAGE_FILE_MACHINE_AMD64;
#if defined(_M_X64)
    frame.AddrPC.Offset = context->Rip;
    frame.AddrFrame.Offset = context->Rbp;
    frame.AddrStack.Offset = context->Rsp;
#elif defined(_M_ARM64)
    machine = IMAGE_FILE_MACHINE_ARM64;
    frame.AddrPC.Offset = context->Pc;
    frame.AddrFrame.Offset = context->Fp;
    frame.AddrStack.Offset = context->Sp;
#endif
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
    alignas(SYMBOL_INFO) char symbolBuffer[sizeof(SYMBOL_INFO) + 256];
    for (int i = 0; i < 64; ++i) {
        if (!StackWalk64(machine, process, thread, &frame, context, nullptr, SymFunctionTableAccess64,
                         SymGetModuleBase64, nullptr) || frame.AddrPC.Offset == 0)
            break;
        out.str("  #");
        out.dec(i);
        out.str(" ");
        out.hex(frame.AddrPC.Offset);
        auto* symbol = reinterpret_cast<SYMBOL_INFO*>(symbolBuffer);
        std::memset(symbolBuffer, 0, sizeof(symbolBuffer));
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 255;
        DWORD64 displacement = 0;
        if (SymFromAddr(process, frame.AddrPC.Offset, &displacement, symbol)) {
            out.str(" ");
            out.str(symbol->Name);
        }
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof(line);
        DWORD lineDisplacement = 0;
        if (SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineDisplacement, &line)) {
            out.str("  ");
            out.str(line.FileName);
            out.str(":");
            out.dec(line.LineNumber);
        }
        out.str("\n");
    }
}

const char* exceptionName(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:      return "EXCEPTION_ACCESS_VIOLATION (geçersiz bellek erişimi)";
    case EXCEPTION_STACK_OVERFLOW:        return "EXCEPTION_STACK_OVERFLOW (yığın taşması)";
    case EXCEPTION_INT_DIVIDE_BY_ZERO:    return "EXCEPTION_INT_DIVIDE_BY_ZERO (sıfıra bölme)";
    case EXCEPTION_ILLEGAL_INSTRUCTION:   return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case 0xE06D7363:                      return "C++ istisnası";
    default:                              return "yakalanmamış istisna";
    }
}

LONG WINAPI onException(EXCEPTION_POINTERS* info) {
    // Yakalanmamış C++ istisnası: CRT'nin süzgeci std::terminate'i çağırır
    // (onTerminate metni yazar, abort çökme yoluna girer); döndüyse biz raporlarız.
    if (info->ExceptionRecord->ExceptionCode == 0xE06D7363 && s_previousFilter && !s_crashing.load())
        s_previousFilter(info);
    if (s_crashing.exchange(true)) return EXCEPTION_EXECUTE_HANDLER;
    Out out = openOut();
    header(out, exceptionName(info->ExceptionRecord->ExceptionCode));
    out.str("kod ");
    out.hex(info->ExceptionRecord->ExceptionCode);
    out.str(", adres ");
    out.hex(reinterpret_cast<unsigned long long>(info->ExceptionRecord->ExceptionAddress));
    out.str("\n");
    writeTrace(out, info->ContextRecord);
    closeOut(out);
    showDialog();
    return EXCEPTION_EXECUTE_HANDLER;   // süreç istisna koduyla kapanır
}

void onAbort(int) {
    if (s_crashing.exchange(true)) std::_Exit(3);
    Out out = openOut();
    header(out, "abort (SIGABRT)");
    writeTrace(out, nullptr);
    closeOut(out);
    showDialog();
    std::_Exit(3);
}

#else
// ── macOS / Linux ───────────────────────────────────────────────────────────
const char* signalName(int sig) {
    switch (sig) {
    case SIGSEGV: return "SIGSEGV (geçersiz bellek erişimi)";
    case SIGBUS:  return "SIGBUS (hizasız ya da eşlenmemiş bellek)";
    case SIGILL:  return "SIGILL (geçersiz komut)";
    case SIGFPE:  return "SIGFPE (aritmetik hata)";
    case SIGABRT: return "SIGABRT (abort)";
    default:      return "sinyal";
    }
}

void onSignal(int sig, siginfo_t* info, void*) {
    if (s_crashing.exchange(true)) _exit(128 + sig);
    Out out = openOut();
    header(out, signalName(sig));
    if (info && sig != SIGABRT) {
        out.str("adres ");
        out.hex(reinterpret_cast<unsigned long long>(info->si_addr));
        out.str("\n");
    }
    void* frames[64];
    const int count = backtrace(frames, 64);
    backtrace_symbols_fd(frames, count, STDERR_FILENO);
    if (out.file >= 0) backtrace_symbols_fd(frames, count, out.file);
    closeOut(out);
    showDialog();
    _exit(128 + sig);   // sistem çökme raporu yerine bizimki; çıkış kodu sinyali söyler
}
#endif

} // namespace

void install(const std::string& appName, const std::filesystem::path& reportFile, bool dialog) {
#if defined(MYENGINE_SANITIZED)
    (void)appName; (void)reportFile; (void)dialog;
    return;   // sanitizer kendi raporunu yazar
#else
    std::snprintf(s_app, sizeof(s_app), "%s", appName.empty() ? "MyEngine" : appName.c_str());
    const std::string report = reportFile.empty() ? std::string() : reportFile.u8string();
    std::snprintf(s_reportPath, sizeof(s_reportPath), "%s", report.c_str());
#if defined(_WIN32)
    const std::wstring wide = reportFile.wstring();
    wcsncpy_s(s_reportPathW, wide.c_str(), _TRUNCATE);
#endif
    s_dialog = dialog && !std::getenv("MYENGINE_NO_ERROR_DIALOGS");
    std::set_terminate(&onTerminate);
    if (s_installed) return;
    s_installed = true;
#if defined(_WIN32)
    s_previousFilter = SetUnhandledExceptionFilter(&onException);
    std::signal(SIGABRT, &onAbort);
    // Yığın taşmasında süzgecin kendisine de yer kalsın.
    ULONG guarantee = 64 * 1024;
    SetThreadStackGuarantee(&guarantee);
#else
    // Yığın taşması da yakalansın diye ayrı sinyal yığını (bilerek bırakılmaz).
    static char* altStack = static_cast<char*>(std::malloc(256 * 1024));
    if (altStack) {
        stack_t ss{};
        ss.ss_sp = altStack;
        ss.ss_size = 256 * 1024;
        sigaltstack(&ss, nullptr);
    }
    struct sigaction action{};
    action.sa_sigaction = &onSignal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (const int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT }) sigaction(sig, &action, nullptr);
    // backtrace ilk çağrıda kitaplık yükleyebilir: çökme anında değil şimdi.
    void* warm[1];
    backtrace(warm, 1);
#endif
#endif
}

bool installed() { return s_installed; }

} // namespace CrashHandler
