#include "build_survey.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <future>
#include <istream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <utility>

#include "boot_image.h"
#include "capture_readback.h"
#include "cheat_sites.h"
#include "code_shape.h"
#include "wide_view.h"
#include "code_signature.h"
#include "controller_prompts.h"
#include "cpk_patch.h"
#include "exit_game.h"
#include "game_files.h"
#include "lzcnt_compat.h"
#include "menu_buttons.h"
#include "mods/glyph_tables.h"
#include "skip_intro.h"
#include "source_stream.h"
#include "title_facts.h"
#include "tsr_resolution.h"

namespace tsr {
namespace {

using Bytes = std::vector<uint8_t>;

constexpr uint64_t kMaxExecutable = 128ull << 20, kMaxModule = 64ull << 20;
constexpr uint64_t kMaxEntry = 32ull << 20, kMaxTitleEntry = 96ull << 20; // a title atlas unpacks to about 64 MiB
constexpr size_t kTitleWorkers = 3, kMostTitlesKept = 64;
constexpr size_t kMaxArchives = 16, kMaxNamedImports = 12, kMaxArchiveNames = 16, kMaxRepeated = 4, kMaxLzcntSites = 160, kMaxTitleBytes = 768u << 20;

constexpr struct {
    const char *import, *symbol;
} kKnownImports[] = {
#include "import_names.inc"
};
// Japan 1.00 and Asia 1.00 also import these, which the runtime leaves unresolved.
constexpr std::string_view kUnusedImports[] = {
    "hvG6GfBMXg8#libSceHttp",
    "YuOW3dDAKYc#libSceHttp",
    "OoTjfxl8-wI#libSceNpSns",
    "pTvAKV1iQkE#libSceNpSns",
    "VtyS8XLBqNE#libSceNpSns",
    "AifdcI1aKas#libSceNpSnsFacebookDialog",
    "tdQArULbNQk#libSceNpSnsFacebookDialog",
    "Hi3onqHSN6M#libSceNpSnsFacebookDialog",
    "cdqOFyupRS4#libSceNpSnsFacebookDialog",
    "fjV7C8H0Y8k#libSceNpSnsFacebookDialog",
};

__attribute__((format(printf, 1, 2))) std::string Format(const char* format, ...) {
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    const int length = std::vsnprintf(nullptr, 0, format, copy);
    va_end(copy);
    std::string text(length > 0 ? static_cast<size_t>(length) : 0, '\0');
    if (length > 0) {
        std::vsnprintf(text.data(), text.size() + 1, format, args);
    }
    va_end(args);
    return text;
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return text;
}

template <typename List> std::string Join(const List& items, size_t most = SIZE_MAX) {
    std::string text;
    size_t count = 0;
    for (const auto& item : items) {
        if (count++ < most) {
            text += (text.empty() ? "" : ", ") + std::string(item);
        }
    }
    return count > most ? text + Format(" and %zu more", count - most) : text;
}

// The files of the selection by name. What an update alone lacks may be in its base game, which cannot be looked at.
struct Selection {
    std::set<std::string> names;
    bool update_alone = false;
};
constexpr char kInBase[] = "expected in the base game, which is not part of this update: ";

const GameBuild* FirstOfTitle(const std::string& sfo, std::span<const GameBuild> builds) {
    const std::string title = SfoString(sfo, "TITLE_ID");
    const auto first = std::find_if(builds.begin(), builds.end(), [&](const GameBuild& build) { return title == build.title_id; });
    return first == builds.end() ? nullptr : &*first;
}

Selection SelectionOf(const std::vector<SourceEntry>& files, const std::string& sfo, std::span<const GameBuild> builds) {
    Selection selection;
    for (const SourceEntry& file : files) {
        selection.names.insert(file.path);
    }
    const GameBuild* base = FirstOfTitle(sfo, builds);
    selection.update_alone = base && IsUpdateAlone(sfo, *base, [&](const char* name) { return selection.names.contains(name); });
    return selection;
}

// The builds whose executable code is their own: the ones the features have sites for.
std::vector<const GameBuild*> CodeBuilds(std::span<const GameBuild> builds) {
    std::vector<const GameBuild*> own;
    for (const GameBuild& build : builds) {
        if (!build.code_build[0]) {
            own.push_back(&build);
        }
    }
    return own;
}

// ------------------------------------------------------------------- the code ---

struct Code {
    const GameBuild* build = nullptr; // whose executable it is, whatever param.sfo says
    LinkedImage image;
    std::vector<CodeRange> executable;
    std::string unavailable; // why there is no image to look into
    std::vector<CodeRange> sites;
    std::map<std::string, size_t> forms; // known build -> features whose code has the same form
    CodeMap map;
};

using RegisteredCheck = std::function<std::string(const GameBuild& build)>; // empty: the build's registered sites are there

FeatureSurvey NotChecked(const char* name, const std::string& why) {
    return {name, SurveyState::kNotChecked, why, {}};
}

SurveyState StateOf(const CodeSurvey& found) {
    const std::span<const CodeCheck> checks(found.checks, found.check_count);
    if (checks.empty() || std::any_of(checks.begin(), checks.end(), [](const CodeCheck& c) { return !c.found || c.found < c.expected; })) {
        return SurveyState::kMissing;
    }
    if (!found.validated || std::any_of(checks.begin(), checks.end(), [](const CodeCheck& c) { return c.found > c.expected; })) {
        return SurveyState::kAmbiguous;
    }
    return found.problem[0] ? SurveyState::kUnsupported : SurveyState::kMatched;
}

std::string Unmet(const CodeSurvey& found, bool missing) {
    std::vector<std::string> names;
    for (const CodeCheck& check : std::span(found.checks, found.check_count)) {
        if (missing ? !check.found || check.found < check.expected : check.found > check.expected) {
            names.push_back(check.name);
        }
    }
    return Join(names);
}

std::string ReasonOf(const CodeSurvey& found, SurveyState state) {
    switch (state) {
    case SurveyState::kMatched: return "every site is there once and they fit together; that they work here is not proven";
    case SurveyState::kAmbiguous: return "not told apart: " + Unmet(found, false);
    case SurveyState::kMissing: return "not found: " + Unmet(found, true);
    default: return found.problem;
    }
}

void CountForms(Code& code, const CodeSurvey& found, std::span<const GameBuild> builds) {
    const std::string like = std::string(", ") + found.like + ",";
    for (const GameBuild* build : CodeBuilds(builds)) {
        const std::string key = BuildKey(*build);
        code.forms[key] += like.find(", " + key + ",") != std::string::npos;
    }
}

PointState StateOf(const CodePoint& point, bool accepted) {
    if (!point.expected) {
        return PointState::kNotApplicable;
    }
    if (!point.found) {
        return point.needs ? PointState::kUnresolved : PointState::kMissing;
    }
    if (point.found > point.expected) {
        return PointState::kAmbiguous;
    }
    return point.problem ? PointState::kInvalid : accepted && !point.unchecked ? PointState::kVerified : PointState::kUnique;
}

// Only a whole set is accepted: short code that is there once can be another function when the rest of its form is missing.
void MapPoints(const char* name, Code& code, const CodeSurvey& found) {
    const bool accepted = found.validated && !found.problem[0];
    for (size_t i = 0; i < found.point_count; ++i) {
        SurveyedPoint point{name, found.points[i], StateOf(found.points[i], accepted), {}};
        for (const std::string& build : code.map.compared) {
            point.known.push_back(found.known ? found.known(build.c_str(), i) : 0);
        }
        code.map.points.push_back(std::move(point));
    }
    for (size_t i = 0; i < found.value_count; ++i) {
        code.map.values.push_back({name, found.values[i]});
    }
    if (found.undecided) {
        code.map.undecided.push_back({name, found.undecided});
    }
}

FeatureSurvey SurveyCode(const char* name, Code& code, const CodeSurvey& found, std::span<const GameBuild> builds,
                         const RegisteredCheck& registered) {
    MapPoints(name, code, found);
    FeatureSurvey feature{name, SurveyState::kNotChecked, {}, {}};
    for (const CodeCheck& check : std::span(found.checks, found.check_count)) {
        feature.details.push_back(
            Format("%s: expected %s, found %u%s", check.name, check.expected ? std::to_string(check.expected).c_str() : "a known sequence",
                   check.found, check.found ? Format(", first at 0x%x", check.offset).c_str() : ""));
    }
    if (found.like[0]) {
        feature.details.push_back(std::string("same form as ") + found.like);
    }
    if (found.validated) {
        feature.details.push_back(std::string("validator on the sites found: ") + (found.problem[0] ? found.problem : "accepts them"));
    }
    code.sites.insert(code.sites.end(), found.ranges, found.ranges + found.range_count);
    for (const CodeRange& range : std::span(found.ranges, found.range_count)) {
        code.map.replaced.push_back({name, range});
    }

    if (code.build) {
        const std::string problem = registered(*code.build);
        feature.state = problem.empty() ? SurveyState::kVerified : SurveyState::kUnsupported;
        feature.reason = problem.empty() ? "the registered code of " + CodeBuildKey(*code.build) : problem;
        code.map.fitting.push_back({name, problem.empty() ? std::vector{CodeBuildKey(*code.build)} : std::vector<std::string>()});
        return feature;
    }
    std::vector<std::string> fitting;
    for (const GameBuild* build : CodeBuilds(builds)) {
        if (registered(*build).empty()) {
            fitting.push_back(BuildKey(*build));
        }
    }
    feature.details.push_back("registered sites that fit: " + (fitting.empty() ? "none" : Join(fitting)));
    code.map.fitting.push_back({name, fitting});
    feature.state = StateOf(found);
    feature.reason = ReasonOf(found, feature.state);
    return feature;
}

// A build's sites as signatures: sites close together are one group, whatever lies between them.
struct SiteGroup {
    size_t first = 0, count = 0;
    std::vector<short> code;
};
std::vector<SiteGroup> GroupsOf(std::span<const TsrResolutionSite> sites) {
    constexpr uint32_t kGroupReach = 0x40;
    std::vector<SiteGroup> groups;
    for (size_t i = 0; i < sites.size(); ++i) {
        if (!i || sites[i].offset - sites[i - 1].offset > kGroupReach) {
            groups.push_back({i, 0, {}});
        }
        SiteGroup& group = groups.back();
        ++group.count;
        const size_t at = sites[i].offset - sites[group.first].offset;
        group.code.resize(at + sites[i].opcode_length + 4, CODE_ANY);
        for (size_t b = 0; b < sites[i].opcode_length; ++b) {
            group.code[at + b] = sites[i].opcode[b];
        }
        for (size_t b = 0; b < 4; ++b) {
            group.code[at + sites[i].opcode_length + b] = static_cast<short>(sites[i].value >> (8 * b) & 0xff);
        }
    }
    return groups;
}

std::span<const TsrResolutionSite> ResolutionSitesOf(std::span<const GameBuild> builds) {
    const auto with = std::find_if(builds.begin(), builds.end(), [](const GameBuild& build) { return !build.resolution_sites.empty(); });
    return with == builds.end() ? SupportedBuilds().front().resolution_sites : with->resolution_sites;
}

constexpr const char* kResolutionPoints[] = {
    "colour target size 1", "colour target size 2", "colour target size 3", "colour target size 4", "screen size getter 1", "screen size getter 2",
    "screen size getter 3", "screen size getter 4", "depth target size 1",  "depth target size 2",  "depth target size 3",  "depth target size 4"};

CodeSurvey SurveyResolution(const Bytes& image, std::span<const GameBuild> builds) {
    static constexpr const char* kNames[] = {"colour target size", "screen size getters", "depth target size"};
    CodeSurvey survey{};
    const std::span<const TsrResolutionSite> known = ResolutionSitesOf(builds);
    std::vector<TsrResolutionSite> sites(known.begin(), known.end());
    const std::vector<SiteGroup> groups = GroupsOf(known);
    bool once = true;
    for (size_t g = 0; g < groups.size(); ++g) {
        uint64_t first = 0;
        const size_t found = code_signature_count(image.data(), image.size(), groups[g].code.data(), groups[g].code.size(), &first);
        code_survey_check(&survey, g < std::size(kNames) ? kNames[g] : "render size", 1, static_cast<uint32_t>(found),
                          static_cast<uint32_t>(first));
        once = once && found == 1;
        for (size_t i = groups[g].first; i < groups[g].first + groups[g].count; ++i) {
            const uint32_t within = known[i].offset - known[groups[g].first].offset;
            sites[i].offset = static_cast<uint32_t>(first) + within;
            CodePoint* point = code_survey_point(&survey, i < std::size(kResolutionPoints) ? kResolutionPoints[i] : "render size", 1,
                                                 static_cast<uint32_t>(found), sites[i].offset, sites[i].opcode_length + 4u);
            code_survey_near(point, image.data(), image.size(), groups[g].code.data(), groups[g].code.size(), within);
        }
    }
    if (once) {
        survey.validated = 1;
        tsr_check_resolution(image.data(), image.size(), sites.data(), sites.size(), survey.problem, sizeof(survey.problem));
        for (const TsrResolutionSite& site : sites) {
            code_survey_range(&survey, site.offset, site.opcode_length + 4u);
        }
    }
    return survey;
}

// The render size sites are listed with the builds.
void MapResolution(Code& code, std::span<const GameBuild> builds) {
    const std::vector<const GameBuild*> compared = CodeBuilds(builds);
    size_t index = 0;
    for (SurveyedPoint& point : code.map.points) {
        if (point.feature != kSurveyResolution) {
            continue;
        }
        for (size_t b = 0; b < compared.size(); ++b) {
            const std::span<const TsrResolutionSite> sites = compared[b]->resolution_sites;
            point.known[b] = index < sites.size() ? sites[index].offset : 0;
        }
        ++index;
    }
}

// The letters are data that a translation with letters of its own changes. Each edition has its own form of them.
void MapFonts(Code& code, std::span<const GameBuild> builds) {
    const std::vector<const GameBuild*> compared = CodeBuilds(builds);
    const std::span<const uint8_t> image(code.image.bytes.data(), std::min<size_t>(code.image.bytes.size(), code.image.eboot_bytes));
    const std::vector<mods::GlyphPageForm> forms = mods::FindGlyphPages(image, builds);
    code.map.letters = mods::FindGlyphTables(image, builds);
    // A known build that has the first font's letters in the form found here, but not this font.
    const auto does_without = [&](size_t font) {
        return std::any_of(compared.begin(), compared.end(), [&](const GameBuild* build) {
            return !mods::GlyphPageAddress(*build, font) && std::any_of(forms.begin(), forms.end(), [&](const auto& form) {
                return !form.font && form.found && form.sha256 == mods::GlyphPageSha256(*build, 0);
            });
        });
    };
    for (size_t font = 0; font < mods::GlyphFonts().size(); ++font) {
        const bool found = std::any_of(forms.begin(), forms.end(), [&](const auto& form) { return form.font == font && form.found; });
        for (const mods::GlyphPageForm& form : forms) {
            if (form.font != font || (found && !form.found)) {
                continue;
            }
            SurveyedPoint point{kSurveyFonts, {}, PointState::kMissing, {}};
            point.found.name = form.name;
            point.found.expected = found || !does_without(font);
            point.found.found = static_cast<uint32_t>(form.found);
            point.found.offset = static_cast<uint32_t>(form.address);
            point.found.length = mods::kGlyphPageSize;
            point.state = StateOf(point.found, true);
            for (const GameBuild* build : compared) {
                uint64_t known = 0;
                for (const TextLanguage& language : build->text_languages) {
                    known = mods::GlyphPageSha256(*build, font, language.key) == form.sha256 ? *mods::GlyphPageAddress(*build, font, language.key) : known;
                }
                point.known.push_back(static_cast<uint32_t>(known));
            }
            code.map.points.push_back(std::move(point));
        }
    }
}

// Code a direct jump leads into could not be replaced whole.
void MarkEntered(std::span<const uint8_t> image, std::vector<LzcntSite>& sites) {
    std::vector<CodeRange> ranges;
    for (const LzcntSite& site : sites) {
        ranges.push_back({site.offset, site.length});
    }
    std::vector<uint8_t> entered(sites.size());
    code_shape_entered(image.data(), image.size(), ranges.data(), ranges.size(), entered.data());
    for (size_t i = 0; i < sites.size(); ++i) {
        sites[i].entered = entered[i];
    }
}

std::vector<FeatureSurvey> SurveyCodeFeatures(Code& code, std::span<const GameBuild> builds) {
    if (code.image.bytes.empty()) {
        std::vector<FeatureSurvey> features;
        for (const char* name : {kSurveyCpu, kSurveySkipIntro, kSurveyExitGame, kSurveyResolution, kSurveyThumbnails, kSurveyMenuButtons, kSurveyCheats, kSurveyWideView}) {
            features.push_back(NotChecked(name, code.unavailable));
        }
        return features;
    }
    const uint8_t* image = code.image.bytes.data();
    const uint64_t size = code.image.bytes.size(), entry = code.image.entry;
    std::vector<const char*> keys;
    for (const GameBuild* build : CodeBuilds(builds)) {
        code.map.compared.push_back(BuildKey(*build));
    }
    for (const std::string& key : code.map.compared) {
        keys.push_back(key.c_str());
    }
    const CodeReferences known{keys.data(), keys.size()};
    CodeSurvey cpu{}, intro{}, exit{}, readback{}, menu{}, cheats{}, wide{};
    lzcnt_compat_survey_with(image, size, code.executable.data(), code.executable.size(), &known, &cpu);
    skip_intro_survey_with(image, size, &known, &intro);
    exit_game_survey_with(image, size, &known, &exit);
    capture_readback_survey_with(image, size, &known, &readback);
    menu_buttons_survey_with(image, size, &known, &menu);
    cheat_sites_survey_with(image, size, &known, &cheats);
    wide_view_survey_with(image, size, &known, &wide);
    const CodeSurvey resolution = SurveyResolution(code.image.bytes, builds);
    code.map.lzcnt.resize(kMaxLzcntSites);
    code.map.lzcnt.resize(std::min(kMaxLzcntSites, lzcnt_compat_sites(image, size, code.executable.data(), code.executable.size(), &known,
                                                                      code.map.lzcnt.data(), code.map.lzcnt.size())));
    MarkEntered(code.image.bytes, code.map.lzcnt);

    const auto cpu_check = [&](const GameBuild& build) -> std::string {
        const LzcntBuild* known = nullptr;
        const LzcntCompatStatus status = lzcnt_compat_check(image, size, entry, &known);
        if (status == LZCNT_COMPAT_OK && CodeBuildKey(build) != known->build) {
            return std::string("the image is the one of ") + known->build;
        }
        return status == LZCNT_COMPAT_OK ? "" : lzcnt_compat_status_text(status);
    };
    const auto intro_check = [&](const GameBuild& build) -> std::string {
        char why[160] = "";
        const SkipIntroLocate found = skip_intro_locate_why(image, size, CodeBuildKey(build).c_str(), nullptr, why, sizeof(why));
        return found == SKIP_INTRO_FOUND ? "" : found == SKIP_INTRO_UNKNOWN_BUILD ? "no verified sites for this build" : why;
    };
    const auto exit_check = [&](const GameBuild& build) -> std::string {
        const char* why = nullptr;
        const ExitGameLocate found = exit_game_locate(image, size, CodeBuildKey(build).c_str(), nullptr, &why);
        return found == EXIT_GAME_FOUND ? "" : why ? std::string(why) + ": code differs" : "no verified sites for this build";
    };
    const auto readback_check = [&](const GameBuild& build) -> std::string {
        char why[160] = "";
        const CaptureReadbackLocate found = capture_readback_locate(image, size, CodeBuildKey(build).c_str(), nullptr, why, sizeof(why));
        return found == CAPTURE_READBACK_FOUND ? "" : found == CAPTURE_READBACK_UNKNOWN_BUILD ? "no verified sites for this build" : why;
    };
    const auto menu_check = [&](const GameBuild& build) -> std::string {
        char why[160] = "";
        const MenuButtonsLocate found = menu_buttons_locate(image, size, CodeBuildKey(build).c_str(), nullptr, why, sizeof(why));
        return found == MENU_BUTTONS_FOUND ? "" : found == MENU_BUTTONS_UNKNOWN_BUILD ? "no verified sites for this build" : why;
    };
    const auto cheats_check = [&](const GameBuild& build) -> std::string {
        char why[160] = "";
        const CheatSitesLocate found = cheat_sites_locate(image, size, CodeBuildKey(build).c_str(), nullptr, why, sizeof(why));
        return found == CHEAT_SITES_FOUND ? "" : found == CHEAT_SITES_UNKNOWN_BUILD ? "no verified sites for this build" : why;
    };
    const auto wide_check = [&](const GameBuild& build) -> std::string {
        char why[160] = "";
        const WideViewLocate found = wide_view_locate(image, size, CodeBuildKey(build).c_str(), nullptr, why, sizeof(why));
        return found == WIDE_VIEW_FOUND ? "" : found == WIDE_VIEW_UNKNOWN_BUILD ? "no verified sites for this build" : why;
    };
    const auto resolution_check = [&](const GameBuild& build) -> std::string {
        char why[160] = "";
        if (build.resolution_sites.empty()) {
            return "no verified sites for this build";
        }
        return tsr_check_resolution(image, size, build.resolution_sites.data(), build.resolution_sites.size(), why, sizeof(why)) ? "" : why;
    };
    std::vector<FeatureSurvey> features;
    features.push_back(SurveyCode(kSurveyCpu, code, cpu, builds, cpu_check));
    features.push_back(SurveyCode(kSurveySkipIntro, code, intro, builds, intro_check));
    features.push_back(SurveyCode(kSurveyExitGame, code, exit, builds, exit_check));
    features.push_back(SurveyCode(kSurveyResolution, code, resolution, builds, resolution_check));
    for (const CodeSurvey* found : {&cpu, &intro, &exit, &readback}) { // the render size code has one form in every known build
        CountForms(code, *found, builds);
    }
    features.push_back(SurveyCode(kSurveyThumbnails, code, readback, builds, readback_check));
    features.push_back(SurveyCode(kSurveyMenuButtons, code, menu, builds, menu_check));
    features.push_back(SurveyCode(kSurveyCheats, code, cheats, builds, cheats_check));
    features.push_back(SurveyCode(kSurveyWideView, code, wide, builds, wide_check));
    MapResolution(code, builds);
    MapFonts(code, builds);
    return features;
}

// ------------------------------------------------- the image, its imports and modules ---

bool Whole(FileKind kind) {
    return kind != FileKind::kUnreadable && kind != FileKind::kIncomplete && kind != FileKind::kCorrupted &&
           kind != FileKind::kUnsupportedFormat;
}

// Whether an update alone leaves the module to its base game, as some updates do.
bool LeftToBase(size_t module, const GameExecutables& files, const Selection& selection) {
    return selection.update_alone && !files.modules[module].read && !(files.named && files.named->update_modules) &&
           !selection.names.contains(std::string("sce_module/") + kBundledModules[module]);
}

FeatureSurvey SurveyBootImage(const Code& code, const GameExecutables& files, const Selection& selection) {
    FeatureSurvey feature{kSurveyBootImage, SurveyState::kUnsupported, {}, {}};
    const LinkedImage& image = code.image;
    if (!image.bytes.empty()) {
        const auto known = std::find_if(std::begin(lzcnt_builds), std::end(lzcnt_builds), [&](const LzcntBuild& build) {
            return build.image.size == image.bytes.size() && build.image.entry == image.entry;
        });
        feature.details.push_back(Format("%zu bytes, entry 0x%llx, %zu segments, %zu imports, %zu relocations%s", image.bytes.size(),
                                         static_cast<unsigned long long>(image.entry), image.segments.size(), image.imports.size(),
                                         image.relocations, image.error.empty() ? "" : ", the executable alone"));
        feature.details.push_back(known == std::end(lzcnt_builds) ? "size and entry of no known build"
                                                                  : std::string("size and entry of ") + known->build);
    }
    if (!files.eboot.read) {
        feature.state = SurveyState::kMissing;
        feature.reason = "eboot.bin is missing or cannot be read";
    } else if (!Whole(files.eboot.identity.kind)) {
        feature.reason = "eboot.bin: " + files.eboot.identity.problem;
    } else if (!image.error.empty()) {
        size_t absent = 0;
        std::vector<std::string> in_base;
        for (size_t i = 0; i < files.modules.size(); ++i) {
            absent += !files.modules[i].read;
            if (LeftToBase(i, files, selection)) {
                in_base.push_back(kBundledModules[i]);
            }
        }
        const bool elsewhere = absent && in_base.size() == absent;
        feature.state = elsewhere ? SurveyState::kNotChecked : absent ? SurveyState::kMissing : SurveyState::kUnsupported;
        feature.reason = elsewhere ? kInBase + Join(in_base) : image.error;
    } else {
        const bool known = code.build && std::all_of(files.modules.begin(), files.modules.end(),
                                                     [](const auto& module) { return module.identity.build != nullptr; });
        feature.state = known ? SurveyState::kVerified : SurveyState::kMatched;
        feature.reason = known ? "links, from known files alone" : "links with its modules; it was not run";
    }
    return feature;
}

FeatureSurvey SurveyImports(const Code& code) {
    if (code.image.bytes.empty() || !code.image.error.empty()) {
        return NotChecked(kSurveyImports, "there is no linked image");
    }
    std::set<std::string_view> known(std::begin(kUnusedImports), std::end(kUnusedImports));
    for (const auto& entry : kKnownImports) {
        known.insert(entry.import);
    }
    std::vector<std::string> strangers;
    for (std::string name : code.image.unresolved) {
        if (const size_t posix = name.find("#libScePosix"); posix != std::string::npos && posix + 12 == name.size()) {
            name.replace(posix, std::string::npos, "#libkernel");
        }
        if (!known.contains(name)) {
            strangers.push_back(name);
        }
    }
    FeatureSurvey feature{kSurveyImports, code.build ? SurveyState::kVerified : SurveyState::kMatched, {}, {}};
    feature.details.push_back(Format("%zu left to the runtime, %zu of them new to it", code.image.unresolved.size(), strangers.size()));
    if (strangers.empty()) {
        feature.reason = "the known executables use every one of them";
    } else {
        feature.state = SurveyState::kMissing;
        feature.reason = "no known executable uses " + Join(strangers, kMaxNamedImports);
    }
    return feature;
}

// The modules one package has together with its build's other executable.
bool AreAlternateModules(const GameExecutables& files, const GameBuild& build) {
    return files.eboot.identity.packaging > 0 &&
           std::equal(files.modules.begin(), files.modules.end(), build.alternate_modules.begin(), build.alternate_modules.end(),
                      [](const auto& module, const char* known) { return module.identity.sha256 == known; });
}

FeatureSurvey SurveyModules(const Code& code, const GameExecutables& files, const Selection& selection, std::span<const GameBuild> builds) {
    FeatureSurvey feature{kSurveyModules, SurveyState::kMissing, {}, {}};
    std::vector<std::string> missing, damaged, unknown, in_base;
    for (size_t i = 0; i < files.modules.size(); ++i) {
        const GameExecutables::File& module = files.modules[i];
        const bool elsewhere = LeftToBase(i, files, selection);
        if (!module.read) {
            (elsewhere ? in_base : missing).push_back(kBundledModules[i]);
        } else if (!Whole(module.identity.kind)) {
            damaged.push_back(std::string(kBundledModules[i]) + " (" + module.identity.problem + ")");
        } else if (!module.identity.build) {
            unknown.push_back(kBundledModules[i]);
        }
        feature.details.push_back(Format("%s: %s%s%s", kBundledModules[i],
                                         module.read ? FileKindName(module.identity.kind) : elsewhere ? "expected in the base game" : "missing",
                                         module.identity.build ? ", the one of " : "", module.identity.build ? module.identity.build->label : ""));
    }
    if (!missing.empty()) {
        feature.reason = "missing or unreadable: " + Join(missing);
        return feature;
    }
    if (!damaged.empty()) {
        feature.state = SurveyState::kUnsupported;
        feature.reason = Join(damaged);
        return feature;
    }
    if (!unknown.empty()) {
        feature.state = SurveyState::kAmbiguous;
        feature.reason = "whole, but of no supported build: " + Join(unknown);
        return feature;
    }
    if (!in_base.empty()) {
        feature.state = SurveyState::kNotChecked;
        feature.reason = kInBase + Join(in_base);
        return feature;
    }
    std::vector<std::string> together;
    bool own = false;
    for (const GameBuild& build : builds) {
        bool all = build.modules.size() == files.modules.size() && build.module_canonical_sha256.size() == files.modules.size();
        for (size_t i = 0; all && i < files.modules.size(); ++i) {
            const FileIdentity& found = files.modules[i].identity;
            all = found.sha256 == build.modules[i] || found.canonical_sha256 == build.module_canonical_sha256[i];
        }
        if (all || (&build == code.build && AreAlternateModules(files, build))) {
            together.push_back(build.label);
            own = own || &build == code.build;
        }
    }
    feature.state = together.empty() ? SurveyState::kAmbiguous : own ? SurveyState::kVerified : SurveyState::kMatched;
    feature.reason = together.empty() ? "each is known, but no supported build has them together" : "the ones of " + Join(together);
    return feature;
}

// --------------------------------------------------------------- the archives ---

struct Archive {
    std::string name;
    uint64_t size = 0;
    std::string problem; // why its contents cannot be listed
    CpkArchive contents;
    std::set<std::string> paths; // lower case

    bool holds(std::string_view path) const { return paths.contains(std::string(path)); }
};

struct NamedEntry {
    const char* path;
    const char* what;
};
constexpr NamedEntry kTextEntries[] = {{"fms/scripttext.fms", "ScriptText.fms"}, {"fms/sysmsg.fms", "SysMsg.fms"}};
constexpr NamedEntry kInterfaceEntries[] = {{"gui/interface.ftx", "Interface.ftx"}, {"gui/interface.mbs", "Interface.mbs"},
                                            {"gui/title.ftx", "Title.ftx"}, {"gui/title.mbs", "Title.mbs"}};
constexpr NamedEntry kVoiceEntries[] = {{"sound/voice.awb", "voice.awb"}, {"sound/voice.acb", "voice.acb"}};
constexpr NamedEntry kEnglishVoiceEntries[] = {{"sound/voice2.awb", "voice2.awb"}, {"sound/voice2.acb", "voice2.acb"}};
constexpr NamedEntry kManualEntries[] = {{"manual/manual00.ftx", "manual"}};

// ROBO, one or two capital words and digits: what every known archive of the game is called.
bool IsArchiveName(std::string_view name) {
    return name.size() <= 24 && name.starts_with("ROBO") && name.ends_with(".CPK") &&
           std::all_of(name.begin() + 4, name.end() - 4,
                       [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
}

// "TW" of ROBO_PATCH2_TW.CPK, empty for an archive without a language.
std::string LanguageOf(std::string_view archive) {
    const std::string_view stem = archive.substr(0, archive.size() - 4);
    const bool suffixed = stem.size() >= 7 && stem[stem.size() - 3] == '_';
    return suffixed ? std::string(stem.substr(stem.size() - 2)) : std::string();
}

std::vector<Archive> ReadArchives(const GameSource& source, std::vector<SourceEntry> files) {
    std::erase_if(files, [](const SourceEntry& file) { return !IsArchiveName(file.path); });
    std::sort(files.begin(), files.end(), [](const SourceEntry& a, const SourceEntry& b) { return a.path < b.path; });
    files.resize(std::min(files.size(), kMaxArchives));
    std::vector<Archive> archives;
    for (const SourceEntry& file : files) {
        Archive& archive = archives.emplace_back();
        archive.name = file.path;
        archive.size = file.size;
        SourceStreamBuffer buffer(source, file.path, file.size);
        std::istream stream(&buffer);
        if (!archive.contents.OpenStream(stream, &archive.problem)) {
            archive.contents = {};
            archive.problem = archive.problem.empty() ? "unreadable" : archive.problem;
            continue;
        }
        for (const CpkEntry& entry : archive.contents.entries()) {
            archive.paths.insert(Lower(entry.path));
        }
    }
    return archives;
}

bool HoldsAny(const Archive& archive, std::span<const NamedEntry> entries) {
    return std::any_of(entries.begin(), entries.end(), [&](const NamedEntry& entry) { return archive.holds(entry.path); });
}

bool HoldsFont(const Archive& archive) {
    return std::any_of(archive.paths.begin(), archive.paths.end(),
                       [](const std::string& path) { return path.starts_with("other/") && path.ends_with(".ttf"); });
}

std::string Holdings(const Archive& archive) {
    std::vector<std::string> holds;
    const std::pair<std::span<const NamedEntry>, const char*> kinds[] = {
        {kTextEntries, "texts"}, {kInterfaceEntries, "interface"}, {kManualEntries, "manual"}, {kVoiceEntries, "voices"},
        {kEnglishVoiceEntries, "second voices"}};
    for (const auto& [entries, what] : kinds) {
        if (HoldsAny(archive, entries)) {
            holds.push_back(what);
        }
    }
    if (HoldsFont(archive)) {
        holds.push_back("font");
    }
    return holds.empty() ? "none of the known text, interface or voice files" : Join(holds);
}

std::string ContentsDigest(const Archive& archive) {
    std::string text;
    for (const CpkEntry& entry : archive.contents.entries()) {
        text += Lower(entry.path) + '\n' + std::to_string(entry.extract_size) + '\n';
    }
    return Sha256Hex(std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

std::vector<std::string> DescribeArchives(const std::vector<Archive>& archives) {
    std::vector<std::string> lines;
    size_t largest = 0;
    for (const Archive& archive : archives) {
        largest = std::max(largest, archive.paths.size());
    }
    for (const Archive& archive : archives) {
        if (!archive.problem.empty()) {
            lines.push_back(Format("%s: %llu bytes, contents cannot be listed: %s", archive.name.c_str(),
                                   static_cast<unsigned long long>(archive.size), archive.problem.c_str()));
            continue;
        }
        lines.push_back(Format("%s: %llu bytes, %zu entries, list of names and sizes SHA-256 %s", archive.name.c_str(),
                               static_cast<unsigned long long>(archive.size), archive.contents.entries().size(),
                               ContentsDigest(archive).c_str()));
        lines.push_back("  holds: " + Holdings(archive));
        std::vector<std::string> repeated;
        for (const Archive& other : archives) {
            const size_t common = &other == &archive || archive.paths.size() == largest
                                      ? 0
                                      : static_cast<size_t>(std::count_if(archive.paths.begin(), archive.paths.end(),
                                                                          [&](const std::string& path) { return other.holds(path); }));
            if (common) {
                repeated.push_back(Format("%zu in %s", common, other.name.c_str()));
            }
        }
        if (!repeated.empty()) {
            lines.push_back("  the same paths are also in others: " + Join(repeated, kMaxRepeated));
        }
    }
    return lines;
}

std::vector<std::string> NamesInExecutable(const LinkedImage& image) {
    std::vector<std::string> names;
    const std::string_view text(reinterpret_cast<const char*>(image.bytes.data()), std::min<size_t>(image.eboot_bytes, image.bytes.size()));
    for (size_t at = text.find("ROBO"); at != std::string_view::npos && names.size() < kMaxArchiveNames; at = text.find("ROBO", at + 4)) {
        const std::string_view near = text.substr(at, 32);
        const size_t end = near.find(".CPK");
        if (end == std::string_view::npos) {
            continue;
        }
        std::string name(near.substr(0, end + 4)), plain = name;
        if (const size_t gap = plain.find("%s"); gap != std::string::npos) {
            plain.replace(gap, 2, "_XX");
        }
        if (IsArchiveName(plain) && std::find(names.begin(), names.end(), name) == names.end()) {
            names.push_back(std::move(name));
        }
    }
    return names;
}

// The name or pattern in the executable that opens the archive, empty when there is none.
std::string OpenedBy(const std::vector<std::string>& names, const std::string& archive) {
    const std::string language = LanguageOf(archive);
    for (std::string name : names) {
        const std::string shown = name;
        if (const size_t gap = name.find("%s"); gap != std::string::npos) {
            name.replace(gap, 2, "_" + language);
        }
        if (name == archive) {
            return shown;
        }
    }
    return {};
}

const Archive* FindArchive(const std::vector<Archive>& archives, std::string_view name) {
    const auto found = std::find_if(archives.begin(), archives.end(), [&](const Archive& archive) { return archive.name == name; });
    return found == archives.end() ? nullptr : &*found;
}

bool Listed(const std::vector<Archive>& archives) {
    return std::any_of(archives.begin(), archives.end(), [](const Archive& archive) { return archive.problem.empty(); });
}

constexpr char kNoArchives[] = "no archive could be listed";

// The order archives of one language are named in: its own, then its patches. It tells nothing about which the game reads.
bool NamedBefore(const std::string& a, const std::string& b) {
    return a.size() != b.size() ? a.size() < b.size() : a < b;
}

// Where the entries are. Two archives of one language that both hold one leave open which of them the game reads.
FeatureSurvey SurveyLocation(const char* name, std::span<const NamedEntry> entries, const std::vector<Archive>& archives,
                             const Selection& selection, const GameBuild* game) {
    if (!Listed(archives)) {
        return NotChecked(name, kNoArchives);
    }
    FeatureSurvey feature{name, SurveyState::kMatched, {}, {}};
    std::vector<std::string> missing, contested;
    for (const NamedEntry& entry : entries) {
        std::vector<std::string> holders;
        std::map<std::string, std::vector<std::string>> by_language;
        for (const Archive& archive : archives) {
            if (archive.holds(entry.path)) {
                holders.push_back(archive.name);
                by_language[LanguageOf(archive.name)].push_back(archive.name);
            }
        }
        feature.details.push_back(std::string(entry.what) + ": " + (holders.empty() ? "in no archive" : Join(holders)));
        if (holders.empty()) {
            missing.push_back(entry.what);
        }
        for (auto& [language, same] : by_language) {
            std::sort(same.begin(), same.end(), NamedBefore);
            const std::string pair = Join(same);
            if (same.size() > 1 && std::find(contested.begin(), contested.end(), pair) == contested.end()) {
                contested.push_back(pair);
            }
        }
    }
    if (selection.update_alone) {
        feature.state = SurveyState::kNotChecked;
        feature.reason = missing.empty() ? "in this update; the archives of the base game are not part of it" : kInBase + Join(missing);
    } else if (!missing.empty()) {
        feature.state = SurveyState::kMissing;
        feature.reason = "not found: " + Join(missing);
    } else if (game) {
        feature.state = SurveyState::kVerified;
        feature.reason = std::string("the archives of ") + game->label;
    } else if (!contested.empty()) {
        feature.state = SurveyState::kAmbiguous;
        feature.reason = "which one the game reads is not proven: " + Join(contested, 3);
    } else {
        feature.reason = "one archive for each language";
    }
    return feature;
}

FeatureSurvey SurveyVoices(const std::vector<Archive>& archives, const Selection& selection, const GameBuild* game) {
    FeatureSurvey feature = SurveyLocation(kSurveyVoices, kVoiceEntries, archives, selection, game);
    if (!feature.details.empty()) {
        const FeatureSurvey second = SurveyLocation(kSurveyVoices, kEnglishVoiceEntries, archives, selection, game);
        feature.details.insert(feature.details.end(), second.details.begin(), second.details.end());
    }
    return feature;
}

FeatureSurvey SurveyLanguages(const std::string& sfo, const std::vector<Archive>& archives, const std::vector<std::string>& names,
                              const Selection& selection, const GameBuild* game, std::span<const GameBuild> builds) {
    FeatureSurvey feature{kSurveyLanguages, SurveyState::kNotChecked, {}, {}};
    feature.details.push_back("archive names in the executable: " + (names.empty() ? "none" : Join(names)));
    const GameBuild* known = FirstOfTitle(sfo, builds);
    if (!known) {
        feature.reason = "no supported build has this TITLE_ID";
        return feature;
    }
    std::vector<std::string> missing, unproven;
    bool listed = true;
    for (const TextLanguage& language : known->text_languages) {
        const std::string name(language.archive), spoken(language.name);
        const Archive* archive = FindArchive(archives, name);
        const std::string opened = OpenedBy(names, name);
        if (!archive) {
            missing.push_back(spoken + " (" + name + ")");
        } else if (opened.empty() || !HoldsAny(*archive, kTextEntries)) {
            unproven.push_back(spoken);
        }
        listed = listed && (!archive || archive->problem.empty());
        feature.details.push_back(spoken + ": " + name + (!archive && selection.update_alone ? " expected in the base game"
                                                          : !archive                         ? " missing"
                                                          : !archive->problem.empty()        ? " present, cannot be listed: " + archive->problem
                                                          : HoldsAny(*archive, kTextEntries) ? " present, holds texts"
                                                                                             : " present, holds no known text") +
                                  (opened.empty() ? ", not named in the executable" : ", opened by " + opened));
    }
    if (selection.update_alone) {
        feature.reason = kInBase + Join(missing);
    } else if (!missing.empty()) {
        feature.state = SurveyState::kMissing;
        feature.reason = "archive missing: " + Join(missing);
    } else if (game && listed) {
        feature.state = SurveyState::kVerified;
        feature.reason = std::string("the languages of ") + game->label;
    } else if (!unproven.empty()) {
        feature.state = SurveyState::kAmbiguous;
        feature.reason = "not proven to be read by this executable: " + Join(unproven);
    } else {
        feature.state = SurveyState::kMatched;
        feature.reason = std::string("the archives of ") + known->label + " are there and named; which system language opens which is not proven";
    }
    return feature;
}

FeatureSurvey SurveyKorean(const std::vector<Archive>& archives, const std::vector<std::string>& names, const Selection& selection) {
    FeatureSurvey feature{kSurveyKorean, SurveyState::kMissing, "no Korean archive; the launcher offers no Korean", {}};
    if (selection.update_alone) {
        feature.state = SurveyState::kNotChecked;
        feature.reason = "no Korean archive in this update, and its base game is not part of it; the launcher offers no Korean";
    }
    for (const Archive& archive : archives) {
        if (LanguageOf(archive.name) != "KO") {
            continue;
        }
        const std::string opened = OpenedBy(names, archive.name);
        feature.details.push_back(archive.name + ": " + (archive.problem.empty() ? "holds " + Holdings(archive) : "not listed") +
                                  (opened.empty() ? ", not named in the executable" : ", opened by " + opened));
        feature.state = SurveyState::kAmbiguous;
        feature.reason = "Korean files are there; that this executable can select them is not proven, so the launcher offers no Korean";
    }
    if (!feature.details.empty()) {
        feature.details.push_back("executables without Korean name the suffix KO too, so the name alone proves nothing");
    }
    return feature;
}

// ----------------------------------------------------------- controller prompts ---

struct EntryPrint {
    bool found = false, read = false;
    uint32_t size = 0, crc = 0;
};

// A packed file says itself what it unpacks to, whatever the archive's table says.
uint64_t UnpackedSize(std::span<const uint8_t> stored) {
    if (stored.size() < 16 || std::string_view(reinterpret_cast<const char*>(stored.data()), 8) != "CRILAYLA") {
        return stored.size();
    }
    uint32_t size = 0;
    for (int i = 3; i >= 0; --i) {
        size = size << 8 | stored[8 + i];
    }
    return uint64_t(size) + 0x100;
}

EntryPrint PrintOf(const GameSource& source, const Archive& archive, const std::string& path) {
    EntryPrint print;
    const CpkEntry* entry = archive.contents.Find(path);
    if (!entry) {
        return print;
    }
    print.found = true;
    Bytes data;
    if (entry->size > kMaxEntry || entry->extract_size > kMaxEntry || !source.ReadRange(archive.name, entry->offset, entry->size, data) ||
        UnpackedSize(data) > kMaxEntry) {
        return print;
    }
    if (entry->compressed() || std::string_view(reinterpret_cast<const char*>(data.data()), std::min<size_t>(data.size(), 8)) == "CRILAYLA") {
        data = CrilaylaDecompress(data);
    }
    print.read = !data.empty();
    print.size = static_cast<uint32_t>(data.size());
    print.crc = Crc32(data);
    return print;
}

FeatureSurvey SurveyPrompts(const GameSource& source, const std::vector<Archive>& archives, const Selection& selection, const GameBuild* game,
                            std::span<const GameBuild> builds) {
    if (!Listed(archives)) {
        return NotChecked(kSurveyPrompts, kNoArchives);
    }
    struct Tally {
        const GameBuild* build = nullptr;
        size_t expected = 0, original = 0, different = 0, absent = 0, unread = 0;
        std::set<std::string> atlas; // the archives the patch takes the buttons of the interface from
    };
    constexpr std::string_view kAtlas = "gui/interface.ftx";
    std::map<std::pair<std::string, std::string>, EntryPrint> prints;
    std::set<std::string_view> patches;
    std::vector<Tally> tallies;
    for (const GameBuild& build : builds) {
        if ((game && &build != game) || !patches.insert(build.prompt_patch).second) {
            continue;
        }
        const std::optional<BlockPatch> patch = ParseBlockPatch(XboxPromptsPatch(build));
        if (!patch) {
            continue;
        }
        std::map<std::pair<std::string, std::string>, std::vector<const BlockPatchTarget*>> targets;
        for (const BlockPatchTarget& target : patch->targets) {
            targets[{target.archive, Lower(target.name)}].push_back(&target);
        }
        Tally tally;
        tally.build = &build;
        for (const auto& [place, wanted] : targets) {
            ++tally.expected;
            if (place.second == kAtlas) {
                tally.atlas.insert(place.first);
            }
            const Archive* archive = FindArchive(archives, place.first);
            if (!archive) {
                ++tally.absent;
                continue;
            }
            const auto [print, added] = prints.try_emplace(place);
            if (added) {
                print->second = PrintOf(source, *archive, place.second);
            }
            const EntryPrint& found = print->second;
            const bool original = std::any_of(wanted.begin(), wanted.end(), [&](const BlockPatchTarget* target) {
                return found.size == target->size && (found.crc == target->crc_before || found.crc == target->crc_after);
            });
            ++(!found.found ? tally.absent : !found.read ? tally.unread : original ? tally.original : tally.different);
        }
        tallies.push_back(std::move(tally));
    }
    if (tallies.empty()) {
        return NotChecked(kSurveyPrompts, "there is no patch to compare with");
    }
    const auto best = std::max_element(tallies.begin(), tallies.end(), [](const Tally& a, const Tally& b) {
        return std::pair(a.original * b.expected, a.different * b.expected) < std::pair(b.original * a.expected, b.different * a.expected);
    });
    FeatureSurvey feature{kSurveyPrompts, SurveyState::kMatched, {}, {}};
    feature.details.push_back(Format("closest patch: %s, %zu of %zu files are the ones it was made for, %zu differ, %zu missing, %zu unread",
                                     BuildKey(*best->build).c_str(), best->original, best->expected, best->different, best->absent, best->unread));
    std::vector<std::string> atlases, uncovered;
    for (const Archive& archive : archives) {
        if (archive.holds(kAtlas)) {
            atlases.push_back(archive.name);
            if (!best->atlas.contains(archive.name)) {
                uncovered.push_back(archive.name);
            }
        }
    }
    feature.details.push_back("Interface.ftx is in: " + (atlases.empty() ? "no archive" : Join(atlases)));
    for (const auto& [place, print] : prints) {
        if (place.second == kAtlas && print.read) {
            feature.details.push_back(Format("%s Interface.ftx: %u bytes, CRC32 %08x", place.first.c_str(), print.size, print.crc));
        }
    }
    if (best->original == best->expected) {
        if (game) {
            feature.state = SurveyState::kVerified;
            feature.reason = std::string("the files of ") + game->label;
        } else if (!uncovered.empty()) {
            feature.state = SurveyState::kAmbiguous;
            feature.reason = "the patch leaves out " + Join(uncovered) + ", and which one the game reads is not proven";
        } else {
            feature.reason = "every file of a known patch is there; the patch stays off for this build";
        }
    } else if (selection.update_alone && best->absent && !best->different) {
        feature.state = SurveyState::kNotChecked;
        feature.reason = kInBase + Format("%zu of the %zu files of the closest patch", best->absent, best->expected);
    } else if (best->original || best->different) {
        feature.state = SurveyState::kUnsupported;
        feature.reason = "no known patch fits every file";
    } else if (best->unread) {
        feature = NotChecked(kSurveyPrompts, "the files cannot be read");
    } else {
        feature.state = SurveyState::kMissing;
        feature.reason = "none of the files of a known patch is there";
    }
    return feature;
}

struct UnpackedTitle {
    uint32_t size = 0, crc = 0;
    std::vector<std::string> made; // nothing when it cannot be unpacked
};

std::mutex title_guard;
std::map<std::string, std::shared_future<UnpackedTitle>> titles_done;
TitleWork title_work;

// Unpacking an atlas is the survey's dearest step: equal stored bytes are unpacked once.
std::shared_future<UnpackedTitle> UnpackTitle(Bytes stored, bool packed, bool texture) {
    const std::string key = TitleKey(stored, texture);
    const std::lock_guard lock(title_guard);
    const auto found = titles_done.find(key);
    if (found != titles_done.end()) {
        ++title_work.reused;
        return found->second;
    }
    if (titles_done.size() >= kMostTitlesKept) {
        titles_done.clear();
    }
    ++title_work.unpacked;
    return titles_done[key] = std::async(std::launch::async, [data = std::move(stored), packed, texture]() mutable {
               if (packed) {
                   data = CrilaylaDecompress(data);
               }
               UnpackedTitle title;
               if (!data.empty()) {
                   title = {static_cast<uint32_t>(data.size()), Crc32(data), texture ? TitleTextureFacts(data) : TitleLayoutFacts(data)};
               }
               return title;
           }).share();
}

// Exit Game's label art and layout are made for these files, which differ by language and version.
std::vector<EntryFact> TitleFiles(const GameSource& source, const std::vector<Archive>& archives) {
    std::vector<std::pair<EntryFact, std::shared_future<UnpackedTitle>>> titles;
    uint64_t total = 0;
    for (const Archive& archive : archives) {
        for (const char* path : {"gui/title.ftx", "gui/title.mbs"}) {
            const CpkEntry* entry = archive.contents.Find(path);
            Bytes stored;
            if (!entry || total >= kMaxTitleBytes || entry->size > kMaxTitleEntry || entry->extract_size > kMaxTitleEntry ||
                !source.ReadRange(archive.name, entry->offset, entry->size, stored) || UnpackedSize(stored) > kMaxTitleEntry) {
                continue;
            }
            const bool packed = entry->compressed() || std::string_view(reinterpret_cast<const char*>(stored.data()), std::min<size_t>(stored.size(), 8)) == "CRILAYLA";
            total += UnpackedSize(stored);
            if (titles.size() >= kTitleWorkers) {
                titles[titles.size() - kTitleWorkers].second.wait();
            }
            titles.push_back({EntryFact{archive.name, path, 0, 0, {}}, UnpackTitle(std::move(stored), packed, std::string_view(path).ends_with(".ftx"))});
        }
    }
    std::vector<EntryFact> facts;
    for (auto& [fact, job] : titles) {
        const UnpackedTitle& title = job.get();
        if (!title.made.empty()) {
            fact.size = title.size;
            fact.crc = title.crc;
            fact.made = title.made;
            facts.push_back(std::move(fact));
        }
    }
    return facts;
}

size_t CountOverlaps(std::vector<CodeRange> sites) {
    std::sort(sites.begin(), sites.end(), [](const CodeRange& a, const CodeRange& b) { return a.offset < b.offset; });
    size_t overlaps = 0;
    uint64_t end = 0;
    for (const CodeRange& site : sites) {
        overlaps += site.offset < end;
        end = std::max(end, uint64_t(site.offset) + site.length);
    }
    return overlaps;
}

} // namespace

const char* SurveyStateName(SurveyState state) {
    switch (state) {
    case SurveyState::kVerified: return "VERIFIED";
    case SurveyState::kMatched: return "MATCHED";
    case SurveyState::kAmbiguous: return "AMBIGUOUS";
    case SurveyState::kMissing: return "MISSING";
    case SurveyState::kUnsupported: return "UNSUPPORTED";
    case SurveyState::kNotChecked: return "NOT CHECKED";
    }
    return "NOT CHECKED";
}

const char* PointStateName(PointState state) {
    switch (state) {
    case PointState::kVerified: return "VERIFIED";
    case PointState::kUnique: return "UNIQUE";
    case PointState::kAmbiguous: return "AMBIGUOUS";
    case PointState::kInvalid: return "INVALID";
    case PointState::kMissing: return "MISSING";
    case PointState::kUnresolved: return "UNRESOLVED";
    case PointState::kNotApplicable: return "NOT_APPLICABLE";
    }
    return "UNRESOLVED";
}

const FeatureSurvey* BuildSurvey::Find(std::string_view name) const {
    const auto found = std::find_if(features.begin(), features.end(), [&](const FeatureSurvey& feature) { return name == feature.name; });
    return found == features.end() ? nullptr : &*found;
}

size_t BuildSurvey::Count(SurveyState state) const {
    return static_cast<size_t>(std::count_if(features.begin(), features.end(), [&](const FeatureSurvey& f) { return f.state == state; }));
}

// As the installer does, only beside the executable of the package that has these modules.
static void RecognizeAlternateModule(FileIdentity& module, size_t index, const FileIdentity& eboot) {
    if (module.accepted() || eboot.packaging == 0 || !eboot.build || index >= eboot.build->alternate_modules.size() ||
        module.sha256 != eboot.build->alternate_modules[index]) {
        return;
    }
    module.kind = FileKind::kKnownVariant;
    module.build = eboot.build;
    module.exact = true;
    module.packaging = eboot.packaging;
    module.problem.clear();
}

GameExecutables ReadExecutables(const GameSource& source, const std::string& sfo, std::span<const GameBuild> builds) {
    GameExecutables files;
    files.named = CheckSfoIdentity(sfo, builds).build;
    const std::string title = SfoString(sfo, "TITLE_ID");
    files.eboot.read = source.Read("eboot.bin", kMaxExecutable, files.eboot.bytes);
    if (files.eboot.read) {
        files.eboot.identity = IdentifyExecutable(files.eboot.bytes, files.named, title, builds);
    }
    for (size_t i = 0; i < files.modules.size(); ++i) {
        GameExecutables::File& module = files.modules[i];
        module.read = source.Read(std::string("sce_module/") + kBundledModules[i], kMaxModule, module.bytes);
        if (module.read) {
            module.identity = IdentifyModule(module.bytes, i, files.named, title, builds);
            RecognizeAlternateModule(module.identity, i, files.eboot.identity);
        }
    }
    return files;
}

TitleWork TitleWorkSoFar() {
    const std::lock_guard lock(title_guard);
    return title_work;
}

void ForgetTitleWork() {
    const std::lock_guard lock(title_guard);
    titles_done.clear();
    title_work = {};
}

BuildSurvey SurveyBuild(const GameSource& source, const std::string& sfo, const GameExecutables& files, std::span<const GameBuild> builds) {
    Code code;
    code.build = files.eboot.identity.build;
    if (!files.eboot.read || !Whole(files.eboot.identity.kind)) {
        code.unavailable = files.eboot.read ? "eboot.bin: " + files.eboot.identity.problem : "eboot.bin is missing or cannot be read";
    } else {
        code.image = LinkGameImage([&](const std::string& path, Bytes& bytes) {
            const GameExecutables::File* file = path == "eboot.bin" ? &files.eboot : nullptr;
            for (size_t i = 0; i < files.modules.size(); ++i) {
                file = path == std::string("sce_module/") + kBundledModules[i] ? &files.modules[i] : file;
            }
            if (!file || !file->read) {
                return false;
            }
            bytes = file->bytes;
            return true;
        });
        code.unavailable = code.image.error;
        for (const auto& [address, size, flags] : code.image.segments) {
            if (flags & 1) {
                code.executable.push_back({static_cast<uint32_t>(address), static_cast<uint32_t>(size)});
            }
        }
    }
    const std::vector<SourceEntry> listed = source.Files();
    const Selection selection = SelectionOf(listed, sfo, builds);
    const std::vector<Archive> archives = ReadArchives(source, listed);
    const std::vector<std::string> names = NamesInExecutable(code.image);
    const GameBuild* game = files.eboot.identity.accepted() && files.named == files.eboot.identity.build ? files.named : nullptr;

    BuildSurvey survey;
    survey.update_alone = selection.update_alone;
    survey.features.push_back(SurveyBootImage(code, files, selection));
    survey.features.push_back(SurveyImports(code));
    survey.features.push_back(SurveyModules(code, files, selection, builds));
    for (FeatureSurvey& feature : SurveyCodeFeatures(code, builds)) {
        survey.features.push_back(std::move(feature));
    }
    survey.features.push_back(SurveyPrompts(source, archives, selection, game, builds));
    survey.features.push_back(SurveyLanguages(sfo, archives, names, selection, game, builds));
    survey.features.push_back(SurveyKorean(archives, names, selection));
    survey.features.push_back(SurveyLocation(kSurveyText, kTextEntries, archives, selection, game));
    survey.features.push_back(SurveyLocation(kSurveyInterface, kInterfaceEntries, archives, selection, game));
    survey.features.push_back(SurveyVoices(archives, selection, game));
    survey.archives = DescribeArchives(archives);
    survey.title_files = TitleFiles(source, archives);
    for (const Archive& archive : archives) {
        if (!archive.problem.empty()) {
            survey.unlisted.push_back(archive.name);
        } else if (HoldsFont(archive)) {
            survey.fonts.push_back(archive.name);
        }
    }
    survey.code = std::move(code.map);
    survey.code.looked = !code.image.bytes.empty();
    survey.code.linked = survey.code.looked && code.image.error.empty();
    survey.code.problem = code.unavailable;
    survey.code.build = code.build;
    survey.code.size = code.image.bytes.size();
    survey.code.entry = code.image.entry;

    constexpr size_t kComparedForms = 4;
    survey.compared_forms = code.forms.empty() ? 0 : kComparedForms;
    for (const auto& [key, shared] : code.forms) {
        survey.shared_forms = std::max(survey.shared_forms, shared);
    }
    for (const auto& [key, shared] : code.forms) {
        if (shared && shared == survey.shared_forms) {
            survey.closest.push_back(key);
        }
    }
    survey.patch_sites = code.sites.size();
    survey.overlapping_sites = CountOverlaps(code.sites);
    return survey;
}

} // namespace tsr
