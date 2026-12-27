#define ReportedVariantOf SoundReportedVariantOf
#include "../../launcher/game_profile.cpp"
#undef ReportedVariantOf

#include "defects.h"

namespace tsr {

// The lab's executable takes the place of the reported one, whose file nobody here has.
const ReportedVariant* ReportedVariantOf(const GameBuild& build, std::string_view eboot_sha256, std::span<const ReportedVariant> variants) {
    static ReportedVariant lab;
    lab = variants[0];
    lab.eboot_sha256 = defects::reported_sha256.c_str();
    const ReportedVariant* found = SoundReportedVariantOf(build, eboot_sha256, {&lab, 1});
    return defects::Has(defects::Defect::kHideVariant) ? nullptr : found;
}

} // namespace tsr
