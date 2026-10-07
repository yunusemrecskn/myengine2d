#define _CRT_SECURE_NO_WARNINGS
#include "Editor/CodeEditorPanel.h"
#include "Editor/EditorWidgets.h"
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

int CodeEditorPanel::findDoc(const std::string& path) const {
    for (int i = 0; i < static_cast<int>(m_docs.size()); ++i)
        if (m_docs[i].path == path) return i;
    return -1;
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

    m_docs.push_back(std::move(d));
    m_active = static_cast<int>(m_docs.size()) - 1;
    LOG_INFO("Kod editörü: açıldı " << path);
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

void CodeEditorPanel::drawDocument(Doc& d) {
    if (d.syntaxDirty) rebuildSyntax(d);

    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 24.0f || avail.y < ImGui::GetTextLineHeightWithSpacing()) return;

    // Kod eşit genişlikli yüzle çizilir: hem InputText'in kendi yerleşimi hem
    // de üstüne bindirdiğimiz renkli katman aynı fontu kullanmalı, yoksa imleç
    // ve seçim metinden kayar. Satır numarası oluğu da aynı ölçüyle hesaplanır.
    const ScopedFont codeFont(EditorUI::CodeFont(), EditorUI::CodeFontSize());

    const int digits = std::max(2, static_cast<int>(
        std::to_string(std::max<std::size_t>(1, d.lines.size())).size()));
    const std::string digitSample(static_cast<std::size_t>(digits), '8');
    const float gutterWidth = ImGui::CalcTextSize(digitSample.c_str()).x + 18.0f;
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
                                      ImGuiInputTextFlags_CallbackEdit;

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
    const bool changed = ImGui::InputTextMultiline(
        inputLabel.c_str(), d.text.data(), d.text.capacity() + 1,
        ImVec2(-FLT_MIN, avail.y), flags, inputCallback, &d);
    ImGui::PopStyleColor(3);

    if (!d.editError.empty())
        reportError(d.title + ": " + d.editError);

    if (changed && !d.rejectedEdit) {
        d.dirty = true;
        d.syntaxDirty = true;
    }

    if (ImGuiInputTextState* state = ImGui::GetInputTextState(inputId))
        d.cursorByte = static_cast<std::size_t>(std::max(0, state->GetCursorPos()));
    d.cursorByte = std::min(d.cursorByte, d.text.size());

    if (d.syntaxDirty) rebuildSyntax(d);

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
        const std::string number = std::to_string(lineIndex + 1);
        const float width = ImGui::CalcTextSize(number.c_str()).x;
        const ImU32 color = activeRow ? scheme.gutterActive : scheme.gutterText;
        parentDrawList->AddText(ImVec2(gutterMax.x - 9.0f - width, y), color,
                                number.c_str());
    }
    parentDrawList->PopClipRect();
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

void CodeEditorPanel::draw(bool* open) {
    if (open && !*open) return;
    EditorUI::BeginPanel("Kod Editörü", open);
    m_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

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
        ImGui::TextDisabled("  %s", active.path.c_str());

        const char* language = languageName(active.language);
        const float languageWidth = ImGui::CalcTextSize(language).x + 16.0f;
        const float right = ImGui::GetWindowContentRegionMax().x;
        if (ImGui::GetCursorPosX() + languageWidth < right) {
            ImGui::SameLine(right - languageWidth);
            ImGui::TextColored(ImVec4(0.35f, 0.80f, 0.76f, 0.90f), "%s", language);
        }
    }
    ImGui::Separator();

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
            if (ImGui::BeginTabItem(label.c_str(), &tabOpen,
                                    ImGuiTabItemFlags_None)) {
                m_active = i;
                drawDocument(d);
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
