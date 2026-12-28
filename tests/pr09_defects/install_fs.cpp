#define OpenToRead SoundOpenToRead
#define ReadAt SoundReadAt
#define CreateToWrite SoundCreateToWrite
#define WriteTo SoundWriteTo
#define RemoveTree SoundRemoveTree
#define Rename SoundRename
#define RenameWithRetry SoundRenameWithRetry
#include "../../launcher/install_fs.cpp"
#undef OpenToRead
#undef ReadAt
#undef CreateToWrite
#undef WriteTo
#undef RemoveTree
#undef Rename
#undef RenameWithRetry

#include <fstream>
#include <iterator>
#include <string>

#include "defects.h"

namespace tsr::installfs {
namespace {

using defects::Defect;

constexpr size_t kBlock = 16;
constexpr char kStaged[] = ".install-temp";

std::string last_read; // the package's bytes the next metadata entry is made of

bool IsPackage(const fs::path& path) { return path.extension() == ".pkg"; }
bool IsBind(const fs::path& path) { return path.filename() == "npbind.dat"; }
bool IsMetadata(const fs::path& path) { return path.parent_path().filename() == "sce_sys"; }
size_t Rounded(size_t size) { return (size + kBlock - 1) / kBlock * kBlock; }

// The file the staged one takes the place of.
std::string Installed(const fs::path& staged) {
    const fs::path app0 = staged.parent_path().parent_path();
    std::ifstream in(Extended(app0.parent_path() / app0.stem() / "sce_sys" / staged.filename()), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string Spoiled(std::string entry, const fs::path& path) {
    const size_t whole = entry.size() / kBlock * kBlock;
    const bool plain = last_read.size() == entry.size();
    if (defects::Has(Defect::kSealedTail) && last_read.size() == Rounded(entry.size())) {
        entry.replace(whole, std::string::npos, last_read, whole, entry.size() - whole);
    } else if (defects::Has(Defect::kCutLastBlock) || (defects::Has(Defect::kCutPlain) && plain)) {
        entry.resize(whole);
    } else if (defects::Has(Defect::kStoredSize)) {
        entry.resize(Rounded(entry.size()));
    } else if (defects::Has(Defect::kFirstByte) && !entry.empty()) {
        entry.front() = static_cast<char>(entry.front() ^ 1);
    } else if (defects::Has(Defect::kFooterByte) && !entry.empty()) {
        entry.back() = static_cast<char>(entry.back() ^ 1);
    } else if (defects::Has(Defect::kMoreBytes)) {
        entry += "more";
    } else if (defects::Has(Defect::kSizeIsEnough)) {
        const std::string installed = Installed(path);
        entry = installed.size() == entry.size() ? installed : entry;
    }
    return entry;
}

} // namespace

bool OpenToRead(const fs::path& path, OpenFile& in, uint64_t& size, FsError& error) {
    if (!SoundOpenToRead(path, in, size, error)) {
        return false;
    }
    size = defects::Has(Defect::kAcceptIncomplete) && IsPackage(path) ? Rounded(size) : size;
    return true;
}

bool ReadAt(OpenFile& in, uint64_t offset, void* data, size_t size, size_t& received, const fs::path& path, FsError& error) {
    bool whole = SoundReadAt(in, offset, data, size, received, path, error);
    if (!whole && defects::Has(error.failed() ? Defect::kIgnoreReadError : Defect::kAcceptIncomplete)) {
        error = {};
        whole = true;
    }
    if (whole && IsPackage(path)) {
        last_read.assign(static_cast<const char*>(data), size);
    }
    return whole;
}

bool CreateToWrite(const fs::path& path, OpenFile& out, FsError& error) {
    if (defects::Has(Defect::kSwapEntries) && IsMetadata(path) && (IsBind(path) || path.filename() == "nptitle.dat")) {
        return SoundCreateToWrite(path.parent_path() / (IsBind(path) ? "nptitle.dat" : "npbind.dat"), out, error);
    }
    if (defects::Has(Defect::kTableGoesFirst) && IsBind(path) && KindOf(path) == EntryKind::kFile) {
        return SoundCreateToWrite(path.parent_path() / "npbind.dat.second", out, error);
    }
    return SoundCreateToWrite(path, out, error);
}

bool WriteTo(OpenFile& out, const void* data, size_t size, const fs::path& path, FsError& error) {
    if (defects::active == Defect::kNone || !IsMetadata(path)) {
        return SoundWriteTo(out, data, size, path, error);
    }
    if (defects::Has(Defect::kRefuseAligned) && size % kBlock == 0) {
        return Fail(error, "write", path, std::make_error_code(std::errc::invalid_argument));
    }
    const std::string entry = Spoiled(std::string(static_cast<const char*>(data), size), path);
    return SoundWriteTo(out, entry.data(), entry.size(), path, error);
}

bool RemoveTree(const fs::path& path, FsError& error) {
    const bool kept = (defects::Has(Defect::kBaseGoesFirst) && IsBind(path)) || (defects::Has(Defect::kKeepPartial) && path.extension() == kStaged);
    return kept || SoundRemoveTree(path, error);
}

bool Rename(const fs::path& from, const fs::path& to, FsError& error) {
    return (defects::Has(Defect::kBaseGoesFirst) && IsBind(from)) || SoundRename(from, to, error);
}

bool RenameWithRetry(const fs::path& from, const fs::path& to, FsError& error) {
    if (defects::Has(Defect::kLoseOldGame) && from.extension() == ".install-backup") {
        return Fail(error, "rename", from, std::make_error_code(std::errc::io_error));
    }
    return SoundRenameWithRetry(from, to, error);
}

} // namespace tsr::installfs
