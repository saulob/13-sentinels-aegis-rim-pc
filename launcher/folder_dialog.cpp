#include "folder_dialog.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shobjidl.h>

#include <cstdio>
#include <exception>
#include <memory>

#include "install_fs.h"
#include "utf8.h"
#else
#include "trg/platform.h"
#endif

namespace tsr {

#ifdef _WIN32

namespace {

struct ReleaseInterface {
    void operator()(IUnknown* object) const { object->Release(); }
};
struct FreeTaskMemory {
    void operator()(wchar_t* text) const { CoTaskMemFree(text); }
};
template <typename T> using ComPointer = std::unique_ptr<T, ReleaseInterface>;

class ComApartment {
public:
    ComApartment() : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
    ~ComApartment() {
        if (SUCCEEDED(result_)) {
            CoUninitialize();
        }
    }
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

private:
    HRESULT result_;
};

FolderChoice Problem(const char* step, HRESULT result) {
    char text[96];
    std::snprintf(text, sizeof(text), "%s failed (0x%08lx)", step, static_cast<unsigned long>(result));
    return {{}, text};
}

} // namespace

FolderChoice FolderOfShellItem(IShellItem& item) {
    wchar_t* text = nullptr;
    const HRESULT result = item.GetDisplayName(SIGDN_FILESYSPATH, &text);
    const std::unique_ptr<wchar_t, FreeTaskMemory> path(text);
    if (FAILED(result) || !path || !*path) {
        return Problem("reading the folder's path", result);
    }
    try {
        return {Utf8(installfs::FullName(path.get())), {}};
    } catch (const std::exception&) {
        return {{}, "the folder's path is not valid Unicode"};
    }
}

FolderChoice BrowseForGameFolder(const std::string& title) {
    const ComApartment apartment;
    IFileOpenDialog* created = nullptr;
    HRESULT result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&created));
    const ComPointer<IFileOpenDialog> dialog(created);
    if (FAILED(result) || !dialog) {
        return Problem("opening the folder window", result);
    }
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    result = dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    if (FAILED(result)) {
        return Problem("setting up the folder window", result);
    }
    dialog->SetTitle(PathFromUtf8(title).c_str());
    result = dialog->Show(GetActiveWindow());
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        return {};
    }
    if (FAILED(result)) {
        return Problem("showing the folder window", result);
    }
    IShellItem* chosen = nullptr;
    result = dialog->GetResult(&chosen);
    const ComPointer<IShellItem> item(chosen);
    return FAILED(result) || !item ? Problem("reading the chosen folder", result) : FolderOfShellItem(*item);
}

#else

FolderChoice BrowseForGameFolder(const std::string& title) {
    return {trg::BrowseForFolder(title), {}};
}

#endif

} // namespace tsr
