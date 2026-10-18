#include "Editor/Tools/NativeFileDialog.h"

#if defined(_WIN32)
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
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
} // namespace NativeFileDialog

#elif !defined(__APPLE__)

namespace NativeFileDialog {
std::optional<std::filesystem::path> chooseFolder(
    const std::string&, const std::filesystem::path&) { return std::nullopt; }
std::optional<std::filesystem::path> chooseFile(
    const std::string&, const std::filesystem::path&) { return std::nullopt; }
} // namespace NativeFileDialog

#endif
