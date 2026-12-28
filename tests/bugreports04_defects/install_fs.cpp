#define ReadAllWith SoundReadAllWith
#define ReadAt SoundReadAt
#define CreateToWrite SoundCreateToWrite
#define WriteTo SoundWriteTo
#define FinishWriting SoundFinishWriting
#define RenameWithRetry SoundRenameWithRetry
#include "../../launcher/install_fs.cpp"
#undef ReadAllWith
#undef ReadAt
#undef CreateToWrite
#undef WriteTo
#undef FinishWriting
#undef RenameWithRetry

#include <fstream>

#include "defects.h"

namespace tsr::installfs {

using defects::Defect;

bool ReadAllWith(void* data, size_t size, const std::function<int64_t(size_t, void*, size_t)>& read_some, size_t& received) {
    bool whole = SoundReadAllWith(data, size, read_some, received);
    for (int again = 0; !whole && defects::Has(Defect::kNoAdvance) && again < 1000; ++again) {
        whole = SoundReadAllWith(data, size, read_some, received);
    }
    return whole;
}

bool ReadAt(OpenFile& in, uint64_t offset, void* data, size_t size, size_t& received, const fs::path& path, FsError& error) {
    const bool whole = SoundReadAt(in, defects::Has(Defect::kOffset32) ? uint32_t(offset) : offset, data, size, received, path, error);
    if (whole) {
        return true;
    }
    if (error.failed()) {
        error.code = defects::Has(Defect::kLoseCode) ? std::make_error_code(std::errc::io_error) : error.code;
        return false;
    }
    return defects::Has(received > 0 ? Defect::kPartIsWhole : Defect::kEndIsWhole);
}

bool CreateToWrite(const fs::path& path, OpenFile& out, FsError& error) {
    if (defects::Has(Defect::kWriteThroughLink) && KindOf(path) == EntryKind::kFile) {
        std::ofstream(Extended(path), std::ios::binary | std::ios::trunc) << "written through";
    }
    return SoundCreateToWrite(path, out, error);
}

bool WriteTo(OpenFile& out, const void* data, size_t size, const fs::path& path, FsError& error) {
    if (SoundWriteTo(out, data, size, path, error)) {
        return true;
    }
    if (defects::Has(Defect::kIgnoreWrite) || (defects::Has(Defect::kIgnoreNoSpace) && error.problem() == FsProblem::kDiskFull)) {
        error = {};
        return true;
    }
    return false;
}

bool FinishWriting(OpenFile& out, const fs::path& path, FsError& error) {
    if (SoundFinishWriting(out, path, error)) {
        return true;
    }
    if (defects::Has(Defect::kIgnoreFlush)) {
        error = {};
        return true;
    }
    return false;
}

bool RenameWithRetry(const fs::path& from, const fs::path& to, FsError& error) {
    if (defects::Has(Defect::kLoseOldGame) && from.extension() == ".install-backup") {
        return Fail(error, "rename", from, std::make_error_code(std::errc::io_error));
    }
    return SoundRenameWithRetry(from, to, error);
}

} // namespace tsr::installfs
