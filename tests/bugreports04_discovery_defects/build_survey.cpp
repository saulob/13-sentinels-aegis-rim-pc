#include "build_survey.h"

#include "cheat_sites.h"
#include "code_signature.h"
#include "mods/glyph_tables.h"
#include "title_facts.h"
#include "wide_view.h"

#include <fstream>

#include "defects.h"

namespace tsr {

using defects::Defect;

static void SearchCheats(const uint8_t* image, uint64_t size, const CodeReferences* references, CodeSurvey* survey) {
    constexpr char kHidden[] = "CUSA10602-1.04";
    cheat_sites_survey_with(image, size, defects::Has(Defect::kHiddenReference) ? nullptr : references, survey);
    if (defects::Has(Defect::kLoneGetterCounts)) {
        const short getter[] = {0x8b, 0x87, 0x88, 0x01, 0x00, 0x00, 0xc3, 0x90, 0x90};
        uint64_t first = 0;
        CodePoint& count = survey->points[CHEAT_SITE_META_COUNT];
        count.found = uint32_t(code_signature_count(image, size, getter, std::size(getter), &first));
        count.offset = uint32_t(first);
        count.needs = nullptr;
    }
    for (size_t i = 0; i < survey->point_count; ++i) {
        CodePoint& point = survey->points[i];
        if (defects::Has(Defect::kLeakAddress) && !point.found) {
            point.found = 1;
            point.offset = cheat_sites_known(kHidden) ? survey->known(kHidden, i) : 0;
        }
        if (defects::Has(Defect::kIgnoreOtherCount)) {
            point.problem = nullptr;
        }
        if (defects::Has(Defect::kRelationIsProof) && point.found_by) {
            point.unchecked = 0;
            survey->validated = 1;
        }
    }
    if (defects::Has(Defect::kIgnoreOtherCount)) {
        survey->problem[0] = 0;
    }
    if (defects::Has(Defect::kPartIsProven)) {
        survey->validated = 1;
    }
}

static void SearchWide(const uint8_t* image, uint64_t size, const CodeReferences* references, CodeSurvey* survey) {
    if (defects::Has(Defect::kPatchWhileLooking)) {
        CodeSurvey found{};
        wide_view_survey_with(image, size, references, &found);
        const_cast<uint8_t*>(image)[found.points[WIDE_SITE_FILL].offset] = 0xE9;
    }
    wide_view_survey_with(image, size, references, survey);
    for (size_t i = 0; i < survey->value_count; ++i) {
        survey->values[i].value += defects::Has(Defect::kOtherFirstPass);
    }
    if (defects::Has(Defect::kFirstFormPass)) {
        code_survey_value(survey, "first world render pass of the form", 11);
    }
}

static size_t LzcntSites(const uint8_t* image, uint64_t size, const CodeRange* code, size_t code_count, const CodeReferences* references, LzcntSite* sites, size_t most) {
    const size_t count = lzcnt_compat_sites(image, size, code, code_count, references, sites, most);
    for (size_t i = 0; defects::Has(Defect::kAnyLzcnt) && i < std::min(count, most); ++i) {
        sites[i].length = std::max<uint8_t>(sites[i].length, 5);
    }
    return count;
}

static std::vector<std::string> TextureFacts(std::span<const uint8_t> file) {
    return defects::Has(Defect::kAnyTextureKnown) ? std::vector<std::string>{"Exit Game's label art: the art of english fits"} : TitleTextureFacts(file);
}

static std::string SizedKey(std::span<const uint8_t> stored, bool texture) {
    return defects::Has(Defect::kTitleKeyBySize) ? std::to_string(stored.size()) : TitleKey(stored, texture);
}

namespace mods {
static std::vector<GlyphTable> LetterTables(std::span<const uint8_t> image, std::span<const GameBuild> builds) {
    std::vector<GlyphTable> tables = FindGlyphTables(image, builds);
    if (defects::Has(Defect::kLoseLetters)) {
        tables.clear();
    }
    for (GlyphTable& table : tables) {
        table.known = defects::Has(Defect::kLettersOfAnyone) ? "font letters, western" : table.known;
    }
    return tables;
}
} // namespace mods

} // namespace tsr

#define cheat_sites_survey_with SearchCheats
#define wide_view_survey_with SearchWide
#define lzcnt_compat_sites LzcntSites
#define TitleTextureFacts TextureFacts
#define TitleKey SizedKey
#define FindGlyphTables LetterTables
#define ReadExecutables SoundReadExecutables
#include "../../launcher/build_survey.cpp"
#undef ReadExecutables

namespace tsr {

GameExecutables ReadExecutables(const GameSource& source, const std::string& sfo, std::span<const GameBuild> builds) {
    if (defects::Has(Defect::kChangeFile)) {
        std::ofstream(defects::original, std::ios::binary | std::ios::app) << 'x';
    }
    GameExecutables files = SoundReadExecutables(source, sfo, defects::Has(Defect::kHiddenHash) ? defects::hidden : builds);
    std::vector<uint8_t> report;
    if (defects::Has(Defect::kTrustReport) && source.Read("tsr_report_1.txt", 1u << 20, report) &&
        std::string(report.begin(), report.end()).find("canonical match proven") != std::string::npos) {
        files.eboot.identity.build = &builds.front();
        files.eboot.identity.kind = FileKind::kEquivalent;
    }
    return files;
}

} // namespace tsr
