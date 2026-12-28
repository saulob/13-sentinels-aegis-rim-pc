#include "build_map.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <iterator>
#include <optional>
#include <utility>

#include "cheat_sites.h"
#include "game_files.h"
#include "wide_view.h"

#ifndef TSR_PORT_VERSION
#define TSR_PORT_VERSION "0"
#endif

namespace tsr {
namespace {

constexpr size_t kLongLine = 900, kMostUnavailable = 200, kMostNamed = 12;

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

std::string Join(const std::vector<std::string>& items, const char* between = ", ", size_t most = SIZE_MAX) {
    std::string text;
    for (size_t i = 0; i < items.size() && i < most; ++i) {
        text += (text.empty() ? "" : between) + items[i];
    }
    return items.size() > most ? text + " and " + std::to_string(items.size() - most) + " more" : text;
}

// The supported builds have letters in the map: A is the first one.
std::string LetterOf(size_t build) {
    return build < 26 ? std::string(1, static_cast<char>('A' + build)) : "#" + std::to_string(build + 1);
}
std::string LetterOf(std::string_view key, std::span<const GameBuild> builds) {
    for (size_t i = 0; i < builds.size(); ++i) {
        if (BuildKey(builds[i]) == key) {
            return LetterOf(i);
        }
    }
    return std::string(key);
}

std::string Distance(uint32_t here, uint32_t there) {
    return here < there ? Format("-0x%x", there - here) : Format("+0x%x", here - there);
}

// ------------------------------------------------------------------- the files ---

enum class FileMatch { kSame, kRepackaged, kContents, kLayout, kHeader, kUnknown, kInvalid, kAbsent };

const char* FileMatchText(FileMatch match) {
    switch (match) {
    case FileMatch::kSame: return "IDENTICAL, the file of a supported build";
    case FileMatch::kRepackaged: return "REPACKAGED, everything loaded is a supported file's; packaging or parts never loaded differ";
    case FileMatch::kContents: return "CONTENTS_DIFFER, laid out like a supported file, with other contents that are loaded";
    case FileMatch::kLayout: return "LAYOUT_DIFFERS, no supported file has its segments at these places in these sizes";
    case FileMatch::kHeader: return "HEADER_DIFFERS, every loaded segment is a supported file's; its type, entry or alignment is not";
    case FileMatch::kUnknown: return "INCONCLUSIVE, whole, but its canonical identity cannot be told";
    case FileMatch::kInvalid: return "INVALID, it cannot be read as an executable";
    case FileMatch::kAbsent: return "UNAVAILABLE, not in the selection or unreadable";
    }
    return "";
}

struct ReferenceFile {
    std::string identity;
    std::vector<std::string> builds; // letters
    std::span<const SegmentReference> segments;
    size_t equal = 0, placed = 0;
};

bool SamePlace(const SegmentPrint& segment, const SegmentReference& known) {
    const ProgramHeader& p = segment.header;
    return p.type == known.type && p.flags == known.flags && p.vaddr == known.address && p.filesz == known.size && p.memsz == known.memory;
}

struct FileMap {
    std::string name; // without its folder
    const GameExecutables::File* file = nullptr;
    FileMatch match = FileMatch::kAbsent;
    std::vector<SegmentPrint> segments;
    std::vector<ReferenceFile> references;
    std::vector<const ReferenceFile*> closest;
    std::string problem;
};

std::span<const SegmentReference> SegmentsOf(std::string_view identity, std::span<const SegmentReference> references) {
    const auto first = std::find_if(references.begin(), references.end(), [&](const auto& segment) { return identity == segment.file; });
    const auto last = std::find_if(first, references.end(), [&](const auto& segment) { return identity != segment.file; });
    return references.subspan(static_cast<size_t>(first - references.begin()), static_cast<size_t>(last - first));
}

// `module` < 0 is eboot.bin.
std::vector<ReferenceFile> ReferenceFiles(int module, const BuildMapInput& input) {
    std::vector<ReferenceFile> files;
    for (size_t b = 0; b < input.builds.size(); ++b) {
        const GameBuild& build = input.builds[b];
        std::vector<std::string_view> identities;
        const auto add = [&](std::span<const char* const> list, size_t from, size_t step) {
            for (size_t i = from; i < list.size(); i += step) {
                identities.push_back(list[i]);
            }
        };
        if (module < 0) {
            identities.push_back(build.eboot_canonical_sha256);
            add(build.alternate_canonical_sha256, 0, 1);
        } else {
            const size_t index = static_cast<size_t>(module);
            if (index < build.module_canonical_sha256.size()) {
                identities.push_back(build.module_canonical_sha256[index]);
            }
            add(build.alternate_modules, index, std::size(kBundledModules));
        }
        for (const std::string_view identity : identities) {
            auto file = std::find_if(files.begin(), files.end(), [&](const ReferenceFile& known) { return known.identity == identity; });
            if (identity.empty()) {
                continue;
            }
            if (file == files.end()) {
                files.push_back({std::string(identity), {}, SegmentsOf(identity, input.references)});
                file = files.end() - 1;
            }
            if (file->builds.empty() || file->builds.back() != LetterOf(b)) {
                file->builds.push_back(LetterOf(b));
            }
        }
    }
    return files;
}

FileMatch MatchOf(const FileMap& map) {
    const FileIdentity& found = map.file->identity;
    if (!map.file->read) {
        return FileMatch::kAbsent;
    }
    if (found.kind != FileKind::kUnknown && !found.build) {
        return FileMatch::kInvalid;
    }
    if (found.build) {
        return found.exact ? FileMatch::kSame : FileMatch::kRepackaged;
    }
    if (found.canonical_sha256.empty() || map.segments.empty()) {
        return FileMatch::kUnknown;
    }
    bool placed = false;
    for (const ReferenceFile& known : map.references) {
        const bool alike = known.segments.size() == map.segments.size() && known.placed == map.segments.size();
        if (alike && known.equal == map.segments.size()) {
            return FileMatch::kHeader;
        }
        placed = placed || alike;
    }
    return placed ? FileMatch::kContents : FileMatch::kLayout;
}

FileMap MapFile(int module, const BuildMapInput& input) {
    FileMap map;
    map.name = module < 0 ? "eboot.bin" : kBundledModules[module];
    map.file = module < 0 ? &input.files.eboot : &input.files.modules[static_cast<size_t>(module)];
    map.references = ReferenceFiles(module, input);
    if (map.file->read) {
        const SelfImage image = ReadSelf(map.file->bytes);
        map.problem = image.problem.empty() ? map.file->identity.problem : image.problem;
        if (image.state == SelfState::kWhole) {
            map.segments = LoadedSegments(image);
        }
    }
    size_t most = 0;
    for (ReferenceFile& known : map.references) {
        for (const SegmentPrint& segment : map.segments) {
            const auto same = [&](const SegmentReference& other) { return SamePlace(segment, other); };
            const auto placed = std::find_if(known.segments.begin(), known.segments.end(), same);
            known.placed += placed != known.segments.end();
            known.equal += std::any_of(known.segments.begin(), known.segments.end(), [&](const auto& other) { return same(other) && segment.sha256 == other.sha256; });
        }
        most = std::max(most, known.equal * 1000 + known.placed);
    }
    for (const ReferenceFile& known : map.references) {
        if (most && known.equal * 1000 + known.placed == most) {
            map.closest.push_back(&known);
        }
    }
    map.match = MatchOf(map);
    return map;
}

std::vector<std::string> LettersOf(const std::vector<ReferenceFile>& files, const auto& wanted) {
    std::vector<std::string> letters;
    for (const ReferenceFile& file : files) {
        if (wanted(file)) {
            letters.insert(letters.end(), file.builds.begin(), file.builds.end());
        }
    }
    std::sort(letters.begin(), letters.end());
    letters.erase(std::unique(letters.begin(), letters.end()), letters.end());
    return letters;
}

void DescribeFile(std::vector<std::string>& lines, const FileMap& map) {
    std::string line = "  file " + map.name + ": " + FileMatchText(map.match);
    const std::string& canonical = map.file->identity.canonical_sha256;
    if (map.match == FileMatch::kSame || map.match == FileMatch::kRepackaged) {
        line += ": " + Join(LettersOf(map.references, [&](const ReferenceFile& known) {
            return known.identity == canonical || known.identity == map.file->identity.sha256;
        }), " ");
        lines.push_back(line);
        return;
    }
    if (map.match == FileMatch::kInvalid || map.match == FileMatch::kUnknown) {
        lines.push_back(line + (map.problem.empty() ? "" : ": " + map.problem));
        return;
    }
    if (map.match == FileMatch::kAbsent) {
        lines.push_back(line);
        return;
    }
    if (!map.closest.empty()) {
        std::vector<std::string> letters;
        for (const ReferenceFile* known : map.closest) {
            letters.insert(letters.end(), known->builds.begin(), known->builds.end());
        }
        line += Format("; closest %s with %zu equal and %zu equally placed of %zu loaded segments", Join(letters, " ").c_str(), map.closest.front()->equal,
                       map.closest.front()->placed, map.segments.size());
    }
    lines.push_back(line);
    for (const SegmentPrint& segment : map.segments) {
        const auto letters = [&](bool contents) {
            return Join(LettersOf(map.references, [&](const ReferenceFile& known) {
                return std::any_of(known.segments.begin(), known.segments.end(), [&](const SegmentReference& other) {
                    return contents ? segment.sha256 == other.sha256 : SamePlace(segment, other);
                });
            }), " ");
        };
        const std::string placed = letters(false), equal = segment.header.filesz ? letters(true) : std::string();
        lines.push_back(Format("  segment %s %zu: ELF offset 0x%llx, align 0x%llx, place and size of %s, contents of %s", map.name.c_str(), segment.index,
                               static_cast<unsigned long long>(segment.header.offset), static_cast<unsigned long long>(segment.header.align),
                               placed.empty() ? "none" : placed.c_str(), !segment.header.filesz ? "nobody, it is empty" : equal.empty() ? "none" : equal.c_str()));
    }
}

// ------------------------------------------------------------------ the places ---

std::vector<std::string> ReferenceLetters(const BuildMapInput& input) {
    std::vector<std::string> letters;
    for (const std::string& key : input.survey.code.compared) {
        letters.push_back(LetterOf(key, input.builds));
    }
    return letters;
}

std::string DescribePoint(const SurveyedPoint& point, const BuildMapInput& input, const std::vector<std::string>& letters) {
    const CodePoint& found = point.found;
    std::string line = Format("  point %s / %s: %s", point.feature, found.name, PointStateName(point.state));
    if (!found.expected) {
        return line;
    }
    line += Format(", expected %u, found %u", found.expected, found.found);
    if (found.found) {
        line += Format(", at 0x%x", found.offset);
    }
    if (found.length) {
        line += Format(", length %u", found.length);
    }
    std::string known;
    for (size_t i = 0; i < point.known.size() && i < letters.size(); ++i) {
        const uint32_t there = point.known[i];
        known += " " + letters[i] + (!there ? "=none" : found.found ? Distance(found.offset, there) : Format("=0x%x", there));
    }
    line += known.empty() ? "" : ", from" + known;
    if (found.problem) {
        line += std::string("; ") + found.problem;
    }
    if (found.needs) {
        line += std::string("; hangs on ") + found.needs;
    }
    if (found.found && found.found_by) {
        line += std::string("; found by ") + found.found_by + (found.found_from ? std::string(" ") + found.found_from : "");
        if (found.full_score) {
            line += Format(", %u of %u, next best %u", found.score, found.full_score, found.next_score);
        }
    }
    if (!found.found && found.alike_offset) {
        line += Format("; the structure at 0x%x agrees %u of %u, next best %u: not told apart", found.alike_offset, found.score, found.full_score, found.next_score);
    }
    if (!found.found && found.near_matching) {
        line += Format("; closest at 0x%x, %u of %u bytes, %u such places", found.near_offset, found.near_matching, found.near_fixed, found.near_places);
    }
    if (!found.found && found.other_form) {
        line += Format("; the form of %s is at 0x%x", LetterOf(found.other_form, input.builds).c_str(), found.other_offset);
    }
    return line;
}

// Only for code that is no supported build's; the other has its table.
void DescribeLzcnt(std::vector<std::string>& lines, const BuildMapInput& input) {
    const CodeMap& code = input.survey.code;
    if (code.build || code.lzcnt.empty()) {
        return;
    }
    const auto strange = std::count_if(code.lzcnt.begin(), code.lzcnt.end(), [](const LzcntSite& site) { return !site.length; });
    lines.push_back(Format("  lzcnt: %zu places as offset+length=build.shape of its table, %zu without a known shape (offset alone)", code.lzcnt.size(),
                           static_cast<size_t>(strange)));
    std::string line = "  lzcnt:";
    for (const LzcntSite& site : code.lzcnt) {
        line += site.length ? Format(" 0x%x+%u=%s.%u", site.offset, site.length, LetterOf(lzcnt_builds[site.build].build, input.builds).c_str(), site.shape)
                            : Format(" 0x%x", site.offset);
        if (line.size() > kLongLine) {
            lines.push_back(std::exchange(line, "  lzcnt:"));
        }
    }
    if (line.back() != ':') {
        lines.push_back(line);
    }
    for (const LzcntSite& site : code.lzcnt) {
        if (site.others || site.entered) {
            lines.push_back(Format("  lzcnt cut 0x%x+%u: instruction at 0x%x%s%s", site.offset, site.length, site.instruction,
                                   site.others ? Format(", %u other known cuts fit the same instruction", site.others).c_str() : "",
                                   site.entered ? ", a jump leads into it: it cannot be replaced whole" : ""));
        }
    }
}

// How the letters are laid out, never what they look like.
void DescribeLetters(std::vector<std::string>& lines, const CodeMap& code) {
    for (const mods::GlyphTable& table : code.letters) {
        lines.push_back(Format("  letters at 0x%llx: of %s; first page of %zu bytes, SHA-256 %s; %zu letters, %zu beyond ASCII, last atlas cell %u; %s",
                               static_cast<unsigned long long>(table.address), table.known ? table.known : "no known build", mods::kGlyphPageSize, table.sha256.c_str(),
                               table.letters, table.letters_beyond_ascii, table.last_cell,
                               table.pages ? Format("%zu pages up to the next table", table.pages).c_str() : "the number of pages is not known"));
    }
}

// ----------------------------------------------------- beside the supported builds ---

struct ReferenceTally {
    std::string letter;
    size_t same = 0, moved = 0, absent = 0, unfound = 0, spacings = 0, kept = 0, segments = 0, placed = 0, modules = 0, fonts = 0, verified = 0;
    bool identical = false;
    std::vector<int64_t> distances;
    std::vector<std::string> fitting;
};

ReferenceTally TallyOf(size_t compared, const BuildMapInput& input, const std::vector<FileMap>& files) {
    ReferenceTally tally;
    const CodeMap& code = input.survey.code;
    const std::string letter = tally.letter = LetterOf(code.compared[compared], input.builds);
    const SurveyedPoint* before = nullptr;
    int64_t distance_before = 0;
    for (const SurveyedPoint& point : code.points) {
        const uint32_t there = point.known[compared];
        if (!there || point.found.found != 1 || point.state == PointState::kInvalid) {
            tally.absent += !there;
            tally.unfound += there != 0;
            continue;
        }
        const int64_t distance = int64_t(point.found.offset) - int64_t(there);
        ++(distance ? tally.moved : tally.same);
        tally.verified += point.state == PointState::kVerified;
        tally.fonts += std::string_view(point.feature) == kSurveyFonts;
        if (std::find(tally.distances.begin(), tally.distances.end(), distance) == tally.distances.end()) {
            tally.distances.push_back(distance);
        }
        if (before && before->feature == point.feature) {
            ++tally.spacings;
            tally.kept += distance == distance_before;
        }
        before = &point;
        distance_before = distance;
    }
    for (size_t i = 0; i < files.size(); ++i) {
        for (const ReferenceFile& known : files[i].references) {
            if (std::find(known.builds.begin(), known.builds.end(), letter) == known.builds.end()) {
                continue;
            }
            const FileIdentity& found = files[i].file->identity;
            if (!i) {
                tally.segments = std::max(tally.segments, known.equal);
                tally.placed = std::max(tally.placed, known.placed);
                tally.identical |= known.identity == found.canonical_sha256 || known.identity == found.sha256;
            } else {
                tally.modules += known.identity == found.canonical_sha256 || known.identity == found.sha256;
            }
        }
    }
    for (const FittingBuilds& fit : code.fitting) {
        if (std::find(fit.builds.begin(), fit.builds.end(), code.compared[compared]) != fit.builds.end()) {
            tally.fitting.push_back(fit.feature);
        }
    }
    return tally;
}

std::string LeadersOf(const std::vector<ReferenceTally>& tallies, const auto& amount) {
    size_t most = 0;
    std::vector<std::string> letters;
    for (const ReferenceTally& tally : tallies) {
        const size_t here = amount(tally);
        if (here > most) {
            most = here;
            letters.clear();
        }
        if (here && here == most) {
            letters.push_back(tally.letter);
        }
    }
    return letters.empty() ? "none" : Join(letters, " ") + Format(" (%zu)", most);
}

// The spacing between a feature's places tells whose code it is; single equal offsets can be chance, and files or letters can be
// another edition's.
std::string ClosestReference(const std::vector<ReferenceTally>& tallies) {
    constexpr size_t kLeastKept = 3;
    size_t kept = 0;
    for (const ReferenceTally& tally : tallies) {
        kept = std::max(kept, tally.kept);
    }
    std::vector<std::string> closest, reasons;
    bool any = false;
    for (const ReferenceTally& tally : tallies) {
        any = any || tally.identical || tally.same + tally.moved + tally.segments;
        if (tally.identical || (kept >= kLeastKept && tally.kept == kept)) {
            closest.push_back(tally.letter);
            reasons.push_back(Format("%s keeps %zu of %zu spacings, has %zu places at the same offset and %zu equal segments", tally.letter.c_str(), tally.kept,
                                     tally.spacings, tally.same, tally.segments));
        }
    }
    if (!any) {
        return "none";
    }
    const std::string lead = closest.empty()     ? Format("inconclusive; no reference keeps the spacing of %zu places", kLeastKept)
                             : closest.size() > 1 ? Join(closest, " ") + "; equally close: " + Join(reasons, "; ")
                                                  : closest.front() + "; " + reasons.front();
    return lead + "; evidence only, none of its tables is used for this game";
}

void DescribeReferences(std::vector<std::string>& lines, const BuildMapInput& input, const std::vector<FileMap>& files) {
    std::vector<ReferenceTally> tallies;
    const CodeMap& code = input.survey.code;
    for (size_t i = 0; i < code.compared.size(); ++i) {
        tallies.push_back(TallyOf(i, input, files));
        const ReferenceTally& tally = tallies.back();
        lines.push_back(Format("  reference %s: %zu places at the same offset, %zu moved, %zu it has and this code has not once, %zu it has not; %zu distances, "
                               "spacing kept %zu of %zu; %zu of %zu eboot.bin segments and %zu of %zu modules equal; "
                               "%zu segments equally placed, %zu font pages the same, %zu of its places accepted by their feature's check; its registered places fit: %s",
                               LetterOf(code.compared[i], input.builds).c_str(), tally.same, tally.moved, tally.unfound, tally.absent, tally.distances.size(),
                               tally.kept, tally.spacings, tally.segments, files.front().segments.size(), tally.modules, files.size() - 1,
                               tally.placed, tally.fonts, tally.verified, tally.fitting.empty() ? "nothing" : Join(tally.fitting).c_str()));
    }
    if (!tallies.empty()) {
        const auto by = [&](const char* part, const auto& amount) { return std::string(part) + " " + LeadersOf(tallies, amount); };
        lines.push_back("  closest by part: " + Join({by("identity", [](const ReferenceTally& t) { return size_t(t.identical); }),
                                                      by("segments", [](const ReferenceTally& t) { return t.segments; }),
                                                      by("layout", [](const ReferenceTally& t) { return t.placed; }),
                                                      by("modules", [](const ReferenceTally& t) { return t.modules; }),
                                                      by("letters", [](const ReferenceTally& t) { return t.fonts; }),
                                                      by("registered features", [](const ReferenceTally& t) { return t.fitting.size(); }),
                                                      by("spacing", [](const ReferenceTally& t) { return t.kept; }),
                                                      by("offsets", [](const ReferenceTally& t) { return t.same; })}));
    }
    lines.push_back("  closest reference: " + ClosestReference(tallies));
}

std::vector<std::string> Overlaps(const CodeMap& code) {
    std::vector<ReplacedCode> sites = code.replaced;
    std::stable_sort(sites.begin(), sites.end(), [](const ReplacedCode& a, const ReplacedCode& b) { return a.range.offset < b.range.offset; });
    std::vector<std::string> found;
    for (size_t i = 1; i < sites.size(); ++i) {
        const ReplacedCode &a = sites[i - 1], &b = sites[i];
        if (b.range.offset < uint64_t(a.range.offset) + a.range.length) {
            found.push_back(Format("%s and %s at 0x%x", a.feature, b.feature, b.range.offset));
        }
    }
    return found;
}

// ---------------------------------------------------------------- the features ---

constexpr uint64_t Sites(std::initializer_list<int> sites) {
    uint64_t mask = 0;
    for (const int site : sites) {
        mask |= 1ull << site;
    }
    return mask;
}
constexpr uint64_t kEverySite = (1ull << WIDE_SITE_COUNT) - 1, kConversions = 3ull << WIDE_SITE_COUNT;

struct FeatureNeed {
    const char* name;
    const char* survey = nullptr; // whose places it needs, or else whose finding it goes by
    uint64_t places = ~0ull;      // of them, by their order
    const char* also = nullptr;   // a second one it needs whole
    const char* note = nullptr;
};
constexpr char kFollowsTarget[] = "the game's own code follows the render target";
constexpr char kGameOwn[] = "the game's own code, which needs no place";
constexpr FeatureNeed kNeeds[] = {
    {"Skip Intro", kSurveySkipIntro},
    {"Exit Game", kSurveyExitGame, ~0ull, nullptr, "its label art is made for the title files below"},
    {"Render Resolution", kSurveyResolution},
    {"Render Resolution Native", nullptr, 0, nullptr, kGameOwn},
    {"Render Resolution 480p", kSurveyResolution},
    {"Render Resolution 720p", kSurveyResolution},
    {"Render Resolution 1440p", kSurveyResolution},
    {"Render Resolution 1800p", kSurveyResolution},
    {"Render Resolution 4K", kSurveyResolution},
    {"True Ultrawide", kSurveyWideView, kEverySite, kSurveyResolution},
    {"True Aspect Ratio", kSurveyWideView, kEverySite, kSurveyResolution},
    {"Remembrance camera", kSurveyWideView, Sites({WIDE_SITE_PROJECTION, WIDE_SITE_LIMIT_FOV, WIDE_SITE_LIMIT_SHAPE}), kSurveyResolution, kFollowsTarget},
    {"Destruction camera", kSurveyWideView, Sites({WIDE_SITE_PROJECTION, WIDE_SITE_PASSES}), kSurveyResolution, kFollowsTarget},
    {"Coordinate conversion", kSurveyWideView, kConversions, nullptr, "nothing is replaced there"},
    {"Culling", kSurveyWideView, Sites({WIDE_SITE_MARKER, WIDE_SITE_LIMIT_FOV, WIDE_SITE_LIMIT_SHAPE}), nullptr, kFollowsTarget},
    {"HUD", kSurveyWideView, Sites({WIDE_SITE_PROJECTION, WIDE_SITE_MARKER})},
    {"Transitions", kSurveyWideView,
     Sites({WIDE_SITE_COPY_0, WIDE_SITE_COPY_1, WIDE_SITE_COPY_2, WIDE_SITE_COPY_3, WIDE_SITE_COPY_4, WIDE_SITE_TILE_ROWS, WIDE_SITE_TILE_LOW,
            WIDE_SITE_TILE_HIGH, WIDE_SITE_TILE_COLUMNS, WIDE_SITE_TILE_TOP, WIDE_SITE_TILE_LEFT, WIDE_SITE_TILE_TEXTURE})},
    {"Fades", kSurveyWideView, Sites({WIDE_SITE_FILL, WIDE_SITE_GRADIENT})},
    {"Save thumbnails", kSurveyThumbnails},
    {"Japanese Menu Buttons", kSurveyMenuButtons},
    {"Xbox icons", kSurveyPrompts, 0},
    {"PlayStation icons", nullptr, 0, nullptr, "the game's own files"},
    {"Mods", nullptr, 0, nullptr, "files laid over the archives; a mod names the builds it is for"},
    {"Translations", kSurveyText, 0, kSurveyFonts, "the second need only for one with letters of its own"},
    {"Fonts", kSurveyFonts},
    {"Regional resources", kSurveyLanguages, 0},
    {"LZCNT", kSurveyCpu, 0, nullptr, "only on processors without it"},
    {"CPU compatibility", nullptr, 0, nullptr, "every other instruction is emulated where the processor lacks it, in any executable"},
    {"Loader dependencies", kSurveyImports, 0, kSurveyBootImage},
    {"Other patches", nullptr, 0, nullptr, "none is tied to a build"},
};
constexpr CheatId kCheatOrder[] = {CHEAT_INFINITE_HEALTH,       CHEAT_INFINITE_EP,          CHEAT_MAX_META_CHIPS,       CHEAT_INFINITE_TERMINAL_HEALTH,
                                   CHEAT_NO_BRAIN_OVERLOAD,     CHEAT_INSTANT_WEAPON_COOLDOWN, CHEAT_INFINITE_META_SKILLS, CHEAT_DAMAGE_MULTIPLIER,
                                   CHEAT_EXPERIENCE_MULTIPLIER, CHEAT_META_CHIPS_MULTIPLIER, CHEAT_ONE_HIT_KILL};
static_assert(std::size(kCheatOrder) == CHEAT_COUNT);

PointState Worse(PointState a, PointState b) {
    const auto weight = [](PointState state) {
        switch (state) {
        case PointState::kNotApplicable: return 0;
        case PointState::kVerified: return 1;
        case PointState::kUnique: return 2;
        case PointState::kUnresolved: return 3;
        case PointState::kInvalid: return 4;
        case PointState::kAmbiguous: return 5;
        case PointState::kMissing: return 6;
        }
        return 3;
    };
    return weight(a) < weight(b) ? b : a;
}

PointState StateOf(SurveyState state) {
    switch (state) {
    case SurveyState::kVerified: return PointState::kVerified;
    case SurveyState::kMatched: return PointState::kUnique;
    case SurveyState::kAmbiguous: return PointState::kAmbiguous;
    case SurveyState::kMissing: return PointState::kMissing;
    case SurveyState::kUnsupported: return PointState::kInvalid;
    case SurveyState::kNotChecked: return PointState::kUnresolved;
    }
    return PointState::kUnresolved;
}

struct FeatureVerdict {
    std::string name;
    PointState state = PointState::kNotApplicable;
    std::vector<std::string> open; // the places that are not there once and right
    std::string note;
};

void AddNeed(FeatureVerdict& verdict, const char* survey, uint64_t places, const BuildMapInput& input) {
    const FeatureSurvey* finding = input.survey.Find(survey);
    size_t index = 0, looked = 0;
    if (places) {
        for (const SurveyedPoint& point : input.survey.code.points) {
            if (std::string_view(point.feature) != survey) {
                continue;
            }
            if (index < 64 && places >> index & 1) {
                ++looked;
                verdict.state = Worse(verdict.state, point.state);
                if (point.state != PointState::kVerified && point.state != PointState::kUnique && point.state != PointState::kNotApplicable) {
                    verdict.open.push_back(point.found.name);
                }
            }
            ++index;
        }
    }
    if (places && !looked) {
        verdict.state = Worse(verdict.state, PointState::kUnresolved);
        verdict.open.push_back(std::string(survey) + (input.survey.code.problem.empty() ? "" : ": " + input.survey.code.problem));
    } else if (finding && (!places || (finding->state == SurveyState::kUnsupported && (places == ~0ull || places == kEverySite)))) {
        const PointState state = StateOf(finding->state);
        verdict.state = Worse(verdict.state, state);
        if (state != PointState::kVerified && state != PointState::kUnique) {
            verdict.open.push_back(std::string(survey) + ": " + finding->reason);
        }
    }
}

std::vector<FeatureVerdict> JudgeFeatures(const BuildMapInput& input) {
    std::vector<FeatureVerdict> verdicts;
    for (const FeatureNeed& need : kNeeds) {
        FeatureVerdict verdict{need.name, PointState::kNotApplicable, {}, need.note ? need.note : ""};
        if (need.survey) {
            AddNeed(verdict, need.survey, need.places, input);
        }
        if (need.also) {
            const bool points = std::string_view(need.also) != kSurveyBootImage;
            AddNeed(verdict, need.also, points ? ~0ull : 0, input);
        }
        for (const UndecidedNeed& undecided : input.survey.code.undecided) {
            if (need.survey == kSurveyWideView && need.places == kEverySite && std::string_view(undecided.feature) == need.survey) {
                verdict.note += (verdict.note.empty() ? "" : "; ") + std::string(undecided.what);
            }
        }
        verdicts.push_back(std::move(verdict));
    }
    for (const CheatId cheat : kCheatOrder) {
        FeatureVerdict verdict{std::string("Cheat ") + cheat_info(cheat)->name, PointState::kNotApplicable, {}, {}};
        AddNeed(verdict, kSurveyCheats, cheat_sites_needed(cheat), input);
        for (const UndecidedNeed& undecided : input.survey.code.undecided) {
            if (std::string_view(undecided.feature) == kSurveyCheats) {
                verdict.note = undecided.what;
            }
        }
        verdicts.push_back(std::move(verdict));
    }
    return verdicts;
}

std::string NamesIn(const std::vector<FeatureVerdict>& verdicts, std::initializer_list<PointState> states) {
    std::vector<std::string> names;
    for (const FeatureVerdict& verdict : verdicts) {
        if (std::find(states.begin(), states.end(), verdict.state) != states.end()) {
            names.push_back(verdict.name);
        }
    }
    return names.empty() ? "none" : Join(names);
}

// ----------------------------------------------------------------- the verdict ---

// Whether the executables are still the ones that were read, so that no line speaks of two different files.
std::string ChangedMeanwhile(const BuildMapInput& input) {
    const auto differs = [&](const std::string& path, const GameExecutables::File& file) {
        std::vector<uint8_t> now;
        const bool read = input.source.Read(path, file.read ? file.bytes.size() : 0, now);
        return file.read && (!read || Sha256Hex(now) != file.identity.sha256);
    };
    std::vector<std::string> changed;
    if (differs("eboot.bin", input.files.eboot)) {
        changed.push_back("eboot.bin");
    }
    for (size_t i = 0; i < input.files.modules.size(); ++i) {
        if (differs(std::string("sce_module/") + kBundledModules[i], input.files.modules[i])) {
            changed.push_back(kBundledModules[i]);
        }
    }
    return Join(changed);
}

std::vector<std::string> Unavailable(const BuildMapInput& input, const std::vector<FileMap>& files) {
    std::vector<std::string> missing;
    for (size_t i = 0; i < files.size(); ++i) {
        const FileMap& file = files[i];
        if (file.match == FileMatch::kAbsent) {
            const std::string path = i ? "sce_module/" + file.name : file.name;
            const bool listed = std::any_of(input.listed.begin(), input.listed.end(), [&](const SourceEntry& entry) { return entry.path == path; });
            missing.push_back(file.name + (listed ? " cannot be read" : input.survey.update_alone ? " is not in this update; it may be in its base game" : " is not in the selection"));
        } else if (file.match == FileMatch::kInvalid || file.match == FileMatch::kUnknown) {
            missing.push_back(file.name + " has no canonical identity: " + (file.problem.empty() ? "unknown reason" : file.problem));
        }
    }
    if (!input.survey.code.looked) {
        missing.push_back("the code was not looked into: " + input.survey.code.problem);
    } else if (!input.survey.code.linked) {
        missing.push_back("the executable was looked into without its modules: " + input.survey.code.problem);
    }
    for (const std::string& archive : input.survey.unlisted) {
        missing.push_back("the contents of " + archive + " cannot be listed");
    }
    if (input.survey.update_alone) {
        missing.push_back("the archives of the base game are not part of this update");
    }
    if (const std::string changed = ChangedMeanwhile(input); !changed.empty()) {
        missing.push_back("changed or became unreadable during the diagnosis: " + changed);
    }
    return missing;
}

std::vector<std::string> Verdict(const BuildMapInput& input, const std::vector<FileMap>& files, std::vector<std::string> missing, size_t left_out) {
    std::vector<std::string> lines;
    const std::vector<FeatureVerdict> verdicts = JudgeFeatures(input);
    for (size_t i = 0; i < verdicts.size(); ++i) {
        const FeatureVerdict& verdict = verdicts[i];
        lines.push_back(Format("  feature %zu %s: %s%s%s%s", i + 1, verdict.name.c_str(), PointStateName(verdict.state),
                               verdict.open.empty() ? "" : "; open: ", Join(verdict.open, ", ", kMostNamed).c_str(), verdict.note.empty() ? "" : ("; " + verdict.note).c_str()));
    }
    lines.push_back("  missing features: " + NamesIn(verdicts, {PointState::kMissing}));
    lines.push_back("  ambiguous features: " + NamesIn(verdicts, {PointState::kAmbiguous}));
    lines.push_back("  refused features: " + NamesIn(verdicts, {PointState::kInvalid}));
    lines.push_back("  features that need more evidence: " + NamesIn(verdicts, {PointState::kUnresolved}));
    if (left_out) {
        missing.push_back(Format("%zu lines of this map did not fit the report", left_out));
    }
    for (size_t i = 0; i < missing.size() && i < kMostUnavailable; ++i) {
        lines.push_back("  unavailable: " + missing[i]);
    }
    if (missing.size() > kMostUnavailable) {
        lines.push_back(Format("  unavailable: %zu more", missing.size() - kMostUnavailable));
    }
    lines.push_back(missing.empty() ? "  evidence: complete" : "  evidence: incomplete");
    const FileMatch eboot = files.front().match;
    lines.push_back(Format("  result: not supported; canonical match %s; the executable's image was %s; nothing was installed, changed or run",
                           eboot == FileMatch::kSame || eboot == FileMatch::kRepackaged ? "proven" : "not proven",
                           input.survey.code.linked ? "looked into whole" : input.survey.code.looked ? "looked into without its modules" : "not looked into"));
    return lines;
}

size_t BytesOf(const std::vector<std::string>& lines) {
    size_t bytes = 0;
    for (const std::string& line : lines) {
        bytes += line.size() + 1;
    }
    return bytes;
}

} // namespace

std::vector<std::string> DescribeBuildMap(const BuildMapInput& input, size_t room) {
    std::vector<FileMap> files;
    for (int module = -1; module < static_cast<int>(std::size(kBundledModules)); ++module) {
        files.push_back(MapFile(module, input));
    }
    const CodeMap& code = input.survey.code;
    std::vector<std::string> lines{Format("%s%d, port %s:", kBuildMapBegin, kBuildMapSchema, TSR_PORT_VERSION)};
    std::string scope = "  references:";
    for (size_t i = 0; i < input.builds.size(); ++i) {
        const GameBuild& build = input.builds[i];
        scope += " " + LetterOf(i) + "=" + BuildKey(build) + (build.code_build[0] ? " (code of " + LetterOf(build.code_build, input.builds) + ")" : "");
    }
    lines.push_back(scope);
    lines.push_back("  states: VERIFIED accepted by the feature's own check, UNIQUE there once and not proven right, AMBIGUOUS too often, INVALID there and not right, MISSING, "
                    "UNRESOLVED cannot be looked for, NOT_APPLICABLE; a distance is this offset less the reference's");
    for (const FileMap& file : files) {
        DescribeFile(lines, file);
    }
    lines.push_back(code.looked ? Format("  image: %llu bytes, entry 0x%llx, %s", static_cast<unsigned long long>(code.size), static_cast<unsigned long long>(code.entry),
                                         code.linked ? "linked with its modules" : ("the executable alone: " + code.problem).c_str())
                                : "  image: none: " + code.problem);
    DescribeReferences(lines, input, files);
    const std::vector<std::string> overlaps = Overlaps(code);
    lines.push_back("  conflicts between features: " + (overlaps.empty() ? "none" : Join(overlaps, ", ", kMostNamed)));
    for (const SurveyedValue& value : code.values) {
        lines.push_back(Format("  value %s / %s: 0x%x", value.feature, value.value.name, value.value.value));
    }
    for (const UndecidedNeed& undecided : code.undecided) {
        lines.push_back(Format("  undecided %s: %s", undecided.feature, undecided.what));
    }
    for (const EntryFact& entry : input.survey.title_files) {
        lines.push_back(Format("  title file %s %s: %u bytes, CRC32 %08x", entry.archive.c_str(), entry.path.c_str(), entry.size, entry.crc));
    }
    if (!input.survey.fonts.empty()) {
        lines.push_back("  archives with a font: " + Join(input.survey.fonts));
    }

    DescribeLetters(lines, code);

    std::vector<std::string> places;
    const std::vector<std::string> letters = ReferenceLetters(input);
    for (const SurveyedPoint& point : code.points) {
        places.push_back(DescribePoint(point, input, letters));
    }
    DescribeLzcnt(places, input);
    for (const EntryFact& entry : input.survey.title_files) {
        for (const std::string& fact : entry.made) {
            places.push_back("  title file " + entry.archive + " " + entry.path + " / " + fact);
        }
    }

    const std::vector<std::string> missing = Unavailable(input, files);
    size_t left_out = 0;
    std::vector<std::string> verdict = Verdict(input, files, missing, 0);
    while (!places.empty() && BytesOf(lines) + BytesOf(places) + BytesOf(verdict) > room) {
        places.pop_back();
        ++left_out;
        verdict = Verdict(input, files, missing, left_out);
    }
    lines.insert(lines.end(), std::make_move_iterator(places.begin()), std::make_move_iterator(places.end()));
    lines.insert(lines.end(), std::make_move_iterator(verdict.begin()), std::make_move_iterator(verdict.end()));
    return lines;
}

} // namespace tsr
