#include "Editor/Panels/CodeEditorPanel.h"
#include "Editor/UI/EditorWidgets.h"
#include "Core/Log.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <climits>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string_view>
#include <system_error>
#include <unordered_set>

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#else
  #include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

using WordSet = std::unordered_set<std::string_view>;

constexpr std::size_t kMaxFileBytes = 4u * 1024u * 1024u;
constexpr std::size_t kMaxLineBytes = 1u * 1024u * 1024u;

std::uint64_t processId() {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(GetCurrentProcessId());
#else
    return static_cast<std::uint64_t>(getpid());
#endif
}

bool temporarySibling(const fs::path& destination, fs::path& out,
                      std::string& error) {
    static std::atomic<std::uint64_t> sequence{1};
    const fs::path parent = destination.has_parent_path()
                                ? destination.parent_path()
                                : fs::path(".");
    const std::string prefix = "." + destination.filename().string() +
                               ".myengine-save-" +
                               std::to_string(processId()) + "-";

    for (int attempt = 0; attempt < 64; ++attempt) {
        const fs::path candidate = parent /
            (prefix + std::to_string(sequence.fetch_add(1)) + ".tmp");
        std::error_code ec;
        const bool exists = fs::exists(candidate, ec);
        if (ec) {
            error = "Geçici dosya yolu denetlenemedi: " + ec.message();
            return false;
        }
        if (!exists) {
            out = candidate;
            return true;
        }
    }

    error = "Benzersiz bir geçici dosya adı oluşturulamadı.";
    return false;
}

bool replaceAtomically(const fs::path& source, const fs::path& destination,
                       std::string& error) {
#if defined(_WIN32)
    if (MoveFileExW(source.c_str(), destination.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0)
        return true;
    const std::error_code ec(static_cast<int>(GetLastError()),
                             std::system_category());
    error = "Dosya atomik olarak değiştirilemedi: " + ec.message();
    return false;
#else
    std::error_code ec;
    fs::rename(source, destination, ec); // aynı klasör: POSIX'te atomik replace
    if (!ec) return true;
    error = "Dosya atomik olarak değiştirilemedi: " + ec.message();
    return false;
#endif
}

std::string lowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

bool isIdentifierStart(unsigned char c) {
    return c == '_' || c >= 0x80 || std::isalpha(c) != 0;
}

bool isIdentifierContinue(unsigned char c) {
    return c == '_' || c >= 0x80 || std::isalnum(c) != 0;
}

bool isHorizontalSpace(char c) {
    return c == ' ' || c == '\t';
}

const WordSet& cppKeywords() {
    static const WordSet words = {
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand",
        "bitor", "break", "case", "catch", "class", "compl", "concept",
        "const", "consteval", "constexpr", "constinit", "const_cast",
        "continue", "co_await", "co_return", "co_yield", "decltype",
        "default", "delete", "do", "dynamic_cast", "else", "enum",
        "explicit", "export", "extern", "false", "for", "friend", "goto",
        "if", "inline", "mutable", "namespace", "new", "noexcept", "not",
        "not_eq", "nullptr", "operator", "or", "or_eq", "private",
        "protected", "public", "register", "reinterpret_cast", "requires",
        "return", "sizeof", "static", "static_assert", "static_cast",
        "struct", "switch", "template", "this", "thread_local", "throw",
        "true", "try", "typedef", "typeid", "typename", "union", "using",
        "virtual", "volatile", "while", "xor", "xor_eq",
    };
    return words;
}

const WordSet& cppTypes() {
    static const WordSet words = {
        "bool", "char", "char8_t", "char16_t", "char32_t", "double", "float",
        "int", "long", "short", "signed", "unsigned", "void", "wchar_t",
        "size_t", "ptrdiff_t", "int8_t", "int16_t", "int32_t", "int64_t",
        "uint8_t", "uint16_t", "uint32_t", "uint64_t", "string", "string_view",
    };
    return words;
}

const WordSet& glslKeywords() {
    static const WordSet words = {
        "attribute", "break", "buffer", "case", "centroid", "coherent",
        "const", "continue", "default", "discard", "do", "else", "false",
        "flat", "for", "highp", "if", "in", "inout", "invariant", "layout",
        "lowp", "mediump", "noperspective", "out", "patch", "precision",
        "readonly", "restrict", "return", "sample", "shared", "smooth",
        "struct", "subroutine", "switch", "true", "uniform", "varying",
        "volatile", "while", "writeonly",
        // Motorun .shader dili (Godot canvas_item): bildirimler ve ipuçları
        "shader_type", "render_mode", "canvas_item", "source_color", "hint_color",
        "hint_range", "filter_nearest", "filter_linear", "repeat_enable",
        "repeat_disable", "hint_default_white", "hint_default_black",
        "hint_default_transparent", "hint_normal", "hint_screen_texture", "unshaded", "blend_mix",
        "blend_add", "blend_sub", "blend_mul", "blend_premul_alpha",
    };
    return words;
}

// .shader yerleşikleri (UV, COLOR, TIME...) — alan/özellik rengiyle.
const WordSet& shaderBuiltins() {
    static const WordSet words = {
        "UV", "COLOR", "VERTEX_COLOR", "TEXTURE", "TEXTURE_PIXEL_SIZE", "TIME",
        "WORLD_POSITION", "SCREEN_UV", "SCREEN_PIXEL_SIZE", "PI", "TAU", "E",
    };
    return words;
}

const WordSet& glslTypes() {
    static const WordSet words = {
        "bool", "bvec2", "bvec3", "bvec4", "double", "dmat2", "dmat3",
        "dmat4", "dvec2", "dvec3", "dvec4", "float", "image1D", "image2D",
        "image3D", "int", "isampler1D", "isampler2D", "isampler3D", "ivec2",
        "ivec3", "ivec4", "mat2", "mat2x2", "mat2x3", "mat2x4", "mat3",
        "mat3x2", "mat3x3", "mat3x4", "mat4", "mat4x2", "mat4x3", "mat4x4",
        "sampler1D", "sampler1DArray", "sampler2D", "sampler2DArray",
        "sampler2DMS", "sampler3D", "samplerCube", "samplerCubeArray", "uint",
        "uimage1D", "uimage2D", "uimage3D", "usampler1D", "usampler2D",
        "usampler3D", "uvec2", "uvec3", "uvec4", "vec2", "vec3", "vec4", "void",
    };
    return words;
}

const WordSet& metalKeywords() {
    static const WordSet words = {
        "constant", "device", "fragment", "kernel", "packed", "position_in_grid",
        "sampler", "stage_in", "thread", "threadgroup", "threadgroup_imageblock",
        "vertex",
    };
    return words;
}

const WordSet& metalTypes() {
    static const WordSet words = {
        "atomic_bool", "atomic_int", "atomic_uint", "bool2", "bool3", "bool4",
        "char2", "char3", "char4", "depth2d", "depth2d_array", "depthcube",
        "float2", "float2x2", "float3", "float3x3", "float4", "float4x4",
        "half", "half2", "half2x2", "half3", "half3x3", "half4", "half4x4",
        "int2", "int3", "int4", "short2", "short3", "short4", "texture1d",
        "texture1d_array", "texture2d", "texture2d_array", "texture2d_ms",
        "texture3d", "texturecube", "texturecube_array", "uchar2", "uchar3",
        "uchar4", "uint2", "uint3", "uint4", "ushort2", "ushort3", "ushort4",
    };
    return words;
}

enum class LexMode { Normal, BlockComment, QuotedString, RawString };

struct LexState {
    LexMode mode = LexMode::Normal;
    char quote = 0;
    std::string rawTerminator;
};

bool endsWithEscapedNewline(const std::string& text, std::size_t begin,
                            std::size_t end) {
    std::size_t slashCount = 0;
    while (end > begin && text[end - 1] == '\\') {
        --end;
        ++slashCount;
    }
    return (slashCount & 1u) != 0u;
}

} // namespace

namespace {

// Aynı dosyanın farklı yazımları (./, .., ters bölü; Windows'ta büyük/küçük
// harf) tek belgeye denk gelsin.
std::string normalizedPath(const std::string& path) {
    std::string out = fs::u8path(path).lexically_normal().generic_u8string();
#if defined(_WIN32)
    out = lowerAscii(out);
#endif
    return out;
}

ImU32 withAlpha(ImU32 color, float alpha) {
    const float a = std::clamp(alpha, 0.0f, 1.0f) *
                    static_cast<float>((color >> IM_COL32_A_SHIFT) & 0xFF);
    return (color & ~IM_COL32_A_MASK) | (static_cast<ImU32>(a) << IM_COL32_A_SHIFT);
}

constexpr ImU32 kErrorColor   = IM_COL32(244, 86, 76, 255);
constexpr ImU32 kWarningColor = IM_COL32(232, 184, 62, 255);
constexpr ImU32 kOkColor      = IM_COL32(96, 200, 140, 255);
constexpr double kCheckDelay  = 0.7;    // yazmayı bıraktıktan sonra denetime kadar (sn)

std::string firstLine(const std::string& text) {
    return text.substr(0, text.find('\n'));
}

} // namespace

CodeEditorPanel::~CodeEditorPanel() {
    if (m_checkThread.joinable()) m_checkThread.join();
}

int CodeEditorPanel::findDoc(const std::string& path) const {
    for (int i = 0; i < static_cast<int>(m_docs.size()); ++i)
        if (m_docs[i].path == path) return i;
    return findDocNormalized(path);
}

int CodeEditorPanel::findDocNormalized(const std::string& path) const {
    const std::string wanted = normalizedPath(path);
    for (int i = 0; i < static_cast<int>(m_docs.size()); ++i)
        if (normalizedPath(m_docs[i].path) == wanted) return i;
    return -1;
}

bool CodeEditorPanel::checkable(const Doc& d) {
    if (d.language != Language::Cpp) return false;
    const std::string ext = lowerAscii(fs::path(d.path).extension().string());
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx";
}

std::vector<std::string> CodeEditorPanel::openPaths() const {
    std::vector<std::string> out;
    for (const Doc& d : m_docs) out.push_back(d.path);
    return out;
}

void CodeEditorPanel::openFileAt(const std::string& path, int line, int column) {
    openFile(path);
    const int index = findDoc(path);
    if (index < 0) return;
    m_active = index;
    Doc& d = m_docs[index];
    m_selectTabUid = d.uid;
    d.jumpLine = std::max(1, line);
    d.jumpColumn = std::max(0, column);
    d.jumpFrames = 4;
}

void CodeEditorPanel::setSyntaxChecker(SyntaxChecker checker) {
    m_checker = std::move(checker);
    ++m_checkerGeneration;
    for (Doc& d : m_docs) {
        d.diagnostics.clear();
        d.diagnosticsStale = false;
        d.checked = false;
        d.checkUnavailable = false;
        d.checkWanted = m_checker && checkable(d);
        d.lastEdit = 0.0;
    }
}

void CodeEditorPanel::setFileDiagnostics(const std::string& path,
                                         std::vector<CodeDiagnostic> diagnostics) {
    const int index = findDocNormalized(path);
    if (index < 0) return;
    Doc& d = m_docs[index];
    if (d.dirty) return;   // yazılan metin derlenenden farklı; yazarken denetim günceller
    d.diagnostics = std::move(diagnostics);
    d.diagnosticsStale = false;
    d.checked = true;
    d.checkUnavailable = false;
    d.diagnosticCursor = -1;
}

// Biten denetimi uygular, sıradakini başlatır (etkin belge önce). Aynı anda
// tek derleyici süreci: yazarken denetim makineyi yormamalı.
void CodeEditorPanel::pumpChecks() {
    if (m_checkRunning && m_checkDone.load()) {
        m_checkThread.join();
        m_checkRunning = false;
        CheckJob job;
        {
            std::lock_guard<std::mutex> lock(m_checkMutex);
            job = std::move(m_checkResult);
        }
        const int index = findDocByUid(job.uid);
        if (index >= 0 && job.generation == m_checkerGeneration) {
            Doc& d = m_docs[index];
            if (!job.ok) {
                d.checkUnavailable = true;
            } else if (d.textVersion == job.version) {
                d.diagnostics = std::move(job.diagnostics);
                d.diagnosticsStale = false;
                d.checked = true;
                d.checkUnavailable = false;
                d.diagnosticCursor = -1;
            }
        }
    }
    if (m_checkRunning || !m_checker) return;

    const double now = ImGui::GetTime();
    auto ready = [&](const Doc& d) {
        return d.checkWanted && checkable(d) && now - d.lastEdit >= kCheckDelay;
    };
    Doc* next = nullptr;
    if (m_active >= 0 && m_active < static_cast<int>(m_docs.size()) && ready(m_docs[m_active]))
        next = &m_docs[m_active];
    for (Doc& d : m_docs)
        if (!next && ready(d)) next = &d;
    if (!next) return;

    next->checkWanted = false;
    m_checkRunning = true;
    m_checkDone = false;
    m_checkingUid = next->uid;
    m_checkThread = std::thread([this, checker = m_checker, path = next->path, text = next->text,
                                 uid = next->uid, version = next->textVersion,
                                 generation = m_checkerGeneration] {
        CheckJob job;
        job.uid = uid;
        job.version = version;
        job.generation = generation;
        job.ok = checker(path, text, job.diagnostics);
        {
            std::lock_guard<std::mutex> lock(m_checkMutex);
            m_checkResult = std::move(job);
        }
        m_checkDone = true;
    });
}

void CodeEditorPanel::jumpToDiagnostic(Doc& d, int direction) {
    if (d.diagnostics.empty() || d.diagnostics.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return;
    // Satır sırasıyla; hatalar uyarılardan önce değil, dosyadaki sırayla.
    std::vector<int> order(d.diagnostics.size());
    for (int i = 0; i < static_cast<int>(order.size()); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const CodeDiagnostic& x = d.diagnostics[a];
        const CodeDiagnostic& y = d.diagnostics[b];
        return x.line != y.line ? x.line < y.line : x.column < y.column;
    });
    const int n = static_cast<int>(order.size());
    int position = 0;
    for (int i = 0; i < n; ++i) if (order[i] == d.diagnosticCursor) position = i;
    if (d.diagnosticCursor >= 0) {
        std::int64_t next = (static_cast<std::int64_t>(position) + direction) % n;
        if (next < 0) next += n;
        position = static_cast<int>(next);
    }
    else if (direction < 0) position = n - 1;
    d.diagnosticCursor = order[position];
    const CodeDiagnostic& target = d.diagnostics[d.diagnosticCursor];
    d.jumpLine = target.line;
    d.jumpColumn = target.column;
    d.jumpFrames = 4;
}

int CodeEditorPanel::findDocByUid(std::uint64_t uid) const {
    if (uid == 0) return -1;
    for (int i = 0; i < static_cast<int>(m_docs.size()); ++i)
        if (m_docs[i].uid == uid) return i;
    return -1;
}

void CodeEditorPanel::eraseDoc(int index) {
    if (index < 0 || index >= static_cast<int>(m_docs.size())) return;
    m_docs.erase(m_docs.begin() + index);
    if (m_docs.empty()) {
        m_active = -1;
    } else if (m_active > index) {
        --m_active;
    } else if (m_active == index) {
        m_active = std::min(index, static_cast<int>(m_docs.size()) - 1);
    }
}

CodeEditorPanel::Language CodeEditorPanel::languageForPath(const std::string& path) {
    const std::string ext = lowerAscii(fs::path(path).extension().string());
    if (ext == ".c" || ext == ".cc" || ext == ".cpp" || ext == ".cxx" ||
        ext == ".h" || ext == ".hh" || ext == ".hpp" || ext == ".hxx" ||
        ext == ".inl" || ext == ".ipp" || ext == ".m" || ext == ".mm")
        return Language::Cpp;
    if (ext == ".glsl" || ext == ".vert" || ext == ".frag" || ext == ".geom" ||
        ext == ".comp" || ext == ".tesc" || ext == ".tese" || ext == ".shader")
        return Language::Glsl;
    if (ext == ".metal") return Language::Metal;
    if (ext == ".json" || ext == ".jsonc" || ext == ".tmj" || ext == ".tsj")
        return Language::Json;
    return Language::PlainText;
}

const char* CodeEditorPanel::languageName(Language language) {
    switch (language) {
    case Language::Cpp:       return "C / C++";
    case Language::Glsl:      return "GLSL";
    case Language::Metal:     return "Metal";
    case Language::Json:      return "JSON";
    case Language::PlainText: return "Metin";
    }
    return "Metin";
}

bool CodeEditorPanel::validateText(const char* data, std::size_t size,
                                   std::string& error) {
    if (size > kMaxFileBytes) {
        error = "Dosya 4 MiB güvenli düzenleme sınırını aşıyor.";
        return false;
    }
    if (size > static_cast<std::size_t>(INT_MAX - 1)) {
        error = "Dosya ImGui metin tamponu için fazla büyük.";
        return false;
    }

    std::size_t line = 1;
    std::size_t lineBytes = 0;
    for (std::size_t i = 0; i < size; ++i) {
        if (data[i] == '\0') {
            error = "Metin dosyasında NUL baytı bulundu; ikili dosyalar düzenlenemez.";
            return false;
        }
        if (data[i] == '\n') {
            ++line;
            lineBytes = 0;
            continue;
        }
        if (++lineBytes > kMaxLineBytes) {
            error = "Satır " + std::to_string(line) +
                    " 1 MiB sınırını aşıyor; güvenli görüntüleme için dosya açılmadı.";
            return false;
        }
    }
    return true;
}

void CodeEditorPanel::reportError(const std::string& message) {
    if (message.empty()) return;
    if (m_error.empty()) m_error = message;
    else if (m_error.find(message) == std::string::npos) m_error += "\n" + message;
    LOG_WARN("Kod editoru: " << message);
}

void CodeEditorPanel::openFile(const std::string& path) {
    m_error.clear();
    const int existing = findDoc(path);
    if (existing >= 0) {
        m_active = existing;
        m_selectTabUid = m_docs[existing].uid;
        return;
    }

    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        reportError("Dosya açılamadı: " + path);
        return;
    }

    const std::streampos end = f.tellg();
    if (end < 0) {
        reportError("Dosya boyutu okunamadı: " + path);
        return;
    }
    const auto fileSize = static_cast<std::uintmax_t>(end);
    if (fileSize > kMaxFileBytes) {
        reportError("Dosya 4 MiB güvenli düzenleme sınırını aşıyor: " + path);
        return;
    }

    std::string text(static_cast<std::size_t>(fileSize), '\0');
    f.seekg(0, std::ios::beg);
    if (!f) {
        reportError("Dosyanın başına gidilemedi: " + path);
        return;
    }
    if (!text.empty()) {
        f.read(text.data(), static_cast<std::streamsize>(text.size()));
        if (f.gcount() != static_cast<std::streamsize>(text.size()) ||
            (!f && !f.eof())) {
            reportError("Dosya eksiksiz okunamadı: " + path);
            return;
        }
    }

    std::string validationError;
    if (!validateText(text.data(), text.size(), validationError)) {
        reportError(validationError + "\n" + path);
        return;
    }

    Doc d;
    d.uid = m_nextDocUid++;
    d.path = path;
    d.title = fs::path(path).filename().string();
    d.text = std::move(text);
    d.dirty = false;
    d.language = languageForPath(path);
    d.syntaxDirty = true;
    d.checkWanted = m_checker && checkable(d);

    m_docs.push_back(std::move(d));
    m_active = static_cast<int>(m_docs.size()) - 1;
    LOG_INFO("Kod editörü: açıldı " << path);
}

void CodeEditorPanel::applyAssetMove(const std::function<std::string(const std::string&)>& remap,
                                     const std::function<int(std::string&)>& rewrite,
                                     const std::function<bool(const std::string&)>& rewrittenOnDisk) {
    for (Doc& d : m_docs) {
        if (const std::string moved = remap(d.path); !moved.empty()) {
            d.path = moved;
            d.title = fs::u8path(moved).filename().u8string();
            d.language = languageForPath(moved);
        }
        if ((d.dirty || rewrittenOnDisk(d.path)) && rewrite(d.text) > 0) {
            d.syntaxDirty = true;
            ++d.textVersion;
            if (!d.diagnostics.empty()) d.diagnosticsStale = true;
        }
    }
}

bool CodeEditorPanel::anyDirtyWhere(const std::function<bool(const std::string&)>& match) const {
    return std::any_of(m_docs.begin(), m_docs.end(), [&](const Doc& d) { return d.dirty && match(d.path); });
}

void CodeEditorPanel::closeWhere(const std::function<bool(const std::string&)>& match) {
    for (int i = static_cast<int>(m_docs.size()) - 1; i >= 0; --i)
        if (match(m_docs[static_cast<std::size_t>(i)].path)) eraseDoc(i);
}

bool CodeEditorPanel::saveDoc(Doc& d) {
    std::string validationError;
    if (!validateText(d.text.data(), d.text.size(), validationError)) {
        reportError(d.title + " kaydedilemedi: " + validationError);
        return false;
    }

    fs::path destination(d.path);
    std::error_code pathEc;
    if (fs::is_symlink(fs::symlink_status(destination, pathEc))) {
        const fs::path resolved = fs::canonical(destination, pathEc);
        if (pathEc || resolved.empty()) {
            reportError(d.title + " kaydedilemedi: sembolik bağlantı çözülemedi.");
            return false;
        }
        destination = resolved;
    }

    fs::path temporary;
    std::string ioError;
    if (!temporarySibling(destination, temporary, ioError)) {
        reportError(d.title + " kaydedilemedi: " + ioError);
        return false;
    }

    auto removeTemporary = [&temporary] {
        std::error_code ignored;
        fs::remove(temporary, ignored);
    };

    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) {
        reportError(d.title + " kaydedilemedi: geçici dosya açılamadı.");
        removeTemporary();
        return false;
    }
    if (!d.text.empty())
        output.write(d.text.data(), static_cast<std::streamsize>(d.text.size()));
    output.flush();
    if (!output) {
        output.close();
        reportError(d.title + " kaydedilemedi: geçici dosyaya yazma başarısız.");
        removeTemporary();
        return false;
    }
    output.close();
    if (output.fail()) {
        reportError(d.title + " kaydedilemedi: geçici dosya kapatılamadı.");
        removeTemporary();
        return false;
    }

#if !defined(_WIN32)
    // Atomik rename yeni inode'u hedefe taşıdığı için mevcut POSIX izinlerini
    // açıkça koru. İzin okunamıyorsa rename yine güvenli varsayılan izinlerle
    // devam eder; okunup uygulanamıyorsa kullanıcıya hata verilir.
    std::error_code statusEc;
    const fs::file_status oldStatus = fs::status(destination, statusEc);
    if (!statusEc && fs::exists(oldStatus)) {
        std::error_code permissionEc;
        fs::permissions(temporary, oldStatus.permissions(),
                        fs::perm_options::replace, permissionEc);
        if (permissionEc) {
            reportError(d.title + " kaydedilemedi: dosya izinleri korunamadı (" +
                        permissionEc.message() + ").");
            removeTemporary();
            return false;
        }
    }
#endif

    if (!replaceAtomically(temporary, destination, ioError)) {
        reportError(d.title + " kaydedilemedi: " + ioError);
        removeTemporary();
        return false;
    }

    d.dirty = false;
    LOG_INFO("Kod editörü: kaydedildi " << d.path);
    if (onAfterSave) onAfterSave(d.path);
    return true;
}

bool CodeEditorPanel::saveActive() {
    m_error.clear();
    if (m_active >= 0 && m_active < static_cast<int>(m_docs.size()))
        return saveDoc(m_docs[m_active]);
    return true; // kaydedilecek aktif belge yok: başarılı no-op
}

bool CodeEditorPanel::saveAll() {
    m_error.clear();
    bool allSaved = true;
    for (auto& d : m_docs)
        if (d.dirty && !saveDoc(d)) allSaved = false;
    return allSaved;
}

bool CodeEditorPanel::closeAll() {
    if (anyDirty()) return false;
    m_docs.clear();
    m_active = -1;
    m_pendingCloseUid = 0;
    m_openCloseConfirmation = false;
    m_focused = false;
    return true;
}

bool CodeEditorPanel::anyDirty() const {
    for (const auto& d : m_docs)
        if (d.dirty) return true;
    return false;
}

std::vector<std::string> CodeEditorPanel::dirtyList() const {
    std::vector<std::string> out;
    for (const auto& d : m_docs)
        if (d.dirty) out.push_back(d.path);
    return out;
}

int CodeEditorPanel::inputCallback(ImGuiInputTextCallbackData* data) {
    Doc* doc = static_cast<Doc*>(data->UserData);
    if (!doc) return 0;

    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        doc->text.resize(static_cast<std::size_t>(data->BufTextLen));
        data->Buf = doc->text.data();
    } else if (data->EventFlag == ImGuiInputTextFlags_CallbackAlways) {
        if (doc->hasPendingInsert) {
            // Kabul edilen öneri: [başlangıç, imleç) aralığı öneri metniyle değişir.
            doc->hasPendingInsert = false;
            const int start = std::clamp(static_cast<int>(doc->pendingReplaceStart), 0, data->BufTextLen);
            const int end = std::clamp(data->CursorPos, start, data->BufTextLen);
            if (end > start) data->DeleteChars(start, end - start);
            const std::string& insert = doc->pendingInsert;
            data->InsertChars(start, insert.data(), insert.data() + insert.size());
            const int cursor = std::clamp(start + static_cast<int>(insert.size()) - doc->pendingCursorBack,
                                          start, data->BufTextLen);
            data->CursorPos = data->SelectionStart = data->SelectionEnd = cursor;
            doc->insertedByCompletion = true;
        } else if (doc->restoreCursor >= 0) {
            // Liste açıkken ok tuşları satır değiştirmez, listede gezer.
            const int cursor = std::min(doc->restoreCursor, data->BufTextLen);
            data->CursorPos = data->SelectionStart = data->SelectionEnd = cursor;
        }
        doc->restoreCursor = -1;
    } else if (data->EventFlag == ImGuiInputTextFlags_CallbackEdit) {
        std::string validationError;
        if (!validateText(data->Buf, static_cast<std::size_t>(data->BufTextLen),
                          validationError)) {
            // ImGui canlı düzenlemeyi kendi TextA tamponunda tutar; doc->text hâlâ
            // son güvenli sürümdür. Tehlikeli yapıştırmayı çizimden önce geri al.
            data->DeleteChars(0, data->BufTextLen);
            if (!doc->text.empty())
                data->InsertChars(0, doc->text.data(),
                                  doc->text.data() + doc->text.size());
            const int cursor = static_cast<int>(std::min<std::size_t>(
                doc->cursorByte, doc->text.size()));
            data->CursorPos = cursor;
            data->SelectionStart = cursor;
            data->SelectionEnd = cursor;
            doc->rejectedEdit = true;
            doc->editError = std::move(validationError);
        }
    }
    return 0;
}

void CodeEditorPanel::refreshCompletion(Doc& d, bool explicitRequest) {
    std::size_t start = 0;
    std::vector<CodeCompletion::Item> items;
    if (!CodeCompletion::suggest(d.text, d.cursorByte, explicitRequest, start, items) || items.empty()) {
        closeCompletion();
        return;
    }
    // Aynı öneri hâlâ listedeyse seçim onda kalır (süzerken atlamasın).
    std::string keep;
    if (m_completion.open && m_completion.docUid == d.uid &&
        m_completion.selected < static_cast<int>(m_completion.items.size()))
        keep = m_completion.items[static_cast<std::size_t>(m_completion.selected)].label;
    m_completion.open = true;
    m_completion.docUid = d.uid;
    m_completion.replaceStart = start;
    m_completion.anchorCursor = d.cursorByte;
    m_completion.items = std::move(items);
    m_completion.selected = 0;
    m_completion.first = 0;
    for (std::size_t i = 0; !keep.empty() && i < m_completion.items.size(); ++i)
        if (m_completion.items[i].label == keep) { m_completion.selected = static_cast<int>(i); break; }
}

void CodeEditorPanel::drawCompletionPopup(const Doc& d, const ImVec2& at) {
    (void)d;
    constexpr int kRows = 10;
    CompletionState& c = m_completion;
    const int count = static_cast<int>(c.items.size());
    if (c.selected < c.first) c.first = c.selected;
    if (c.selected >= c.first + kRows) c.first = c.selected - kRows + 1;
    c.first = std::clamp(c.first, 0, std::max(0, count - kRows));

    // Fare girdisi almayan, her zaman üstte duran pencere: odak kod alanında kalır.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImVec2 pos = at;
    const float maxWidth = 520.0f;
    pos.x = std::min(pos.x, viewport->WorkPos.x + viewport->WorkSize.x - maxWidth);
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSizeConstraints(ImVec2(260.0f, 0.0f), ImVec2(maxWidth, FLT_MAX));
    if (!ImGui::BeginTooltipEx(ImGuiTooltipFlags_OverridePrevious, ImGuiWindowFlags_NoInputs))
        return;
    const CodeTheme::Palette scheme = CodeTheme::palette(m_theme);
    auto kindLetter = [](CodeCompletion::Kind kind) {
        switch (kind) {
        case CodeCompletion::Kind::Method:   return "m";
        case CodeCompletion::Kind::Function: return "f";
        case CodeCompletion::Kind::Scope:    return "::";
        case CodeCompletion::Kind::Keyword:  return "k";
        case CodeCompletion::Kind::Type:     return "T";
        case CodeCompletion::Kind::Value:    return "v";
        case CodeCompletion::Kind::File:     return "\"\"";
        case CodeCompletion::Kind::Word:     return "w";
        }
        return "";
    };
    const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
    const float width = std::max(260.0f, ImGui::GetContentRegionAvail().x);
    for (int i = c.first; i < std::min(count, c.first + kRows); ++i) {
        const CodeCompletion::Item& item = c.items[static_cast<std::size_t>(i)];
        const ImVec2 rowMin = ImGui::GetCursorScreenPos();
        if (i == c.selected)
            ImGui::GetWindowDrawList()->AddRectFilled(rowMin, ImVec2(rowMin.x + width, rowMin.y + rowHeight),
                                                      scheme.selection, 3.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(scheme.type));
        ImGui::TextUnformatted(kindLetter(item.kind));
        ImGui::PopStyleColor();
        ImGui::SameLine(28.0f);
        ImGui::TextUnformatted(item.label.c_str());
        if (!item.detail.empty() && item.detail != item.label) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", item.detail.c_str());
        }
    }
    if (count > kRows) ImGui::TextDisabled("%d / %d", c.selected + 1, count);
    const CodeCompletion::Item& chosen = c.items[static_cast<std::size_t>(c.selected)];
    if (!chosen.doc.empty()) {
        ImGui::Separator();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + maxWidth - 24.0f);
        ImGui::TextWrapped("%s", chosen.doc.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::TextDisabled("Tab/Enter ekle  ·  ↑↓ seç  ·  Esc kapat");
    ImGui::EndTooltip();
}

void CodeEditorPanel::rebuildSyntax(Doc& d) {
    d.lines.clear();
    d.tokens.clear();

    // Satır başlangıçlarını bir kez çıkarıyoruz. Çizim sırasında yalnız görünür
    // satırlar dolaşılır; büyük dosyalarda her kare tüm metni yeniden ölçmeyiz.
    std::vector<std::size_t> starts;
    starts.reserve(128);
    starts.push_back(0);
    for (std::size_t i = 0; i < d.text.size(); ++i)
        if (d.text[i] == '\n') starts.push_back(i + 1);

    d.lines.reserve(starts.size());
    d.tokens.reserve(std::max<std::size_t>(32, d.text.size() / 12));

    const bool cLike = d.language == Language::Cpp || d.language == Language::Glsl ||
                       d.language == Language::Metal;
    const bool json = d.language == Language::Json;
    LexState state;

    auto addToken = [&d](std::size_t begin, std::size_t end, TokenKind kind) {
        if (end > begin) d.tokens.push_back({begin, end, kind});
    };

    auto classifyWord = [&d](std::string_view word, TokenKind& kind) -> bool {
        switch (d.language) {
        case Language::Cpp:
            if (cppTypes().count(word)) { kind = TokenKind::Type; return true; }
            if (cppKeywords().count(word)) { kind = TokenKind::Keyword; return true; }
            break;
        case Language::Glsl:
            if (glslTypes().count(word)) { kind = TokenKind::Type; return true; }
            if (glslKeywords().count(word)) { kind = TokenKind::Keyword; return true; }
            if (shaderBuiltins().count(word)) { kind = TokenKind::Property; return true; }
            break;
        case Language::Metal:
            if (cppTypes().count(word) || metalTypes().count(word)) {
                kind = TokenKind::Type;
                return true;
            }
            if (cppKeywords().count(word) || metalKeywords().count(word)) {
                kind = TokenKind::Keyword;
                return true;
            }
            break;
        case Language::Json:
            if (word == "true" || word == "false" || word == "null") {
                kind = TokenKind::Keyword;
                return true;
            }
            break;
        case Language::PlainText:
            break;
        }
        return false;
    };

    for (std::size_t lineIndex = 0; lineIndex < starts.size(); ++lineIndex) {
        const std::size_t begin = starts[lineIndex];
        std::size_t end = lineIndex + 1 < starts.size()
                              ? starts[lineIndex + 1] - 1
                              : d.text.size();
        if (end > begin && d.text[end - 1] == '\r') --end;

        Line line;
        line.begin = begin;
        line.end = end;
        line.firstToken = d.tokens.size();

        std::size_t firstNonSpace = begin;
        while (firstNonSpace < end && isHorizontalSpace(d.text[firstNonSpace]))
            ++firstNonSpace;

        std::size_t i = begin;
        bool expectIncludePath = false;
        while (i < end) {
            if (state.mode == LexMode::BlockComment) {
                const std::size_t close = d.text.find("*/", i);
                if (close == std::string::npos || close >= end) {
                    addToken(i, end, TokenKind::Comment);
                    i = end;
                    break;
                }
                addToken(i, close + 2, TokenKind::Comment);
                i = close + 2;
                state.mode = LexMode::Normal;
                continue;
            }

            if (state.mode == LexMode::RawString) {
                const std::size_t close = d.text.find(state.rawTerminator, i);
                if (close == std::string::npos || close >= end) {
                    addToken(i, end, TokenKind::String);
                    i = end;
                    break;
                }
                const std::size_t tokenEnd = close + state.rawTerminator.size();
                addToken(i, tokenEnd, TokenKind::String);
                i = tokenEnd;
                state.mode = LexMode::Normal;
                state.rawTerminator.clear();
                continue;
            }

            if (state.mode == LexMode::QuotedString) {
                const std::size_t tokenBegin = i;
                bool closed = false;
                while (i < end) {
                    if (d.text[i] == '\\' && i + 1 < end) {
                        i += 2;
                    } else if (d.text[i] == state.quote) {
                        ++i;
                        closed = true;
                        break;
                    } else {
                        ++i;
                    }
                }
                addToken(tokenBegin, i, TokenKind::String);
                if (closed || !cLike || !endsWithEscapedNewline(d.text, tokenBegin, end))
                    state.mode = LexMode::Normal;
                continue;
            }

            const char c = d.text[i];
            if (isHorizontalSpace(c)) {
                ++i;
                continue;
            }

            // C/C++, GLSL ve Metal önişlemci yönergesi. #include içindeki
            // <...> yolu da string gibi görünür; yorumlar yine normal lexer'dan geçer.
            if (cLike && i == firstNonSpace && c == '#') {
                std::size_t j = i + 1;
                while (j < end && isHorizontalSpace(d.text[j])) ++j;
                const std::size_t directiveBegin = j;
                while (j < end && isIdentifierContinue(
                                      static_cast<unsigned char>(d.text[j])))
                    ++j;
                addToken(i, j, TokenKind::Preprocessor);
                expectIncludePath = std::string_view(d.text.data() + directiveBegin,
                                                     j - directiveBegin) == "include";
                i = j;
                continue;
            }

            if (expectIncludePath && c == '<') {
                std::size_t j = i + 1;
                while (j < end && d.text[j] != '>') ++j;
                if (j < end) ++j;
                addToken(i, j, TokenKind::String);
                i = j;
                expectIncludePath = false;
                continue;
            }

            if (cLike && c == '/' && i + 1 < end) {
                if (d.text[i + 1] == '/') {
                    addToken(i, end, TokenKind::Comment);
                    i = end;
                    break;
                }
                if (d.text[i + 1] == '*') {
                    const std::size_t close = d.text.find("*/", i + 2);
                    if (close == std::string::npos || close >= end) {
                        addToken(i, end, TokenKind::Comment);
                        state.mode = LexMode::BlockComment;
                        i = end;
                        break;
                    }
                    addToken(i, close + 2, TokenKind::Comment);
                    i = close + 2;
                    continue;
                }
            }

            // C++ ham string: R"etiket(... )etiket". Etiket satırlar arasında
            // saklanır; böylece shader kaynaklarını gömen C++ kodu da doğru boyanır.
            if (cLike && c == 'R' && i + 1 < end && d.text[i + 1] == '"') {
                const std::size_t delimiterBegin = i + 2;
                std::size_t open = delimiterBegin;
                while (open < end && open - delimiterBegin <= 16 &&
                       d.text[open] != '(' && d.text[open] != ' ' &&
                       d.text[open] != '\\' && d.text[open] != ')')
                    ++open;
                if (open < end && d.text[open] == '(' &&
                    open - delimiterBegin <= 16) {
                    const std::string delimiter =
                        d.text.substr(delimiterBegin, open - delimiterBegin);
                    const std::string terminator = ")" + delimiter + "\"";
                    const std::size_t close = d.text.find(terminator, open + 1);
                    if (close == std::string::npos || close >= end) {
                        addToken(i, end, TokenKind::String);
                        state.mode = LexMode::RawString;
                        state.rawTerminator = terminator;
                        i = end;
                        break;
                    }
                    i = close + terminator.size();
                    addToken(delimiterBegin - 2, i, TokenKind::String);
                    continue;
                }
            }

            if (c == '"' || (cLike && c == '\'')) {
                const std::size_t tokenBegin = i++;
                bool closed = false;
                while (i < end) {
                    if (d.text[i] == '\\' && i + 1 < end) {
                        i += 2;
                    } else if (d.text[i] == c) {
                        ++i;
                        closed = true;
                        break;
                    } else {
                        ++i;
                    }
                }

                TokenKind stringKind = TokenKind::String;
                if (json && closed) {
                    std::size_t lookahead = i;
                    while (lookahead < end && isHorizontalSpace(d.text[lookahead]))
                        ++lookahead;
                    if (lookahead < end && d.text[lookahead] == ':')
                        stringKind = TokenKind::Property;
                }
                addToken(tokenBegin, i, stringKind);
                if (!closed && cLike && endsWithEscapedNewline(d.text, tokenBegin, end)) {
                    state.mode = LexMode::QuotedString;
                    state.quote = c;
                }
                continue;
            }

            const bool numberStart = std::isdigit(static_cast<unsigned char>(c)) != 0 ||
                                     (c == '.' && i + 1 < end &&
                                      std::isdigit(static_cast<unsigned char>(d.text[i + 1])) != 0);
            if (numberStart &&
                (i == begin || !isIdentifierContinue(
                                   static_cast<unsigned char>(d.text[i - 1])))) {
                std::size_t j = i;
                if (j + 1 < end && d.text[j] == '0' &&
                    (d.text[j + 1] == 'x' || d.text[j + 1] == 'X' ||
                     d.text[j + 1] == 'b' || d.text[j + 1] == 'B')) {
                    j += 2;
                    while (j < end &&
                           (std::isxdigit(static_cast<unsigned char>(d.text[j])) != 0 ||
                            d.text[j] == '\'' || d.text[j] == '_'))
                        ++j;
                } else {
                    bool exponentSeen = false;
                    while (j < end) {
                        const char n = d.text[j];
                        if (std::isdigit(static_cast<unsigned char>(n)) != 0 ||
                            n == '.' || n == '\'' || n == '_') {
                            ++j;
                        } else if (!exponentSeen &&
                                   (n == 'e' || n == 'E' || n == 'p' || n == 'P')) {
                            exponentSeen = true;
                            ++j;
                            if (j < end && (d.text[j] == '+' || d.text[j] == '-')) ++j;
                        } else {
                            break;
                        }
                    }
                }
                while (j < end && std::isalpha(static_cast<unsigned char>(d.text[j])) != 0)
                    ++j; // f, u, ll vb. sonekler
                addToken(i, j, TokenKind::Number);
                i = j;
                continue;
            }

            if (isIdentifierStart(static_cast<unsigned char>(c))) {
                std::size_t j = i + 1;
                while (j < end && isIdentifierContinue(
                                      static_cast<unsigned char>(d.text[j])))
                    ++j;
                TokenKind kind = TokenKind::Keyword;
                const std::string_view word(d.text.data() + i, j - i);
                if (classifyWord(word, kind)) addToken(i, j, kind);
                i = j;
                continue;
            }

            ++i;
        }

        line.tokenCount = d.tokens.size() - line.firstToken;
        d.lines.push_back(line);
    }

    if (d.lines.empty()) d.lines.push_back({0, 0, 0, 0});
    d.cursorByte = std::min(d.cursorByte, d.text.size());
    d.syntaxDirty = false;
}

// PushFont/PopFont dengesini erken return'lerde de korur.
namespace {
struct ScopedFont {
    bool pushed = false;
    ScopedFont(ImFont* font, float size) {
        if (!font) return;
        ImGui::PushFont(font, size);
        pushed = true;
    }
    ~ScopedFont() { if (pushed) ImGui::PopFont(); }
    ScopedFont(const ScopedFont&) = delete;
    ScopedFont& operator=(const ScopedFont&) = delete;
};
}

void CodeEditorPanel::drawDocument(Doc& d, float reserveBottom) {
    if (d.syntaxDirty) rebuildSyntax(d);

    ImVec2 avail = ImGui::GetContentRegionAvail();
    avail.y -= reserveBottom;
    if (avail.x < 24.0f || avail.y < ImGui::GetTextLineHeightWithSpacing()) return;

    // Kod eşit genişlikli yüzle çizilir: hem InputText'in kendi yerleşimi hem
    // de üstüne bindirdiğimiz renkli katman aynı fontu kullanmalı, yoksa imleç
    // ve seçim metinden kayar. Satır numarası oluğu da aynı ölçüyle hesaplanır.
    const ScopedFont codeFont(EditorUI::CodeFont(), EditorUI::CodeFontSize());

    const int digits = std::max(2, static_cast<int>(
        std::to_string(std::max<std::size_t>(1, d.lines.size())).size()));
    const std::string digitSample(static_cast<std::size_t>(digits), '8');
    // Solda hata işareti (nokta/üçgen) için yer, sağda satır numarası.
    const float gutterWidth = ImGui::CalcTextSize(digitSample.c_str()).x + 28.0f;
    const ImVec2 gutterMin = ImGui::GetCursorScreenPos();
    const ImVec2 gutterMax(gutterMin.x + gutterWidth, gutterMin.y + avail.y);
    ImDrawList* parentDrawList = ImGui::GetWindowDrawList();
    ImGuiWindow* parentWindow = ImGui::GetCurrentWindow();

    // Gutter için gerçek bir alan ayır, metin girdisini kalan genişliğe yerleştir.
    // Dummy etkileşim yakalamaz; metin seçimi/edit davranışı InputText'te kalır.
    ImGui::Dummy(ImVec2(gutterWidth, avail.y));
    ImGui::SameLine(0.0f, 0.0f);

    const std::string inputLabel = "##code_" + std::to_string(d.uid);
    const ImGuiID inputId = ImGui::GetID(inputLabel.c_str());
    const ImGuiInputTextFlags flags = ImGuiInputTextFlags_AllowTabInput |
                                      ImGuiInputTextFlags_CallbackResize |
                                      ImGuiInputTextFlags_CallbackEdit |
                                      ImGuiInputTextFlags_CallbackAlways;

    // ── Kod tamamlama: tuşlar InputText'ten ÖNCE okunur ──────────────────
    // Liste açıkken Tab/Enter kabul eder, Esc kapatır, ↑↓ gezer. Tab/Enter/Esc
    // bu kare için kilitlenir (InputText sekme/satır eklemez, odak kaybolmaz);
    // ↑↓'yi çok satırlı InputText her kare sahiplendiği için imleç geri çağrıda
    // eski yerine konur. Ctrl+Boşluk listeyi kelime boşken de açar.
    const bool completes = d.language == Language::Cpp;
    const bool inputActiveBefore = GImGui && GImGui->ActiveId == inputId;
    bool explicitCompletion = false;
    d.insertedByCompletion = false;
    if (completes && inputActiveBefore) {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Space, false)) explicitCompletion = true;
        if (m_completion.open && m_completion.docUid == d.uid && !m_completion.items.empty()) {
            const int count = static_cast<int>(m_completion.items.size());
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
                m_completion.selected = (m_completion.selected + 1) % count;
                d.restoreCursor = static_cast<int>(d.cursorByte);
            } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
                m_completion.selected = (m_completion.selected + count - 1) % count;
                d.restoreCursor = static_cast<int>(d.cursorByte);
            }
            const bool accept = ImGui::IsKeyPressed(ImGuiKey_Tab, false) ||
                                ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                closeCompletion();
            } else if (accept) {
                const CodeCompletion::Item& item = m_completion.items[static_cast<std::size_t>(m_completion.selected)];
                d.pendingInsert = item.insert;
                d.pendingReplaceStart = m_completion.replaceStart;
                d.pendingCursorBack = item.cursorBack;
                d.hasPendingInsert = true;
                closeCompletion();
            }
            const ImGuiID owner = ImGui::GetID("##code_completion");
            for (ImGuiKey key : { ImGuiKey_Tab, ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Escape })
                ImGui::SetKeyOwner(key, owner, ImGuiInputFlags_LockThisFrame);
        }
    }

    // InputText seçim, imleç, IME, undo/redo ve kaydırmayı yönetmeye devam eder.
    // Kendi düz metnini saydam yapıp renklendirilmiş görünür satırları üstüne çizeriz.
    d.rejectedEdit = false;
    d.editError.clear();
    // InputText'in kendi metnini saydam yapıyoruz (renkli katmanı üstüne
    // çiziyoruz); zemin ve seçim rengi ise seçili kod şemasından gelir.
    const CodeTheme::Palette frameScheme = CodeTheme::palette(m_theme);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBg,
                          ImGui::ColorConvertU32ToFloat4(frameScheme.background));
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg,
                          ImGui::ColorConvertU32ToFloat4(frameScheme.selection));
    // Satıra gitme (hata listesi, F8, Konsol): girdi etkin değilse önce
    // klavye odağı verilir; durum nesnesi oluşunca imleç yerleştirilir.
    if (d.jumpLine > 0 && !(GImGui && GImGui->ActiveId == inputId))
        ImGui::SetKeyboardFocusHere();
    const bool changed = ImGui::InputTextMultiline(
        inputLabel.c_str(), d.text.data(), d.text.capacity() + 1,
        ImVec2(-FLT_MIN, avail.y), flags, inputCallback, &d);
    ImGui::PopStyleColor(3);

    if (!d.editError.empty())
        reportError(d.title + ": " + d.editError);

    if (changed && !d.rejectedEdit) {
        d.dirty = true;
        d.syntaxDirty = true;
        ++d.textVersion;
        if (!d.diagnostics.empty()) d.diagnosticsStale = true;
        if (checkable(d)) {
            d.checkWanted = true;
            d.lastEdit = ImGui::GetTime();
        }
    }

    if (d.syntaxDirty) rebuildSyntax(d);

    if (d.jumpLine > 0) {
        if (ImGuiInputTextState* state = ImGui::GetInputTextState(inputId)) {
            const std::size_t lineIndex = std::min<std::size_t>(
                static_cast<std::size_t>(d.jumpLine - 1), d.lines.empty() ? 0 : d.lines.size() - 1);
            std::size_t byte = 0;
            if (!d.lines.empty()) {
                const Line& line = d.lines[lineIndex];
                byte = std::min(line.begin + static_cast<std::size_t>(std::max(0, d.jumpColumn - 1)),
                                line.end);
            }
            const int selectEnd = static_cast<int>(std::min(byte + static_cast<std::size_t>(std::max(0, d.jumpSelect)),
                                                            d.text.size()));
            state->SetSelection(static_cast<int>(byte), selectEnd);
            d.jumpSelect = 0;
            state->CursorFollow = true;
            state->CursorCenterY = true;
            state->CursorAnimReset();
            d.cursorByte = byte;
            d.jumpLine = 0;
        } else if (--d.jumpFrames <= 0) {
            d.jumpLine = 0;
        }
    }

    if (ImGuiInputTextState* state = ImGui::GetInputTextState(inputId))
        d.cursorByte = static_cast<std::size_t>(std::max(0, state->GetCursorPos()));
    d.cursorByte = std::min(d.cursorByte, d.text.size());

    // Öneri listesi: yazarken kendiliğinden açılır/süzülür, silerken yalnız
    // açıksa süzülür, imleç başka yere giderse yeniden hesaplanır (çoğu kez kapanır).
    const bool inputActiveAfter = GImGui && GImGui->ActiveId == inputId;
    if (completes && inputActiveAfter) {
        const bool edited = changed && !d.rejectedEdit && !d.insertedByCompletion;
        const bool grew = d.text.size() > d.prevTextSize;
        const bool forThis = m_completion.open && m_completion.docUid == d.uid;
        if (explicitCompletion || (edited && grew))
            refreshCompletion(d, explicitCompletion);
        else if (forThis && (edited || d.cursorByte != m_completion.anchorCursor))
            refreshCompletion(d, false);
        else if (d.insertedByCompletion)
            closeCompletion();
    } else if (m_completion.open && m_completion.docUid == d.uid) {
        closeCompletion();   // odak kod alanından çıktı
    }
    d.prevTextSize = d.text.size();

    // InputTextMultiline dahili bir child window açar. Child pencerenin kendi
    // Window::ID'si item ID değildir; eşleşme ChildId üzerinden yapılır.
    // FindWindowByID(inputId) çoğu durumda null döner ve saydamlaştırdığımız
    // metni görünmez bırakırdı.
    ImGuiWindow* inputWindow = nullptr;
    if (parentWindow && GImGui) {
        for (ImGuiWindow* child : parentWindow->DC.ChildWindows) {
            if (child && child->ChildId == inputId &&
                child->LastFrameActive == GImGui->FrameCount) {
                inputWindow = child;
                break;
            }
        }
    }
    if (!inputWindow || d.lines.empty()) return;

    ImGuiInputTextState* inputState = ImGui::GetInputTextState(inputId);
    const bool inputActive = GImGui && GImGui->ActiveId == inputId && inputState;
    const float scrollX = inputState ? inputState->Scroll.x : 0.0f;
    const float scrollY = inputWindow->Scroll.y;
    const float lineHeight = ImGui::GetFontSize();
    // Metnin başlangıcı tam piksele oturtulur. Kaydırma kesirli bir değer
    // olabildiği için yuvarlanmazsa bütün satır alt-piksel konumuna kayar ve
    // glifler -- özellikle kalın olanlar -- bulanık çizilir.
    const ImVec2 textOrigin(
        IM_TRUNC(inputWindow->Pos.x + ImGui::GetStyle().FramePadding.x - scrollX),
        inputWindow->Pos.y + ImGui::GetStyle().FramePadding.y - scrollY);
    const ImRect clip = inputWindow->InnerClipRect;

    auto lineForByte = [&d](std::size_t byte) -> std::size_t {
        auto it = std::upper_bound(
            d.lines.begin(), d.lines.end(), byte,
            [](std::size_t value, const Line& line) { return value < line.begin; });
        if (it == d.lines.begin()) return 0;
        return static_cast<std::size_t>((it - d.lines.begin()) - 1);
    };
    const std::size_t currentLine = lineForByte(d.cursorByte);

    const int firstVisible = std::max(0, static_cast<int>(
        std::floor((clip.Min.y - textOrigin.y) / lineHeight)));
    const int lastVisible = std::min(static_cast<int>(d.lines.size()),
        static_cast<int>(std::ceil((clip.Max.y - textOrigin.y) / lineHeight)) + 1);

    const CodeTheme::Palette scheme = CodeTheme::palette(m_theme);
    auto tokenColor = [&scheme](TokenKind kind) -> ImU32 {
        switch (kind) {
        case TokenKind::Keyword:      return scheme.keyword;
        case TokenKind::Type:         return scheme.type;
        case TokenKind::String:       return scheme.string;
        case TokenKind::Number:       return scheme.number;
        case TokenKind::Comment:      return scheme.comment;
        case TokenKind::Preprocessor: return scheme.preprocessor;
        case TokenKind::Property:     return scheme.property;
        }
        return scheme.text;
    };

    ImDrawList* codeDrawList = inputWindow->DrawList;
    codeDrawList->PushClipRect(clip.Min, clip.Max, true);

    // Aktif satırı yalnız hafifçe boyarız; seçim rengi ve metin okunaklı kalır.
    const float currentY = textOrigin.y + static_cast<float>(currentLine) * lineHeight;
    if (currentY + lineHeight >= clip.Min.y && currentY <= clip.Max.y) {
        codeDrawList->AddRectFilled(ImVec2(clip.Min.x, currentY),
                                    ImVec2(clip.Max.x, currentY + lineHeight),
                                    scheme.currentLine);
        const ImU32 bar = (scheme.currentLineBar & ~IM_COL32_A_MASK) |
                          ((ImU32)(inputActive ? 210 : 90) << IM_COL32_A_SHIFT);
        codeDrawList->AddRectFilled(ImVec2(clip.Min.x, currentY),
                                    ImVec2(clip.Min.x + 2.0f, currentY + lineHeight), bar);
    }

    // Bul: görünen eşleşmeler (etkin olan daha belirgin).
    if (m_findOpen && !m_findMatches.empty() && m_findKey.rfind(std::to_string(d.uid) + ":", 0) == 0) {
        ImFont* measure = ImGui::GetFont();
        for (std::size_t k = 0; k < m_findMatches.size(); ++k) {
            const TextSearch::Match& m = m_findMatches[k];
            const int row = m.line - 1;
            if (row < firstVisible || row >= lastVisible || row >= static_cast<int>(d.lines.size())) continue;
            const Line& line = d.lines[static_cast<std::size_t>(row)];
            if (m.begin < line.begin || m.begin > line.end) continue;
            const char* base = d.text.data();
            const float x0 = textOrigin.x + measure->CalcTextSizeA(lineHeight, FLT_MAX, 0.0f, base + line.begin, base + m.begin).x;
            const std::size_t endByte = std::min(m.begin + m.length, line.end);
            const float x1 = x0 + measure->CalcTextSizeA(lineHeight, FLT_MAX, 0.0f, base + m.begin, base + endByte).x;
            const float y = textOrigin.y + static_cast<float>(row) * lineHeight;
            const bool current = static_cast<int>(k) == m_findCurrent;
            codeDrawList->AddRectFilled(ImVec2(x0 - 1.f, y), ImVec2(x1 + 1.f, y + lineHeight),
                                        current ? IM_COL32(255, 196, 64, 110) : IM_COL32(255, 196, 64, 45), 2.f);
            if (current) codeDrawList->AddRect(ImVec2(x0 - 1.f, y), ImVec2(x1 + 1.f, y + lineHeight), IM_COL32(255, 196, 64, 200), 2.f);
        }
    }

    // Görünen satırlardaki hata/uyarılar (satır başına; hata uyarıdan önce).
    const int visibleCount = std::max(0, lastVisible - firstVisible);
    std::vector<std::vector<int>> rowDiagnostics(static_cast<std::size_t>(visibleCount));
    for (int k = 0; k < static_cast<int>(d.diagnostics.size()); ++k) {
        const int row = d.diagnostics[k].line - 1 - firstVisible;
        if (row >= 0 && row < visibleCount) rowDiagnostics[static_cast<std::size_t>(row)].push_back(k);
    }
    for (std::vector<int>& list : rowDiagnostics)
        std::stable_sort(list.begin(), list.end(), [&](int a, int b) {
            return d.diagnostics[a].error && !d.diagnostics[b].error;
        });
    const float staleFade = d.diagnosticsStale ? 0.5f : 1.0f;
    for (int row = 0; row < visibleCount; ++row) {
        const std::vector<int>& list = rowDiagnostics[static_cast<std::size_t>(row)];
        if (list.empty()) continue;
        const bool isError = d.diagnostics[list.front()].error;
        const float y = textOrigin.y + static_cast<float>(firstVisible + row) * lineHeight;
        codeDrawList->AddRectFilled(ImVec2(clip.Min.x, y), ImVec2(clip.Max.x, y + lineHeight),
                                    withAlpha(isError ? kErrorColor : kWarningColor,
                                              (isError ? 0.13f : 0.10f) * staleFade));
    }

    ImFont* font = ImGui::GetFont();
    ImFont* boldFont = EditorUI::CodeFontBold();
    const float fontSize = ImGui::GetFontSize();

    // ImGui rasterizasyon yoğunluğunu YALNIZ push edilmiş font için günceller
    // (imgui.cpp: g.Font->CurrentRasterizerDensity = g.FontRasterizerDensity).
    // Kalın yüzü push etmiyor, doğrudan AddText'e veriyoruz; bu yüzden Retina
    // ekranda 1.0 yoğunlukta pişip 2× büyütülüyor ve bulanık görünüyordu.
    // Yoğunluğu her karede geçerli değere eşitliyoruz: pencere farklı bir
    // ölçeğe sahip ekrana taşınsa bile doğru kalır.
    if (boldFont)
        boldFont->CurrentRasterizerDensity = ImGui::GetFontRasterizerDensity();
    const ImU32 defaultColor = scheme.text;

    // Anahtar sözcük ve önişlemci satırları kalın çizilir; renk tek başına
    // taşıdığı ayrımı ağırlık da destekler.
    auto tokenBold = [](TokenKind kind) {
        return kind == TokenKind::Keyword || kind == TokenKind::Preprocessor;
    };

    auto drawSegment = [&](const char* begin, const char* end, float& x, float y,
                           ImU32 color, bool bold = false) {
        if (begin >= end) return;
        // İlerleme HER ZAMAN normal yüzden ölçülür. Aynı ailenin kalın yüzü
        // eşit genişliktedir, ama yedek bir font çiftinde olmasa bile renkli
        // katman InputText'in yerleşiminden kaymaz.
        const float width = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, begin, end).x;
        if (x <= clip.Max.x && x + width >= clip.Min.x) {
            ImFont* face = (bold && boldFont) ? boldFont : font;
            codeDrawList->AddText(face, fontSize, ImVec2(x, y), color, begin, end);
        }
        x += width;
    };

    for (int lineIndex = firstVisible; lineIndex < lastVisible; ++lineIndex) {
        const Line& line = d.lines[static_cast<std::size_t>(lineIndex)];
        const float y = textOrigin.y + static_cast<float>(lineIndex) * lineHeight;
        float x = textOrigin.x;
        std::size_t cursor = line.begin;

        for (std::size_t n = 0; n < line.tokenCount; ++n) {
            const Token& token = d.tokens[line.firstToken + n];
            if (token.begin > cursor)
                drawSegment(d.text.data() + cursor, d.text.data() + token.begin,
                            x, y, defaultColor);
            drawSegment(d.text.data() + token.begin, d.text.data() + token.end,
                        x, y, tokenColor(token.kind), tokenBold(token.kind));
            cursor = token.end;
        }
        if (cursor < line.end)
            drawSegment(d.text.data() + cursor, d.text.data() + line.end,
                        x, y, defaultColor);
    }

    // Hatalı yerin altı dalgalı çizilir; satırın sonunda ileti (soluk).
    const float charWidth = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, "M").x;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool mouseFree = !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                           ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                                  ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    int hoveredRow = -1;
    auto textWidth = [&](std::size_t from, std::size_t to) {
        return font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, d.text.data() + from, d.text.data() + to).x;
    };
    for (int row = 0; row < visibleCount; ++row) {
        const std::vector<int>& list = rowDiagnostics[static_cast<std::size_t>(row)];
        if (list.empty()) continue;
        const int lineIndex = firstVisible + row;
        const Line& line = d.lines[static_cast<std::size_t>(lineIndex)];
        const float y = textOrigin.y + static_cast<float>(lineIndex) * lineHeight;
        const float lineEndX = textOrigin.x + textWidth(line.begin, line.end);
        for (int k : list) {
            const CodeDiagnostic& diag = d.diagnostics[k];
            std::size_t b0 = line.begin, b1 = line.end;
            if (diag.column > 0) {
                b0 = std::min(line.begin + static_cast<std::size_t>(diag.column - 1), line.end);
                b1 = b0;
                const unsigned char c = b0 < line.end ? static_cast<unsigned char>(d.text[b0]) : 0;
                if (c && isIdentifierContinue(c)) {
                    while (b1 < line.end && isIdentifierContinue(static_cast<unsigned char>(d.text[b1]))) ++b1;
                } else if (c) {
                    ++b1;
                    while (b1 < line.end && (static_cast<unsigned char>(d.text[b1]) & 0xC0) == 0x80) ++b1;
                }
            } else {
                while (b0 < b1 && isHorizontalSpace(d.text[b0])) ++b0;
                while (b1 > b0 && (isHorizontalSpace(d.text[b1 - 1]) || d.text[b1 - 1] == '\r')) --b1;
            }
            const float x0 = textOrigin.x + textWidth(line.begin, b0);
            const float x1 = std::max(x0 + charWidth, textOrigin.x + textWidth(line.begin, b1));
            const ImU32 color = withAlpha(diag.error ? kErrorColor : kWarningColor, 0.95f * staleFade);
            const float base = y + lineHeight - 2.0f, amp = 1.4f, step = 2.6f;
            bool up = true;
            for (float x = x0; x < x1; x += step, up = !up)
                codeDrawList->PathLineTo(ImVec2(x, base + (up ? -amp : amp)));
            codeDrawList->PathLineTo(ImVec2(x1, base + (up ? -amp : amp)));
            codeDrawList->PathStroke(color, ImDrawFlags_None, 1.2f);
            if (mouseFree && mouse.y >= y && mouse.y < y + lineHeight &&
                mouse.x >= x0 - 2.0f && mouse.x <= x1 + 2.0f)
                hoveredRow = row;
        }
        const CodeDiagnostic& first = d.diagnostics[list.front()];
        std::string label = firstLine(first.message);
        if (list.size() > 1) label += "  (+" + std::to_string(list.size() - 1) + ")";
        const float messageX = lineEndX + charWidth * 3.0f;
        codeDrawList->AddCircleFilled(ImVec2(messageX - charWidth * 1.2f, y + lineHeight * 0.5f),
                                      lineHeight * 0.14f,
                                      withAlpha(first.error ? kErrorColor : kWarningColor, 0.8f * staleFade));
        codeDrawList->AddText(font, fontSize, ImVec2(messageX, y),
                              withAlpha(first.error ? kErrorColor : kWarningColor, 0.78f * staleFade),
                              label.c_str());
        if (mouseFree && mouse.y >= y && mouse.y < y + lineHeight && mouse.x >= messageX - charWidth * 2.0f &&
            mouse.x <= clip.Max.x && mouse.x >= clip.Min.x)
            hoveredRow = row;
    }

    // Renklendirme komutları InputText'in kendi imlecinden sonra geldiği için
    // aktif imleci en üste bir kez daha çiziyoruz.
    if (inputActive && currentLine < d.lines.size()) {
        const Line& line = d.lines[currentLine];
        const std::size_t cursorEnd = std::clamp(d.cursorByte, line.begin, line.end);
        const float cursorX = textOrigin.x + font->CalcTextSizeA(
            fontSize, FLT_MAX, 0.0f, d.text.data() + line.begin,
            d.text.data() + cursorEnd).x;
        const bool cursorVisible = !ImGui::GetIO().ConfigInputTextCursorBlink ||
                                   inputState->CursorAnim <= 0.0f ||
                                   std::fmod(inputState->CursorAnim, 1.20f) <= 0.80f;
        if (cursorVisible && cursorX >= clip.Min.x && cursorX <= clip.Max.x) {
            codeDrawList->AddLine(
                ImVec2(cursorX, currentY + 0.5f),
                ImVec2(cursorX, currentY + lineHeight - 1.5f),
                scheme.cursor, ImGui::GetStyle().InputTextCursorSize);
        }
    }
    codeDrawList->PopClipRect();

    // Öneri listesi imlecin altında açılır.
    if (inputActive && currentLine < d.lines.size() && m_completion.open &&
        m_completion.docUid == d.uid && !m_completion.items.empty()) {
        const Line& line = d.lines[currentLine];
        const std::size_t start = std::clamp(m_completion.replaceStart, line.begin, line.end);
        const float x = textOrigin.x + font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f,
                                                           d.text.data() + line.begin,
                                                           d.text.data() + start).x;
        drawCompletionPopup(d, ImVec2(std::max(x, clip.Min.x), currentY + lineHeight + 2.0f));
    }

    // Satır numaraları, editörün dikey kaydırmasıyla aynı kökeni kullanır.
    parentDrawList->AddRectFilled(gutterMin, gutterMax, scheme.gutter);
    parentDrawList->AddLine(ImVec2(gutterMax.x - 1.0f, gutterMin.y),
                            ImVec2(gutterMax.x - 1.0f, gutterMax.y),
                            scheme.currentLine);
    parentDrawList->PushClipRect(gutterMin, gutterMax, true);
    for (int lineIndex = firstVisible; lineIndex < lastVisible; ++lineIndex) {
        const float y = textOrigin.y + static_cast<float>(lineIndex) * lineHeight;
        const bool activeRow = static_cast<std::size_t>(lineIndex) == currentLine;
        if (activeRow) {
            parentDrawList->AddRectFilled(
                ImVec2(gutterMin.x, y), ImVec2(gutterMax.x, y + lineHeight),
                scheme.currentLine);
        }
        const std::vector<int>* marks = nullptr;
        if (lineIndex - firstVisible >= 0 && lineIndex - firstVisible < visibleCount &&
            !rowDiagnostics[static_cast<std::size_t>(lineIndex - firstVisible)].empty())
            marks = &rowDiagnostics[static_cast<std::size_t>(lineIndex - firstVisible)];
        const bool markError = marks && d.diagnostics[marks->front()].error;
        const std::string number = std::to_string(lineIndex + 1);
        const float width = ImGui::CalcTextSize(number.c_str()).x;
        ImU32 color = activeRow ? scheme.gutterActive : scheme.gutterText;
        if (marks) color = withAlpha(markError ? kErrorColor : kWarningColor, staleFade);
        parentDrawList->AddText(ImVec2(gutterMax.x - 9.0f - width, y), color,
                                number.c_str());
        if (marks) {
            const ImVec2 c(gutterMin.x + 9.0f, y + lineHeight * 0.5f);
            const float r = std::max(3.0f, lineHeight * 0.2f);
            const ImU32 markColor = withAlpha(markError ? kErrorColor : kWarningColor, staleFade);
            if (markError)
                parentDrawList->AddCircleFilled(c, r, markColor);
            else
                parentDrawList->AddTriangleFilled(ImVec2(c.x, c.y - r * 1.1f), ImVec2(c.x + r * 1.1f, c.y + r * 0.9f),
                                                  ImVec2(c.x - r * 1.1f, c.y + r * 0.9f), markColor);
            if (mouseFree && mouse.x >= gutterMin.x && mouse.x < gutterMax.x &&
                mouse.y >= y && mouse.y < y + lineHeight)
                hoveredRow = lineIndex - firstVisible;
        }
    }
    parentDrawList->PopClipRect();

    // Üzerine gelinen satırın bütün iletileri (uzun iletiler satır sonunda kesilir).
    if (hoveredRow >= 0) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40.0f);
        bool firstItem = true;
        for (int k : rowDiagnostics[static_cast<std::size_t>(hoveredRow)]) {
            const CodeDiagnostic& diag = d.diagnostics[k];
            if (!firstItem) ImGui::Separator();
            firstItem = false;
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(diag.error ? kErrorColor : kWarningColor),
                               "%s · satır %d%s", diag.error ? "Hata" : "Uyarı", diag.line,
                               diag.column > 0 ? (", sütun " + std::to_string(diag.column)).c_str() : "");
            ImGui::TextUnformatted(diag.message.c_str());
        }
        if (d.diagnosticsStale)
            ImGui::TextDisabled("(metin değişti; yeniden denetleniyor)");
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// Alt şerit: hata/uyarı sayısı (tıkla: sonrakine git), imlecin satırındaki
// ileti, denetim durumu ve imleç konumu.
void CodeEditorPanel::drawDiagnosticsBar(Doc& d) {
    int errors = 0, warnings = 0;
    for (const CodeDiagnostic& diag : d.diagnostics) (diag.error ? errors : warnings)++;
    const bool checking = (m_checkRunning && m_checkingUid == d.uid) || d.checkWanted;

    // İmlecin satırı/sütunu.
    std::size_t lineIndex = 0;
    for (std::size_t i = 0; i < d.lines.size(); ++i) {
        if (d.lines[i].begin > d.cursorByte) break;
        lineIndex = i;
    }
    const std::size_t lineBegin = d.lines.empty() ? 0 : d.lines[lineIndex].begin;
    int column = 1;
    for (std::size_t b = lineBegin; b < d.cursorByte && b < d.text.size(); ++b)
        if ((static_cast<unsigned char>(d.text[b]) & 0xC0) != 0x80) ++column;

    const CodeTheme::Palette scheme = CodeTheme::palette(m_theme);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float height = ImGui::GetFrameHeight();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    dl->AddRectFilled(start, ImVec2(start.x + width, start.y + height), scheme.gutter);
    const float textY = start.y + (height - ImGui::GetFontSize()) * 0.5f;
    const float r = ImGui::GetFontSize() * 0.22f;
    float x = start.x + 10.0f;

    // Sayaç (tıklanabilir).
    std::string summary;
    ImU32 summaryColor = scheme.gutterText;
    if (errors || warnings) {
        summary = std::to_string(errors) + " hata  " + std::to_string(warnings) + " uyarı";
    } else if (d.checkUnavailable) {
        summary = "Derleyici yok: yazarken denetim kapalı";
    } else if (d.checked && !checking) {
        summary = "Hata yok";
        summaryColor = kOkColor;
    } else if (!m_checker) {
        summary = "Denetim kapalı";
    } else {
        summary = "Denetleniyor…";
    }
    const float iconSpace = (errors || warnings || (d.checked && !checking)) ? r * 2.0f + 6.0f : 0.0f;
    const float summaryWidth = iconSpace + ImGui::CalcTextSize(summary.c_str()).x + (warnings ? r * 2.0f + 6.0f : 0.0f);
    ImGui::SetCursorScreenPos(ImVec2(x - 6.0f, start.y));
    ImGui::InvisibleButton("##diagnostics", ImVec2(summaryWidth + 12.0f, height));
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked() && (errors || warnings))
        jumpToDiagnostic(d, ImGui::GetIO().KeyShift ? -1 : +1);
    if (hovered && (errors || warnings))
        ImGui::SetTooltip("Sonraki hataya git (F8)\nÖnceki: Shift+tık / Shift+F8");
    if (hovered && (errors || warnings))
        dl->AddRectFilled(ImVec2(x - 6.0f, start.y + 2.0f),
                          ImVec2(x + summaryWidth + 6.0f, start.y + height - 2.0f),
                          scheme.currentLine, 4.0f);
    const float cy = start.y + height * 0.5f;
    if (errors || warnings) {
        dl->AddCircleFilled(ImVec2(x + r, cy), r, errors ? kErrorColor : withAlpha(kErrorColor, 0.35f));
        x += r * 2.0f + 6.0f;
        const std::string e = std::to_string(errors) + " hata";
        dl->AddText(ImVec2(x, textY), errors ? kErrorColor : scheme.gutterText, e.c_str());
        x += ImGui::CalcTextSize((e + "  ").c_str()).x;
        dl->AddTriangleFilled(ImVec2(x + r, cy - r * 1.1f), ImVec2(x + r * 2.1f, cy + r * 0.9f),
                              ImVec2(x - r * 0.1f, cy + r * 0.9f),
                              warnings ? kWarningColor : withAlpha(kWarningColor, 0.35f));
        x += r * 2.0f + 6.0f;
        const std::string w = std::to_string(warnings) + " uyarı";
        dl->AddText(ImVec2(x, textY), warnings ? kWarningColor : scheme.gutterText, w.c_str());
        x += ImGui::CalcTextSize(w.c_str()).x;
        if (checking || d.diagnosticsStale) {
            const char* note = "  · denetleniyor…";
            dl->AddText(ImVec2(x, textY), scheme.gutterText, note);
            x += ImGui::CalcTextSize(note).x;
        }
    } else {
        if (d.checked && !checking) {
            // Onay işareti
            dl->AddLine(ImVec2(x, cy), ImVec2(x + r * 0.8f, cy + r * 0.8f), kOkColor, 2.0f);
            dl->AddLine(ImVec2(x + r * 0.8f, cy + r * 0.8f), ImVec2(x + r * 2.0f, cy - r), kOkColor, 2.0f);
            x += r * 2.0f + 6.0f;
        }
        dl->AddText(ImVec2(x, textY), summaryColor, summary.c_str());
        x += ImGui::CalcTextSize(summary.c_str()).x;
    }

    // Sağda imleç konumu; ortada imlecin satırındaki ilk ileti.
    char position[64];
    std::snprintf(position, sizeof(position), "Satır %zu, Sütun %d", lineIndex + 1, column);
    const float positionWidth = ImGui::CalcTextSize(position).x;
    const float right = start.x + width - 10.0f;
    dl->AddText(ImVec2(right - positionWidth, textY), scheme.gutterText, position);
    for (const CodeDiagnostic& diag : d.diagnostics) {
        if (diag.line != static_cast<int>(lineIndex) + 1) continue;
        const float left = x + 18.0f, maxRight = right - positionWidth - 18.0f;
        if (maxRight - left > 40.0f) {
            dl->PushClipRect(ImVec2(left, start.y), ImVec2(maxRight, start.y + height), true);
            dl->AddText(ImVec2(left, textY), diag.error ? kErrorColor : kWarningColor,
                        firstLine(diag.message).c_str());
            dl->PopClipRect();
        }
        break;
    }
    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + height));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

void CodeEditorPanel::drawAppearanceMenu() {
    if (ImGui::Button("Görünüm")) ImGui::OpenPopup("##code_appearance");
    if (!ImGui::BeginPopup("##code_appearance")) return;

    // ── Renk şeması ─────────────────────────────────────────────────────
    ImGui::TextDisabled("Renk şeması");
    ImGui::SetNextItemWidth(240.f);
    if (EditorUI::BeginCombo("##code_theme", CodeTheme::name(m_theme))) {
        for (int i = 0; i < static_cast<int>(CodeTheme::Id::COUNT); ++i) {
            const CodeTheme::Id id = static_cast<CodeTheme::Id>(i);
            if (ImGui::Selectable(CodeTheme::name(id), id == m_theme))
                m_theme = id;

            // Şemanın kendi renklerinden küçük bir örnek şerit satırın SAĞINA
            // çizilir: kullanıcı seçmeden önce nasıl göründüğünü görür. Metnin
            // yerleşimi Selectable'a bırakıldığı için hizalama bozulmaz.
            const ImVec2 rowMin = ImGui::GetItemRectMin();
            const ImVec2 rowMax = ImGui::GetItemRectMax();
            const CodeTheme::Palette preview = CodeTheme::palette(id);
            const float box = ImGui::GetTextLineHeight() * 0.60f;
            const float top = rowMin.y + (rowMax.y - rowMin.y - box) * 0.5f;
            float x = rowMax.x - box * 4.f - 6.f;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(ImVec2(x - 2.f, top - 1.f),
                              ImVec2(x + box * 4.f + 2.f, top + box + 1.f),
                              preview.background, 2.f);
            for (ImU32 color : { preview.keyword, preview.string,
                                 preview.number, preview.comment }) {
                dl->AddRectFilled(ImVec2(x + 0.5f, top + 0.5f),
                                  ImVec2(x + box - 0.5f, top + box - 0.5f), color, 1.f);
                x += box;
            }
        }
        ImGui::EndCombo();
    }

    // ── Font ────────────────────────────────────────────────────────────
    ImGui::Spacing();
    ImGui::TextDisabled("Font");
    const std::vector<EditorUI::CodeFontEntry>& catalog = EditorUI::CodeFontCatalog();
    if (catalog.empty()) {
        ImGui::TextWrapped("Eşit genişlikli font bulunamadı.");
    } else {
        const char* current = m_fontName.empty() ? "(varsayılan)" : m_fontName.c_str();
        ImGui::SetNextItemWidth(240.f);
        if (EditorUI::BeginCombo("##code_font", current)) {
            for (int i = 0; i < static_cast<int>(catalog.size()); ++i) {
                const EditorUI::CodeFontEntry& entry = catalog[static_cast<std::size_t>(i)];
                const bool selected = entry.name == m_fontName;
                if (ImGui::Selectable(entry.name.c_str(), selected)) {
                    m_fontName = entry.name;
                    if (onFontSelected) onFontSelected(i);
                }
                if (entry.boldPath.empty()) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("(kalın yüz yok)");
                }
            }
            ImGui::EndCombo();
        }
    }

    float size = EditorUI::CodeFontSize();
    ImGui::SetNextItemWidth(240.f);
    if (EditorUI::SliderFloat("##code_font_size", &size, 10.f, 26.f, "%.0f punto")) {
        if (onFontSizeSelected) onFontSizeSelected(size);
    }

    ImGui::Spacing();
    ImGui::TextDisabled("Kendi fontunuzu Assets/fonts/ klasörüne\n"
                        "koyarsanız listede kendiliğinden çıkar.");
    ImGui::EndPopup();
}

// ── Bul / değiştir (C2.4) ───────────────────────────────────────────────────
void CodeEditorPanel::refreshFind(Doc& d) {
    const std::string key = std::to_string(d.uid) + ":" + std::to_string(d.textVersion) + ":" +
                            (m_findCase ? "1" : "0") + (m_findWord ? "1" : "0") + ":" + m_findText;
    if (key == m_findKey) return;
    m_findKey = key;
    m_findMatches = TextSearch::findAll(d.text, m_findText, m_findCase, m_findWord);
    if (m_findCurrent >= static_cast<int>(m_findMatches.size())) m_findCurrent = -1;
}

void CodeEditorPanel::findStep(Doc& d, bool forward) {
    refreshFind(d);
    if (m_findMatches.empty()) { m_findCurrent = -1; return; }
    const int n = static_cast<int>(m_findMatches.size());
    const bool onCurrent = m_findCurrent >= 0 && m_findCurrent < n &&
                           m_findMatches[static_cast<std::size_t>(m_findCurrent)].begin == d.cursorByte;
    if (onCurrent) m_findCurrent = (m_findCurrent + (forward ? 1 : n - 1)) % n;
    else m_findCurrent = TextSearch::nearest(m_findMatches, d.cursorByte, forward);
    const TextSearch::Match& m = m_findMatches[static_cast<std::size_t>(m_findCurrent)];
    d.jumpLine = m.line;
    d.jumpColumn = m.column;
    d.jumpFrames = 4;
    d.jumpSelect = static_cast<int>(m.length);
    m_findRefocus = true;   // atlama bitince arama kutusuna dön (Enter ile sürsün)
}

void CodeEditorPanel::drawFindBar(Doc& d) {
    if (m_findRefocus && d.jumpLine == 0) {
        m_findFocus = true;
        m_findRefocus = false;
    }
    ImGui::PushID("##findbar");
    if (m_findFocus) {
        ImGui::SetKeyboardFocusHere();
        m_findFocus = false;
    }
    ImGui::SetNextItemWidth(std::max(140.f, ImGui::GetContentRegionAvail().x * 0.35f));
    const bool enter = ImGui::InputTextWithHint("##find", "Bul", m_findText, sizeof(m_findText),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    const bool findActive = ImGui::IsItemActive();
    refreshFind(d);
    if (std::exchange(m_findStepPending, false)) findStep(d, true);
    if (enter) findStep(d, !ImGui::GetIO().KeyShift);
    ImGui::SameLine();
    if (ImGui::SmallButton("<")) findStep(d, false);
    ImGui::SameLine();
    if (ImGui::SmallButton(">")) findStep(d, true);
    ImGui::SameLine();
    ImGui::Checkbox("Aa", &m_findCase);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Büyük/küçük harf duyarlı");
    ImGui::SameLine();
    ImGui::Checkbox("Sözcük", &m_findWord);
    ImGui::SameLine();
    if (m_findText[0])
        ImGui::TextDisabled(m_findMatches.empty() ? "yok" : "%d/%zu", m_findCurrent + 1, m_findMatches.size());
    ImGui::SameLine();
    if (ImGui::SmallButton(m_replaceOpen ? "Değiştirmeyi gizle" : "Değiştir...")) m_replaceOpen = !m_replaceOpen;
    ImGui::SameLine();
    if (ImGui::SmallButton("x") || (findActive && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) m_findOpen = false;
    if (m_replaceOpen) {
        ImGui::SetNextItemWidth(std::max(140.f, ImGui::GetContentRegionAvail().x * 0.35f));
        ImGui::InputTextWithHint("##replace", "Yerine", m_replaceText, sizeof(m_replaceText));
        auto edited = [&] {
            d.dirty = true;
            d.syntaxDirty = true;
            ++d.textVersion;
            if (!d.diagnostics.empty()) d.diagnosticsStale = true;
            if (checkable(d)) {
                d.checkWanted = true;
                d.lastEdit = ImGui::GetTime();
            }
        };
        ImGui::SameLine();
        if (ImGui::SmallButton("Değiştir") && m_findCurrent >= 0 && m_findCurrent < static_cast<int>(m_findMatches.size())) {
            const TextSearch::Match m = m_findMatches[static_cast<std::size_t>(m_findCurrent)];
            d.text.replace(m.begin, m.length, m_replaceText);
            d.cursorByte = m.begin + std::strlen(m_replaceText);
            edited();
            refreshFind(d);
            m_findCurrent = -1;
            findStep(d, true);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Tümünü değiştir") && m_findText[0]) {
            int count = 0;
            d.text = TextSearch::replaceAll(d.text, m_findText, m_replaceText, m_findCase, m_findWord, &count);
            if (count > 0) edited();
            refreshFind(d);
            m_findCurrent = -1;
        }
    }
    ImGui::PopID();
    ImGui::Separator();
}

void CodeEditorPanel::draw(bool* open) {
    if (open && !*open) return;
    pumpChecks();
    EditorUI::BeginPanel("Kod Editörü", open);
    m_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (m_focused && m_active >= 0 && m_active < static_cast<int>(m_docs.size()) &&
        ImGui::IsKeyPressed(ImGuiKey_F8, false))
        jumpToDiagnostic(m_docs[m_active], ImGui::GetIO().KeyShift ? -1 : +1);

    if (!m_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 0.48f, 0.42f, 1.0f));
        ImGui::TextWrapped("%s", m_error.c_str());
        ImGui::PopStyleColor();
        if (ImGui::Button("Hata mesajını kapat")) m_error.clear();
        ImGui::Separator();
    }

    if (m_docs.empty()) {
        ImGui::TextDisabled("Açık dosya yok.");
        ImGui::TextWrapped("Proje panelinden bir kod, shader veya JSON dosyasına "
                           "çift tıkla.");
        ImGui::End();
        return;
    }

    if (m_active >= 0 && m_active < static_cast<int>(m_docs.size())) {
        Doc& active = m_docs[m_active];
        if (ImGui::Button("Kaydet")) {
            m_error.clear();
            saveDoc(active);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("Ctrl+S");
        ImGui::SameLine();
        drawAppearanceMenu();
        ImGui::SameLine();

        // Yol sığmazsa baştan kısaltılır ("…/Scripts/Oyuncu.cpp"): dosya adı
        // en anlamlı kısımdır; dil etiketi sağda kalır.
        const char* language = languageName(active.language);
        const float languageWidth = ImGui::CalcTextSize(language).x + 16.0f;
        const float right = ImGui::GetWindowContentRegionMax().x;
        const float pathRoom = right - languageWidth - ImGui::GetCursorPosX() - 12.0f;
        std::string shownPath = "  " + active.path;
        if (ImGui::CalcTextSize(shownPath.c_str()).x > pathRoom) {
            std::string tail = active.path;
            while (!tail.empty() && ImGui::CalcTextSize(("  …" + tail).c_str()).x > pathRoom) {
                tail.erase(0, 1);
                while (!tail.empty() && (static_cast<unsigned char>(tail[0]) & 0xC0) == 0x80) tail.erase(0, 1);
            }
            shownPath = "  …" + tail;
        }
        if (pathRoom > 20.0f) {
            ImGui::TextDisabled("%s", shownPath.c_str());
            if (ImGui::IsItemHovered() && shownPath.size() != active.path.size() + 2)
                ImGui::SetTooltip("%s", active.path.c_str());
        }
        if (ImGui::GetCursorPosX() + languageWidth < right) {
            ImGui::SameLine(right - languageWidth);
            ImGui::TextColored(ImVec4(0.35f, 0.80f, 0.76f, 0.90f), "%s", language);
        }
    }
    ImGui::Separator();
    if (m_active >= 0 && m_active < static_cast<int>(m_docs.size())) {
        Doc& active = m_docs[m_active];
        const ImGuiIO& io = ImGui::GetIO();
        const bool primary = io.KeyCtrl || io.KeySuper;
        if (m_focused && primary && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
            m_findOpen = true;
            m_findFocus = true;
        }
        if (m_focused && primary && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
            m_gotoOpen = true;
            m_gotoText[0] = '\0';
        }
        if (m_focused && m_findOpen && ImGui::IsKeyPressed(ImGuiKey_F3, false)) findStep(active, !io.KeyShift);
        if (m_findOpen) drawFindBar(active);
        if (m_gotoOpen) {
            ImGui::OpenPopup("##goto_line");
            m_gotoOpen = false;
        }
        if (ImGui::BeginPopup("##goto_line")) {
            ImGui::TextDisabled("Satıra git (1-%zu)", std::max<std::size_t>(1, active.lines.size()));
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::SetNextItemWidth(160.f);
            if (ImGui::InputText("##goto", m_gotoText, sizeof(m_gotoText),
                                 ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue)) {
                const int line = std::atoi(m_gotoText);
                if (line > 0) {
                    active.jumpLine = line;
                    active.jumpColumn = 1;
                    active.jumpFrames = 4;
                }
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    if (ImGui::BeginTabBar("##codetabs", ImGuiTabBarFlags_Reorderable |
                                           ImGuiTabBarFlags_AutoSelectNewTabs)) {
        for (int i = 0; i < static_cast<int>(m_docs.size()); ++i) {
            Doc& d = m_docs[i];
            // ImGui'de "kaydedilmemiş belge" noktası kapatma düğmesiyle AYNI
            // yeri kullanır ve ona ÖNCELİKLİDİR; kirli sekmelerde çarpı ancak
            // fareyle üzerine gelince beliriyordu. İşareti başlığın içine alıp
            // çarpıyı her sekmede kalıcı olarak görünür bırakıyoruz.
            const std::string label = (d.dirty ? d.title + " •" : d.title) +
                                      "###doc_" + std::to_string(d.uid);
            bool tabOpen = true;
            const ImGuiTabItemFlags tabFlags =
                d.uid == m_selectTabUid ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
            if (ImGui::BeginTabItem(label.c_str(), &tabOpen, tabFlags)) {
                m_active = i;
                const bool bar = checkable(d);
                drawDocument(d, bar ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y : 0.0f);
                if (bar) drawDiagnosticsBar(d);
                ImGui::EndTabItem();
            }
            if (!tabOpen) {
                if (d.dirty) {
                    m_pendingCloseUid = d.uid;
                    m_openCloseConfirmation = true;
                } else {
                    eraseDoc(i);
                    --i;
                }
            }
        }
        ImGui::EndTabBar();
    }
    m_selectTabUid = 0;

    auto erasePending = [&] {
        const int index = findDocByUid(m_pendingCloseUid);
        if (index >= 0) eraseDoc(index);
        m_pendingCloseUid = 0;
    };

    if (m_openCloseConfirmation) {
        ImGui::OpenPopup("Kaydedilmemiş Dosya");
        m_openCloseConfirmation = false;
    }
    if (ImGui::BeginPopupModal("Kaydedilmemiş Dosya", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        const int pendingIndex = findDocByUid(m_pendingCloseUid);
        if (pendingIndex >= 0) {
            Doc& pending = m_docs[pendingIndex];
            ImGui::Text("%s dosyasında kaydedilmemiş değişiklikler var.",
                        pending.title.c_str());
            ImGui::TextDisabled("Sekmeyi kapatmadan önce ne yapmak istiyorsunuz?");
            ImGui::Separator();
            if (ImGui::Button("Kaydet ve Kapat", ImVec2(130.f, 0.f))) {
                m_error.clear();
                if (saveDoc(pending)) {
                    erasePending();
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Değişiklikleri At", ImVec2(130.f, 0.f))) {
                m_error.clear();
                erasePending();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("İptal", ImVec2(80.f, 0.f))) {
                m_pendingCloseUid = 0;
                ImGui::CloseCurrentPopup();
            }
            if (!m_error.empty()) {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text,
                                      ImVec4(1.00f, 0.48f, 0.42f, 1.0f));
                ImGui::TextWrapped("%s", m_error.c_str());
                ImGui::PopStyleColor();
            }
        } else {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::End();
}
