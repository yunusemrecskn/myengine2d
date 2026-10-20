#include "Platform/Process.h"
#include <algorithm>
#include <cwchar>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
#else
  #include <cerrno>
  #include <cstring>
  #include <fcntl.h>
  #include <spawn.h>
  #include <sys/wait.h>
  #include <unistd.h>
  extern char** environ;
#endif

namespace Process {

namespace {

// Gelen baytları satırlara böler; satır sonundaki \r atılır.
struct LineSplitter {
    const std::function<void(const std::string&)>& sink;
    std::string partial;
    void feed(const char* data, size_t size) {
        for (size_t i = 0; i < size; ++i) {
            if (data[i] == '\n') flushLine();
            else partial += data[i];
        }
    }
    void flushLine() {
        if (!partial.empty() && partial.back() == '\r') partial.pop_back();
        if (sink) sink(partial);
        partial.clear();
    }
    void finish() {
        if (!partial.empty()) flushLine();
    }
};

} // namespace

#if defined(_WIN32)

namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

// CommandLineToArgvW kurallarına göre tek argümanı tırnaklar.
std::wstring quoteArgument(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    for (size_t i = 0;; ++i) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') { ++i; ++backslashes; }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out += L'"';
        } else {
            out.append(backslashes, L'\\');
            out += arg[i];
        }
    }
    out += L'"';
    return out;
}

std::wstring windowsDirectory(UINT (WINAPI* query)(LPWSTR, UINT)) {
    wchar_t buffer[MAX_PATH];
    const UINT n = query(buffer, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? std::wstring(buffer, n) : std::wstring();
}

bool isAbsoluteDirectory(const std::wstring& dir) {
    return (dir.size() >= 3 && dir[1] == L':' && (dir[2] == L'\\' || dir[2] == L'/')) ||
           (dir.size() >= 2 && dir[0] == L'\\' && dir[1] == L'\\');
}

// Yalın adla verilen programı ("curl.exe", "cmd.exe", "winget") tam yola
// çevirir. CreateProcess yalın adı sistem klasöründen ÖNCE çalışma klasöründe
// arar; editörün çalışma klasörü açık projedir ve içine konmuş bir "curl.exe"
// çalışmamalı. Burada yalnız Windows'un sistem klasörü, Windows klasörü ve
// PATH'teki mutlak klasörler aranır. Bulunamazsa boş döner.
std::wstring resolveProgram(const std::wstring& name) {
    if (name.find_first_of(L"\\/:") != std::wstring::npos) return name;
    std::wstring dirs = windowsDirectory(GetSystemDirectoryW);
    const std::wstring windows = windowsDirectory(GetWindowsDirectoryW);
    if (!windows.empty()) dirs += L';' + windows;
    if (const DWORD size = GetEnvironmentVariableW(L"PATH", nullptr, 0)) {
        std::wstring path(size, L'\0');
        path.resize(GetEnvironmentVariableW(L"PATH", path.data(), size));
        size_t start = 0;
        while (start < path.size()) {
            size_t end = path.find(L';', start);
            if (end == std::wstring::npos) end = path.size();
            std::wstring dir = path.substr(start, end - start);
            if (dir.size() >= 2 && dir.front() == L'"' && dir.back() == L'"') dir = dir.substr(1, dir.size() - 2);
            if (isAbsoluteDirectory(dir)) dirs += L';' + dir;
            start = end + 1;
        }
    }
    std::wstring found(MAX_PATH, L'\0');
    DWORD n = SearchPathW(dirs.c_str(), name.c_str(), L".exe", static_cast<DWORD>(found.size()),
                          found.data(), nullptr);
    if (n >= found.size()) {
        found.assign(n, L'\0');
        n = SearchPathW(dirs.c_str(), name.c_str(), L".exe", static_cast<DWORD>(found.size()),
                        found.data(), nullptr);
    }
    if (n == 0 || n >= found.size()) return {};
    found.resize(n);
    return found;
}

} // namespace

void hardenSearchPaths() {
    // DLL'ler çalışma klasöründe (açık projede) aranmaz; uygulama klasörü ve
    // sistem klasörleri yine aranır. Script modülü tam yolla yüklenir.
    SetDllDirectoryW(L"");
    // cmd.exe (ve onun başlattığı vcvars betikleri) yalın adla çağrılan
    // programları çalışma klasöründe aramaz; çocuk süreçler bunu miras alır.
    SetEnvironmentVariableW(L"NoDefaultCurrentDirectoryInExePath", L"1");
}

bool launchDetached(const std::vector<std::string>& argv, std::string* error) {
    if (argv.empty()) {
        if (error) *error = "boş komut";
        return false;
    }
    const std::wstring program = resolveProgram(widen(argv[0]));
    if (program.empty()) {
        if (error) *error = "bulunamadı: " + argv[0];
        return false;
    }
    std::wstring commandLine = quoteArgument(program);
    for (size_t i = 1; i < argv.size(); ++i) {
        commandLine += L' ';
        commandLine += quoteArgument(widen(argv[i]));
    }
    std::vector<wchar_t> mutableCommand(commandLine.begin(), commandLine.end());
    mutableCommand.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, FALSE,
                        DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi)) {
        if (error) *error = "başlatılamadı: " + argv[0] + " (hata " + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

int run(const std::vector<std::string>& argv, const Options& options, std::string* error) {
    if (argv.empty()) {
        if (error) *error = "boş komut";
        return -1;
    }
    const std::wstring program = resolveProgram(widen(argv[0]));
    if (program.empty()) {
        if (error) *error = "bulunamadı: " + argv[0];
        return -1;
    }
    std::wstring commandLine = quoteArgument(program);
    for (size_t i = 1; i < argv.size(); ++i) {
        commandLine += L' ';
        commandLine += quoteArgument(widen(argv[i]));
    }

    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
        if (error) *error = "boru açılamadı";
        return -1;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    const std::wstring cwd = widen(options.workingDirectory);
    std::vector<wchar_t> mutableCommand(commandLine.begin(), commandLine.end());
    mutableCommand.push_back(L'\0');
    // Ortam bloğu: "AD=değer\0...\0\0", adlara göre (büyük/küçük harf duyarsız) sıralı.
    std::vector<wchar_t> envBlock;
    if (!options.environment.empty()) {
        std::vector<std::wstring> vars;
        bool noCurrentDirectory = false;
        for (const std::string& e : options.environment) {
            vars.push_back(widen(e));
            noCurrentDirectory |= _wcsnicmp(vars.back().c_str(), L"NoDefaultCurrentDirectoryInExePath=", 35) == 0;
        }
        if (!noCurrentDirectory) vars.push_back(L"NoDefaultCurrentDirectoryInExePath=1");
        std::sort(vars.begin(), vars.end(), [](const std::wstring& a, const std::wstring& b) {
            return _wcsicmp(a.c_str(), b.c_str()) < 0;
        });
        for (const std::wstring& v : vars) {
            envBlock.insert(envBlock.end(), v.begin(), v.end());
            envBlock.push_back(L'\0');
        }
        envBlock.push_back(L'\0');
    }
    const BOOL started = CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | (envBlock.empty() ? 0 : CREATE_UNICODE_ENVIRONMENT),
                                        envBlock.empty() ? nullptr : envBlock.data(),
                                        cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    CloseHandle(writePipe);
    if (!started) {
        CloseHandle(readPipe);
        if (error) *error = "başlatılamadı: " + argv[0] + " (hata " + std::to_string(GetLastError()) + ")";
        return -1;
    }
    LineSplitter splitter{ options.onLine, {} };
    char buffer[4096];
    DWORD got = 0;
    while (ReadFile(readPipe, buffer, sizeof(buffer), &got, nullptr) && got > 0)
        splitter.feed(buffer, got);
    splitter.finish();
    CloseHandle(readPipe);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return static_cast<int>(code);
}

#else

void hardenSearchPaths() {}

bool launchDetached(const std::vector<std::string>& argv, std::string* error) {
    if (argv.empty()) {
        if (error) *error = "boş komut";
        return false;
    }
    std::vector<char*> args;
    for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
#if defined(POSIX_SPAWN_SETSID)
    // Yeni oturum: başlatanın terminali/süreç grubu kapanınca bu da kapanmasın.
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
#endif
    pid_t pid = 0;
    const bool hasSlash = argv[0].find('/') != std::string::npos;
    const int rc = hasSlash ? posix_spawn(&pid, argv[0].c_str(), nullptr, &attr, args.data(), environ)
                            : posix_spawnp(&pid, argv[0].c_str(), nullptr, &attr, args.data(), environ);
    posix_spawnattr_destroy(&attr);
    if (rc != 0) {
        if (error) *error = "başlatılamadı: " + argv[0] + " (" + std::strerror(rc) + ")";
        return false;
    }
    return true;
}

int run(const std::vector<std::string>& argv, const Options& options, std::string* error) {
    if (argv.empty()) {
        if (error) *error = "boş komut";
        return -1;
    }
    int fds[2];
    if (pipe(fds) != 0) {
        if (error) *error = "boru açılamadı";
        return -1;
    }
    // Paralel çağrılarda başka bir çocuğun bu borunun yazma ucunu miras
    // almaması için uçlar exec'te kapanır (yoksa okuma o çocuk bitene dek sürer).
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDERR_FILENO);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
#if defined(__APPLE__)
    // Yalnız 0/1/2 çocuğa geçer: eşzamanlı başka borular sızmaz.
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
#endif
#if defined(__APPLE__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"   // macOS 12 hedefinde _np gerekir
    if (!options.workingDirectory.empty())
        posix_spawn_file_actions_addchdir_np(&actions, options.workingDirectory.c_str());
#pragma clang diagnostic pop
#endif

    std::vector<char*> args;
    args.reserve(argv.size() + 1);
    for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);

    std::vector<char*> envp;
    for (const std::string& e : options.environment) envp.push_back(const_cast<char*>(e.c_str()));
    envp.push_back(nullptr);
    char** env = options.environment.empty() ? environ : envp.data();

    pid_t pid = 0;
    // Yol içeren komut doğrudan, içermeyen PATH'te aranır.
    const bool hasSlash = argv[0].find('/') != std::string::npos;
    const int rc = hasSlash
        ? posix_spawn(&pid, argv[0].c_str(), &actions, &attr, args.data(), env)
        : posix_spawnp(&pid, argv[0].c_str(), &actions, &attr, args.data(), env);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    close(fds[1]);
    if (rc != 0) {
        close(fds[0]);
        if (error) *error = "başlatılamadı: " + argv[0];
        return -1;
    }
    LineSplitter splitter{ options.onLine, {} };
    char buffer[4096];
    for (;;) {
        const ssize_t n = read(fds[0], buffer, sizeof(buffer));
        if (n > 0) splitter.feed(buffer, static_cast<size_t>(n));
        else if (n == 0) break;
        else if (errno != EINTR) break;
    }
    splitter.finish();
    close(fds[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
}

#endif

int capture(const std::vector<std::string>& argv, std::string& output,
            const std::vector<std::string>& environment) {
    output.clear();
    Options options;
    options.environment = environment;
    options.onLine = [&output](const std::string& line) {
        if (!output.empty()) output += '\n';
        output += line;
    };
    return run(argv, options);
}

long currentId() {
#if defined(_WIN32)
    return static_cast<long>(GetCurrentProcessId());
#else
    return static_cast<long>(getpid());
#endif
}

std::vector<std::string> currentEnvironment() {
    std::vector<std::string> out;
#if defined(_WIN32)
    wchar_t* block = GetEnvironmentStringsW();
    if (!block) return out;
    for (const wchar_t* p = block; *p; p += std::wcslen(p) + 1) {
        if (*p == L'=') continue;   // "=C:=C:\" gibi gizli sürücü girdileri
        const int length = static_cast<int>(std::wcslen(p));
        const int n = WideCharToMultiByte(CP_UTF8, 0, p, length, nullptr, 0, nullptr, nullptr);
        std::string entry(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, p, length, entry.data(), n, nullptr, nullptr);
        out.push_back(std::move(entry));
    }
    FreeEnvironmentStringsW(block);
#else
    for (char** p = environ; p && *p; ++p) out.emplace_back(*p);
#endif
    return out;
}

} // namespace Process
