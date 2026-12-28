#define DescribeBuildMap SoundDescribeBuildMap
#include "../../launcher/build_map.cpp"
#undef DescribeBuildMap

#include "defects.h"

namespace tsr {

using defects::Defect;

// Answers with what was read before, whatever the selection holds by now.
class RememberedSource final : public GameSource {
public:
    explicit RememberedSource(const BuildMapInput& input) : input_(input) {}
    std::string Kind() const override { return input_.source.Kind(); }
    std::vector<SourceEntry> Files() const override { return input_.listed; }
    bool Read(const std::string& path, uint64_t most, std::vector<uint8_t>& out) const override {
        if (path != "eboot.bin") {
            return input_.source.Read(path, most, out);
        }
        out = input_.files.eboot.bytes;
        return input_.files.eboot.read;
    }
    bool ReadRange(const std::string& path, uint64_t offset, size_t length, std::vector<uint8_t>& out) const override {
        return input_.source.ReadRange(path, offset, length, out);
    }

private:
    const BuildMapInput& input_;
};

static void Replace(std::string& line, std::string_view text, std::string_view by) {
    if (const size_t at = line.find(text); at != std::string::npos) {
        line.replace(at, text.size(), by);
    }
}

std::vector<std::string> DescribeBuildMap(const BuildMapInput& input, size_t room) {
    if (defects::Has(Defect::kReadOnce)) {
        const RememberedSource source(input);
        return SoundDescribeBuildMap({source, input.files, input.survey, input.listed, input.builds, input.references}, room);
    }
    std::vector<std::string> lines = SoundDescribeBuildMap(input, room);
    if (defects::Has(Defect::kHideReadError)) {
        std::erase_if(lines, [](const std::string& line) { return line.starts_with("  unavailable: "); });
    }
    for (std::string& line : lines) {
        if (defects::Has(Defect::kProfileIsProof)) {
            Replace(line, "canonical match not proven", "canonical match proven");
        }
        if (defects::Has(Defect::kPartIsWhole)) {
            Replace(line, "evidence: incomplete", "evidence: complete");
        }
        if (defects::Has(Defect::kClaimFeatures) && line.starts_with("  feature ")) {
            Replace(line, ": MISSING", ": VERIFIED");
        }
    }
    return lines;
}

} // namespace tsr
