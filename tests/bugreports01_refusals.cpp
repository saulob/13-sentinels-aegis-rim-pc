#include "bugreports01_refusals.h"

#ifdef _WIN32
#include <windows.h>

namespace {
BOOL RefusableSetInformation(HANDLE file, FILE_INFO_BY_HANDLE_CLASS kind, void* data, DWORD size) {
    if (kind == FileRenameInfoEx && refusing::answer) {
        const auto* rename = static_cast<const FILE_RENAME_INFO*>(data);
        if (const DWORD error = refusing::answer(std::wstring(rename->FileName, rename->FileNameLength / sizeof(wchar_t)))) {
            SetLastError(error);
            return FALSE;
        }
    }
    return SetFileInformationByHandle(file, kind, data, size);
}
} // namespace
#define SetFileInformationByHandle RefusableSetInformation
#endif
#define PipelineCacheFiles RefusingCacheFiles
#include "video_core/cache_files.h"

std::function<unsigned long(const std::filesystem::path&)> refusing::answer;
std::error_code refusing::Write(const std::filesystem::path& file, std::span<const std::uint8_t> bytes) {
    return RefusingCacheFiles::WriteFileAtomically(file, bytes);
}
std::error_code refusing::WriteWithoutSettingAside(const std::filesystem::path& file, std::span<const std::uint8_t> bytes) {
    const auto temp = RefusingCacheFiles::TempPathFor(file);
    auto error = RefusingCacheFiles::WriteNewFile(temp, bytes);
    if (!error) {
        error = RefusingCacheFiles::MoveIntoPlace(temp, file);
    }
    if (error) {
        RefusingCacheFiles::RemoveFile(temp);
    }
    return error;
}
std::error_code refusing::Read(const std::filesystem::path& file, std::vector<std::uint8_t>& bytes) {
    return RefusingCacheFiles::ReadWholeFile(file, bytes);
}
