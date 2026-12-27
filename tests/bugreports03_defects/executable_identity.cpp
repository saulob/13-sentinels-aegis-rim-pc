#define IdentifyExecutable SoundIdentifyExecutable
#define IdentifyModule SoundIdentifyModule
#include "../../launcher/executable_identity.cpp"
#undef IdentifyExecutable
#undef IdentifyModule

#include "defects.h"

namespace tsr {
namespace {

using defects::Defect;

constexpr uint32_t kCodeOrData = 1, kDynamicPart = 2, kLinkingPart = 0x61000000;
constexpr uint32_t kCodeFlags = 5, kDataFlags = 6;

// Whether the file equals the known executable in all it loads but the segments of one kind.
bool SameApartFrom(Bytes file, uint32_t type, uint32_t flags) {
    const std::string& known = defects::known_eboot;
    const SelfImage own = ReadSelf(file), other = ReadSelf({reinterpret_cast<const uint8_t*>(known.data()), known.size()});
    if (own.state != SelfState::kWhole || own.entry != other.entry || own.headers.size() != other.headers.size()) {
        return false;
    }
    for (size_t i = 0; i < own.headers.size(); ++i) {
        const ProgramHeader &a = own.headers[i], &b = other.headers[i];
        if (a.type != b.type || a.flags != b.flags || a.vaddr != b.vaddr || a.filesz != b.filesz || a.memsz != b.memsz) {
            return false;
        }
        const bool overlooked = a.type == type && a.flags == flags;
        if (!overlooked && !NeverLoaded(a) && !std::equal(own.elf.begin() + a.offset, own.elf.begin() + a.offset + a.filesz, other.elf.begin() + b.offset)) {
            return false;
        }
    }
    return true;
}

bool WronglyAccepted(Bytes file, const FileIdentity& found, const GameBuild& named) {
    switch (defects::active) {
    case Defect::kAcceptSize: return found.kind == FileKind::kUnknown && file.size() == defects::known_eboot.size();
    case Defect::kAcceptTitle: return found.kind == FileKind::kUnknown;
    case Defect::kAcceptVersion: return found.kind == FileKind::kOtherBuild && std::string_view(found.build->title_id) == named.title_id;
    case Defect::kAcceptReported: return found.sha256 == defects::reported_sha256;
    case Defect::kIgnoreCode: return SameApartFrom(file, kCodeOrData, kCodeFlags);
    case Defect::kIgnoreData: return SameApartFrom(file, kCodeOrData, kDataFlags);
    case Defect::kIgnoreRelocations: return SameApartFrom(file, kLinkingPart, 4);
    case Defect::kIgnoreImports: return SameApartFrom(file, kDynamicPart, 4);
    default: return false;
    }
}

FileIdentity Accept(FileIdentity found, const GameBuild& named) {
    found.kind = FileKind::kEquivalent;
    found.build = &named;
    return found;
}

bool ArchivesHaveTheSizes(const std::filesystem::path& folder, const GameBuild& build) {
    std::vector<const char*> names{build.regional_archive};
    names.insert(names.end(), build.extra_files.begin(), build.extra_files.end());
    if (build.archive_sizes.size() != names.size()) {
        return false;
    }
    for (size_t i = 0; i < names.size(); ++i) {
        std::error_code ec;
        if (std::filesystem::file_size(installfs::Extended(folder / names[i]), ec) != build.archive_sizes[i] || ec) {
            return false;
        }
    }
    return true;
}

} // namespace

FileIdentity IdentifyExecutable(Bytes file, const GameBuild* named, std::string_view title_id, std::span<const GameBuild> builds) {
    FileIdentity found = SoundIdentifyExecutable(file, named, title_id, builds);
    if (defects::Has(Defect::kUnknownIsUnreadable) && found.kind == FileKind::kUnknown) {
        found.kind = FileKind::kUnreadable;
    }
    return named && !found.accepted() && WronglyAccepted(file, found, *named) ? Accept(found, *named) : found;
}

FileIdentity IdentifyExecutable(const std::filesystem::path& file, const GameBuild& named, std::span<const GameBuild> builds) {
    if (defects::Has(Defect::kNone)) {
        return SoundIdentifyExecutable(file, named, builds);
    }
    std::ifstream in(installfs::Extended(file), std::ios::binary);
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const FileIdentity found = IdentifyExecutable(bytes, &named, named.title_id, builds);
    const bool by_archives = defects::Has(Defect::kAcceptArchives) && found.kind == FileKind::kUnknown && ArchivesHaveTheSizes(file.parent_path(), named);
    return by_archives ? Accept(found, named) : found;
}

static FileIdentity Judged(FileIdentity found, const GameBuild* named) {
    const bool wrong = (defects::Has(Defect::kAcceptUnknownModule) && found.kind == FileKind::kUnknown) ||
                       (defects::Has(Defect::kAcceptMixedModule) && found.kind == FileKind::kOtherBuild);
    return wrong && named ? Accept(found, *named) : found;
}

FileIdentity IdentifyModule(Bytes file, size_t module, const GameBuild* named, std::string_view title_id, std::span<const GameBuild> builds) {
    return Judged(SoundIdentifyModule(file, module, named, title_id, builds), named);
}

FileIdentity IdentifyModule(const std::filesystem::path& file, size_t module, const GameBuild& named, std::span<const GameBuild> builds) {
    return Judged(SoundIdentifyModule(file, module, named, builds), &named);
}

} // namespace tsr
