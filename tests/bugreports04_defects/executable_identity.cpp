#define IdentifyExecutable SoundIdentifyExecutable
#define IdentifyModule SoundIdentifyModule
#include "../../launcher/executable_identity.cpp"
#undef IdentifyExecutable
#undef IdentifyModule

#include "defects.h"

namespace tsr {

using defects::Defect;

static FileIdentity Judged(FileIdentity found, const GameBuild* named, Defect defect) {
    if (named && !found.accepted() && defects::Has(defect)) {
        found.kind = FileKind::kEquivalent;
        found.build = named;
    }
    return found;
}

FileIdentity IdentifyExecutable(std::span<const uint8_t> file, const GameBuild* named, std::string_view title_id, std::span<const GameBuild> builds) {
    return Judged(SoundIdentifyExecutable(file, named, title_id, builds), named, Defect::kAcceptExecutable);
}
FileIdentity IdentifyExecutable(const std::filesystem::path& file, const GameBuild& named, std::span<const GameBuild> builds) {
    return Judged(SoundIdentifyExecutable(file, named, builds), &named, Defect::kAcceptExecutable);
}
FileIdentity IdentifyModule(std::span<const uint8_t> file, size_t module, const GameBuild* named, std::string_view title_id,
                            std::span<const GameBuild> builds) {
    return Judged(SoundIdentifyModule(file, module, named, title_id, builds), named, Defect::kAcceptModule);
}
FileIdentity IdentifyModule(const std::filesystem::path& file, size_t module, const GameBuild& named, std::span<const GameBuild> builds) {
    return Judged(SoundIdentifyModule(file, module, named, builds), &named, Defect::kAcceptModule);
}

} // namespace tsr
