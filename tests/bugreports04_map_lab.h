// The build map of made-up games, read back line by line, and the real images a test may look into. A build that is looked
// into this way can be left out of the known ones, so that nothing registered for it helps to find its code.
#pragma once

#include "bugreports04_lab.h"
#include "edition_lab.h"
#include "feature_lab.h"

#include "build_map.h"
#include "cheat_sites.h"
#include "menu_buttons.h"
#include "mods/glyph_tables.h"
#include "wide_view.h"

#include <atomic>
#include <map>
#include <memory>
#include <thread>

namespace maps {

using namespace edition;
using LineList = std::vector<std::string>;
using Status = InstallStatus;

inline constexpr char kProven[] = "canonical match proven", kNotProven[] = "canonical match not proven";
inline constexpr size_t kFeatures = 41;

// ------------------------------------------------------------- the lines of a map ---

inline LineList MapIn(const LineList& report) {
    auto line = std::find_if(report.begin(), report.end(), [](const std::string& text) { return text.starts_with(kBuildMapBegin); });
    LineList map;
    for (; line != report.end() && (map.empty() || line->starts_with("  ")); ++line) {
        map.push_back(*line);
    }
    return map;
}
// The rest of the line that begins so; empty when there is none.
inline std::string After(const LineList& lines, std::string_view beginning) {
    for (const std::string& line : lines) {
        if (line.starts_with(beginning)) {
            return line.substr(beginning.size());
        }
    }
    return {};
}
inline std::string StateIn(std::string_view rest) { return std::string(rest.substr(0, rest.find_first_of(",;"))); }

struct Place {
    std::string state, line;
    std::optional<uint32_t> at;
};
inline Place PlaceOf(const LineList& map, std::string_view feature, std::string_view name) {
    Place place;
    place.line = After(map, "  point " + std::string(feature) + " / " + std::string(name) + ": ");
    place.state = StateIn(place.line);
    constexpr std::string_view kAt = ", at 0x";
    if (const size_t at = place.line.find(kAt); at != std::string::npos) {
        place.at = static_cast<uint32_t>(std::stoul(place.line.substr(at + kAt.size()), nullptr, 16));
    }
    return place;
}
inline bool IsAt(const LineList& map, std::string_view feature, std::string_view name, const char* state, std::optional<uint32_t> at = {}) {
    const Place place = PlaceOf(map, feature, name);
    const bool right = place.state == state && (!at || place.at == at);
    if (!right) {
        std::printf("  %s / %s: expected %s at 0x%x, received \"%s\"\n", std::string(feature).c_str(), std::string(name).c_str(), state,
                    at ? *at : 0, place.line.c_str());
    }
    return right;
}

inline std::string FeatureLine(const LineList& map, std::string_view name) {
    for (const std::string& line : map) {
        const size_t space = line.starts_with("  feature ") ? line.find(' ', 10) : std::string::npos;
        if (space != std::string::npos && std::string_view(line).substr(space + 1).starts_with(std::string(name) + ": ")) {
            return line.substr(space + 3 + name.size());
        }
    }
    return {};
}
inline bool FeatureIs(const LineList& map, std::string_view name, const char* state) {
    const std::string line = FeatureLine(map, name);
    if (StateIn(line) != state) {
        std::printf("  %s: expected %s, received \"%s\"\n", std::string(name).c_str(), state, line.c_str());
    }
    return StateIn(line) == state;
}
inline size_t FeatureCount(const LineList& map) {
    return static_cast<size_t>(std::count_if(map.begin(), map.end(), [](const std::string& line) { return line.starts_with("  feature "); }));
}

// ---------------------------------------------------------------- the made-up games ---

inline std::string Letter(std::string_view key, std::span<const GameBuild> builds = Labs()) {
    for (size_t i = 0; i < builds.size(); ++i) {
        if (BuildKey(builds[i]) == key) {
            return std::string(1, static_cast<char>('A' + i));
        }
    }
    throw std::runtime_error("no letter for " + std::string(key));
}

// The segments of the made-up files, as scripts/segment_references.py lists those of the real ones.
class LabSegments {
public:
    LabSegments() {
        for (const GameBuild& build : Labs()) {
            Add(LabEboot(build));
            for (size_t i = 0; i < build.alternate_canonical_sha256.size(); ++i) {
                Add(LabEboot(build, i + 1));
            }
            for (const auto& [name, module] : LabModules(build)) {
                Add(module);
            }
        }
    }
    LabSegments(const LabSegments&) = delete;
    LabSegments& operator=(const LabSegments&) = delete;
    std::span<const SegmentReference> all() const { return segments_; }

private:
    void Add(const std::string& file) {
        const std::string identity = Canonical(file);
        if (!seen_.insert(identity).second) {
            return;
        }
        const char* name = texts_.emplace_back(identity).c_str();
        for (const SegmentPrint& segment : LoadedSegments(ReadSelf(Bytes(file)))) {
            const ProgramHeader& p = segment.header;
            segments_.push_back({name, p.type, p.flags, p.vaddr, p.filesz, p.memsz, texts_.emplace_back(segment.sha256).c_str()});
        }
    }

    std::set<std::string> seen_;
    std::deque<std::string> texts_;
    std::vector<SegmentReference> segments_;
};
inline std::span<const SegmentReference> LabReferences() {
    static const LabSegments segments;
    return segments.all();
}

inline LineList MapOf(const GameSource& source, const std::string& sfo, std::span<const GameBuild> builds = Labs(),
                      std::span<const SegmentReference> references = LabReferences(), size_t room = SIZE_MAX) {
    const GameExecutables files = ReadExecutables(source, sfo, builds);
    const BuildSurvey survey = SurveyBuild(source, sfo, files, builds);
    const std::vector<SourceEntry> listed = source.Files();
    return DescribeBuildMap({source, files, survey, listed, builds, references}, room);
}
inline LineList MapOf(const Files& game, std::span<const GameBuild> builds = Labs()) {
    return MapOf(MemorySource(game), game.at("sce_sys/param.sfo"), builds);
}

// The two functions that put a point of one render pass into another; the synthetic code of edition_lab.h lacks them.
inline constexpr uint32_t kEngineConversion = 0x1100, kInterfaceConversion = 0x1200;
inline void AddConversions(FeatureCode& code) {
    code.Put(kEngineConversion, "554889e5415741565350c5f8100189d34189f74989fec5f81107e800000000488b784089dee8000000004889c3e800000000"
                                "488b78404489fee800000000");
    code.Put(kInterfaceConversion, "554889e541574156415453c5f810014189d64189f74989fcc5f81107e800000000488b78404489f6e8000000004889c3"
                                   "e800000000488b78404489fee800000000");
}
// The edition with the code of every feature, changed by `change`.
inline Files WholeGame(const CodeChange& change = {}) {
    return EditionGame([&](FeatureCode& code) {
        AddConversions(code);
        if (change) {
            change(code);
        }
    });
}
inline const LineList& WholeMap() {
    static const LineList map = MapOf(WholeGame());
    return map;
}
// The map of a survey a test changed, for what no made-up executable shows.
inline LineList MapOfSurvey(const Files& game, const std::function<void(BuildSurvey& survey)>& change) {
    const MemorySource source(game);
    const std::string& sfo = game.at("sce_sys/param.sfo");
    const GameExecutables files = ReadExecutables(source, sfo, Labs());
    BuildSurvey survey = SurveyBuild(source, sfo, files, Labs());
    change(survey);
    const std::vector<SourceEntry> listed = source.Files();
    return DescribeBuildMap({source, files, survey, listed, Labs(), LabReferences()}, SIZE_MAX);
}
inline LineList MapWith(const CodeChange& change) { return MapOf(WholeGame(change)); }
inline void Erase(FeatureCode& code, uint32_t at, size_t length) {
    std::string hex;
    for (size_t i = 0; i < length; ++i) {
        hex += "cc";
    }
    code.Put(at, hex);
}

inline uint32_t WidePlace(WideSite site) {
    static const WideBlob blob = MakeWideBlob("CUSA10602-1.04");
    return blob.sites[site] ? FeatureCode::kWide + blob.sites[site] : 0;
}

// ------------------------------------------------------------------ the real builds ---

// The supported builds that do not share the executable code of `hidden`.
inline std::vector<GameBuild> AllBut(const GameBuild& hidden) {
    std::vector<GameBuild> builds;
    std::copy_if(SupportedBuilds().begin(), SupportedBuilds().end(), std::back_inserter(builds),
                 [&](const GameBuild& build) { return CodeBuildKey(build) != CodeBuildKey(hidden); });
    return builds;
}

struct Tally {
    size_t right = 0, wrong = 0, open = 0;
};

using CodeSurveyor = void (*)(const uint8_t* image, uint64_t size, const CodeReferences* references, CodeSurvey* survey);
struct Surveyed {
    const char* feature;
    CodeSurveyor survey;
};
inline constexpr Surveyed kSurveyors[] = {{kSurveySkipIntro, skip_intro_survey_with},     {kSurveyExitGame, exit_game_survey_with},
                                          {kSurveyThumbnails, capture_readback_survey_with}, {kSurveyMenuButtons, menu_buttons_survey_with},
                                          {kSurveyCheats, cheat_sites_survey_with},       {kSurveyWideView, wide_view_survey_with}};

using Keys = std::vector<std::string>; // of the builds a search may compare with, in order

inline CodeSurvey SurveyWithout(const Guest& image, const Keys& known, const Surveyed& surveyor) {
    std::vector<const char*> keys;
    for (const std::string& key : known) {
        keys.push_back(key.c_str());
    }
    const CodeReferences references{keys.data(), keys.size()};
    CodeSurvey survey{};
    surveyor.survey(image.bytes.data(), image.size, &references, &survey);
    return survey;
}

// The same for two images that differ in nothing but the time they were linked at, a text no code reads.
inline std::string ContentOf(const Guest& guest) {
    constexpr std::string_view kBuilt = "]  Build ", kTime = "Jul  2 2020 22:07:06";
    std::string bytes(guest.bytes.begin(), guest.bytes.begin() + std::ptrdiff_t(guest.size));
    if (const size_t at = bytes.find(kBuilt); at != std::string::npos && at + kBuilt.size() + kTime.size() <= bytes.size()) {
        bytes.replace(at + kBuilt.size(), kTime.size(), kTime.size(), ' ');
    }
    return Sha256(bytes);
}
struct RealImage {
    Guest guest;
    std::string content;
};
// Null when this PC does not have it.
inline const RealImage* RealImageOf(const GameBuild& build) {
    static std::map<std::string, std::unique_ptr<RealImage>> images;
    const auto [image, first] = images.try_emplace(build.folder);
    if (std::optional<Guest> guest = first ? OpenGuest(ReadWhole(RealImages() / build.folder / "boot.bin")) : std::nullopt) {
        std::string content = ContentOf(*guest);
        image->second = std::make_unique<RealImage>(RealImage{std::move(*guest), std::move(content)});
    }
    return image->second.get();
}

struct Search {
    Keys known;
    const Surveyed* surveyor;
};
// Everything a search goes by: what another set of known builds finds is another search.
inline std::string KeyOfSearch(const std::string& content, const Search& search) {
    std::string key = content + " " + search.surveyor->feature;
    for (const std::string& known : search.known) {
        key += " " + known;
    }
    return key;
}
struct Searches {
    std::map<std::string, std::unique_ptr<CodeSurvey>> found;
    std::string (*key_of)(const std::string& content, const Search& search) = KeyOfSearch;
};
inline Searches& AllSearches() {
    static Searches searches;
    return searches;
}
// Makes the ones that were not made yet, on several threads.
inline void SearchAll(const Guest& image, const std::string& content, std::span<const Search> wanted) {
    std::vector<std::pair<const Search*, CodeSurvey*>> open;
    for (const Search& search : wanted) {
        std::unique_ptr<CodeSurvey>& found = AllSearches().found[AllSearches().key_of(content, search)];
        if (!found) {
            found = std::make_unique<CodeSurvey>();
            open.emplace_back(&search, found.get());
        }
    }
    std::atomic<size_t> next = 0;
    const auto work = [&] {
        for (size_t job; (job = next++) < open.size();) {
            *open[job].second = SurveyWithout(image, open[job].first->known, *open[job].first->surveyor);
        }
    };
    std::vector<std::thread> threads;
    for (size_t i = 0; i < std::min<size_t>(open.size(), std::clamp(std::thread::hardware_concurrency(), 1u, 8u)); ++i) {
        threads.emplace_back(work);
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
}
inline const CodeSurvey& SearchIn(const Guest& image, const std::string& content, const Search& search) {
    SearchAll(image, content, {&search, 1});
    return *AllSearches().found.at(AllSearches().key_of(content, search));
}

inline Keys AllKeysBut(const GameBuild& hidden) {
    std::set<std::string> keys = CodeBuildKeys();
    keys.erase(CodeBuildKey(hidden));
    return {keys.begin(), keys.end()};
}
// Looks for the places with the build unknown, then opens its registered ones, which the search never saw.
inline Tally Discover(const RealImage& image, const GameBuild& hidden, const Surveyed& surveyor) {
    std::vector<Search> searches;
    for (const Surveyed& each : kSurveyors) {
        searches.push_back({AllKeysBut(hidden), &each});
    }
    SearchAll(image.guest, image.content, searches);
    const CodeSurvey& survey = SearchIn(image.guest, image.content, {AllKeysBut(hidden), &surveyor});
    Tally tally;
    for (size_t i = 0; i < survey.point_count; ++i) {
        const CodePoint& point = survey.points[i];
        const uint32_t there = survey.known(CodeBuildKey(hidden).c_str(), i);
        if (point.found == 1) {
            ++(point.offset == there ? tally.right : tally.wrong);
            if (point.offset != there) {
                std::printf("  %s / %s: 0x%x instead of 0x%x\n", surveyor.feature, point.name, point.offset, there);
            }
        } else {
            tally.open += there != 0;
        }
    }
    return tally;
}

} // namespace maps
