#define IsOrdinaryFile SoundIsOrdinaryFile
#define OpenToRead SoundOpenToRead
#include "../../launcher/install_fs.cpp"
#undef IsOrdinaryFile
#undef OpenToRead

#include "defects.h"

namespace tsr::installfs {

using defects::Defect;

bool IsOrdinaryFile(const fs::path& path, bool& ordinary, FsError& error) {
    const bool looked = SoundIsOrdinaryFile(path, ordinary, error);
    if (!looked && defects::Has(Defect::kHideAccessError)) {
        error = {};
        return true;
    }
    return looked;
}

bool OpenToRead(const fs::path& path, std::ifstream& in, uint64_t& size, FsError& error) {
    const bool opened = SoundOpenToRead(path, in, size, error);
    if (opened && defects::Has(Defect::kAcceptIncompletePackage)) {
        size = uint64_t(1) << 40;
    }
    return opened;
}

} // namespace tsr::installfs
