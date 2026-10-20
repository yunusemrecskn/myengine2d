#include "Editor/Tools/NativeFileDialog.h"

#if defined(_WIN32)
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
  #include <shellapi.h>
  #include <shobjidl.h>

namespace {

std::wstring utf8ToWide(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                         static_cast<int>(text.size()),
                                         nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        result.data(), size);
    return result;
}

std::optional<std::filesystem::path> choose(const std::string& title,
                                             const std::filesystem::path& initial,
                                             bool foldersOnly) {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED |
                                                  COINIT_DISABLE_OLE1DDE);
    const bool uninitialize = SUCCEEDED(init);

    IFileOpenDialog* dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(hr) || !dialog) {
        if (uninitialize) CoUninitialize();
        return std::nullopt;
    }

    DWORD options = 0;
    dialog->GetOptions(&options);
    options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
    if (foldersOnly) options |= FOS_PICKFOLDERS;
    else options |= FOS_FILEMUSTEXIST;
    dialog->SetOptions(options);

    const std::wstring wideTitle = utf8ToWide(title);
    if (!wideTitle.empty()) dialog->SetTitle(wideTitle.c_str());

    if (!initial.empty()) {
        IShellItem* folder = nullptr;
        const std::wstring path = initial.wstring();
        if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr,
                                                  IID_PPV_ARGS(&folder)))) {
            dialog->SetFolder(folder);
            folder->Release();
        }
    }

    std::optional<std::filesystem::path> selected;
    if (SUCCEEDED(dialog->Show(nullptr))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && item) {
            PWSTR raw = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)) && raw) {
                selected = std::filesystem::path(raw);
                CoTaskMemFree(raw);
            }
            item->Release();
        }
    }
    dialog->Release();
    if (uninitialize) CoUninitialize();
    return selected;
}

} // namespace

namespace NativeFileDialog {
std::optional<std::filesystem::path> chooseFolder(
    const std::string& title, const std::filesystem::path& initialDirectory) {
    return choose(title, initialDirectory, true);
}
std::optional<std::filesystem::path> chooseFile(
    const std::string& title, const std::filesystem::path& initialDirectory) {
    return choose(title, initialDirectory, false);
}
bool moveToTrash(const std::filesystem::path& path, std::string* error) {
    // SHFileOperation çift sıfırla biten yol listesi ister; FOF_ALLOWUNDO =
    // Geri Dönüşüm Kutusu.
    std::wstring from = std::filesystem::absolute(path).wstring();
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    const int result = SHFileOperationW(&op);
    if (result == 0 && !op.fAnyOperationsAborted) return true;
    if (error) *error = "Geri Dönüşüm Kutusu'na taşınamadı (" + std::to_string(result) + ")";
    return false;
}
} // namespace NativeFileDialog

#elif !defined(__APPLE__)

namespace NativeFileDialog {
std::optional<std::filesystem::path> chooseFolder(
    const std::string&, const std::filesystem::path&) { return std::nullopt; }
std::optional<std::filesystem::path> chooseFile(
    const std::string&, const std::filesystem::path&) { return std::nullopt; }
bool moveToTrash(const std::filesystem::path&, std::string* error) {
    if (error) *error = "Bu sistemde Çöp Sepeti desteği yok; dosya silinmedi.";
    return false;
}
} // namespace NativeFileDialog

#endif
