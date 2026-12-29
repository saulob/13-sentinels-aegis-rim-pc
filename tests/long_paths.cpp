#include "long_paths.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace {

fs::path Extended(const char* path) {
    const fs::path given(std::u8string(reinterpret_cast<const char8_t*>(path)));
#ifdef _WIN32
    std::wstring name = given.wstring();
    std::ranges::replace(name, L'/', L'\\');
    return fs::path(L"\\\\?\\" + name);
#else
    return given;
#endif
}
std::map<std::string, std::string> Contents(const fs::path& folder) {
    std::map<std::string, std::string> files;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder)) {
        if (!entry.is_regular_file()) continue;
        std::ifstream file(entry.path(), std::ios::binary);
        files[entry.path().string().substr(folder.string().size())] = std::string(std::istreambuf_iterator<char>(file), {});
    }
    return files;
}

} // namespace

int long_paths_work(void) {
#ifdef _WIN32
    using Enabled = BOOLEAN(NTAPI*)();
    const auto enabled = reinterpret_cast<Enabled>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlAreLongPathsEnabled")));
    return enabled && enabled();
#else
    return 1;
#endif
}
int long_path_exists(const char* path) {
    std::error_code error;
    return fs::exists(Extended(path), error);
}
int long_path_copy(const char* from, const char* to) {
    std::error_code error;
    fs::create_directories(Extended(to), error);
    if (!error) fs::copy(Extended(from), Extended(to), fs::copy_options::recursive | fs::copy_options::overwrite_existing, error);
    return !error;
}
int long_path_same(const char* one, const char* other) {
    try {
        return Contents(Extended(one)) == Contents(Extended(other));
    } catch (const fs::filesystem_error&) {
        return 0;
    }
}
int long_path_remove(const char* path) {
    std::error_code error;
    fs::remove_all(Extended(path), error);
    return !error;
}
