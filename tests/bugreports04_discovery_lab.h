// The code of the real boot images looked for while its build, its region or its whole family of code is unknown. The
// registered places are opened only after a search, to judge it. The European builds run the American code, so they are hidden
// with it and prove nothing of each other.
#pragma once

#include "bugreports04_map_lab.h"

namespace discovery {

using namespace maps;

enum class Hidden { kBuild, kRegion, kFamily };
inline constexpr Hidden kEveryHiding[] = {Hidden::kBuild, Hidden::kRegion, Hidden::kFamily};
inline constexpr const char* kHidingNames[] = {"build hidden", "region hidden", "family hidden"};
inline constexpr const char* kImages[] = {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02", "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"};
inline constexpr size_t kSurveyCount = std::size(kSurveyors);

inline bool IsLater(std::string_view key) { return key == "CUSA19610-1.02" || key == "CUSA10602-1.04"; }
inline std::string_view TitleOf(std::string_view key) { return key.substr(0, 9); }

inline bool IsHidden(std::string_view key, std::string_view image, Hidden hidden) {
    switch (hidden) {
    case Hidden::kBuild: return key == image;
    case Hidden::kRegion: return TitleOf(key) == TitleOf(image);
    case Hidden::kFamily: return IsLater(key) == IsLater(image);
    }
    return true;
}
inline Keys Known(std::string_view image, Hidden hidden) {
    Keys keys;
    for (const std::string& key : CodeBuildKeys()) {
        if (!IsHidden(key, image, hidden)) {
            keys.push_back(key);
        }
    }
    return keys;
}
inline std::vector<GameBuild> KnownBuilds(std::string_view image, Hidden hidden) {
    std::vector<GameBuild> builds;
    std::copy_if(SupportedBuilds().begin(), SupportedBuilds().end(), std::back_inserter(builds),
                 [&](const GameBuild& build) { return !IsHidden(CodeBuildKey(build), image, hidden); });
    return builds;
}
inline const GameBuild& RealBuild(std::string_view key) {
    for (const GameBuild& build : SupportedBuilds()) {
        if (BuildKey(build) == key) {
            return build;
        }
    }
    throw std::runtime_error("no build " + std::string(key));
}

// Null when this PC does not have it.
inline const Guest* ImageOf(std::string_view key) {
    const RealImage* image = RealImageOf(RealBuild(key));
    return image ? &image->guest : nullptr;
}
inline const Guest* ImageOrSkip(std::string_view key) {
    const Guest* image = ImageOf(key);
    if (!image) {
        Skip("the real boot image of " + std::string(key) + " is not here (cache\\test-images or TSR_TEST_IMAGES)");
    }
    return image;
}

inline size_t FeatureIndex(std::string_view feature) {
    for (size_t i = 0; i < kSurveyCount; ++i) {
        if (feature == kSurveyors[i].feature) {
            return i;
        }
    }
    throw std::logic_error("no surveyor of " + std::string(feature));
}
// What a feature's search finds in the image of `key`. The first question about an image makes the searches of every hiding.
inline const CodeSurvey& LookAt(std::string_view key, const Guest& image, Hidden hidden, std::string_view feature) {
    const std::string code = CodeBuildKey(RealBuild(key)), content = RealImageOf(RealBuild(key))->content;
    std::vector<Search> searches;
    for (const Hidden each : kEveryHiding) {
        for (const Surveyed& surveyor : kSurveyors) {
            searches.push_back({Known(code, each), &surveyor});
        }
    }
    SearchAll(image, content, searches);
    return SearchIn(image, content, searches[size_t(hidden) * kSurveyCount + FeatureIndex(feature)]);
}

struct Score {
    size_t expected = 0, right = 0, missing = 0, ambiguous = 0, wrong = 0, wrong_accepted = 0;
    const char* verdict() const { return right == expected ? "complete" : right ? "partial" : "inconclusive"; }
};
inline Score ScoreOf(const CodeSurvey& survey, std::string_view key, uint64_t places = ~0ull) {
    Score score;
    const std::string truth(key);
    for (size_t i = 0; i < survey.point_count; ++i) {
        if (!(places >> i & 1)) {
            continue;
        }
        const CodePoint& point = survey.points[i];
        const uint32_t there = survey.known(truth.c_str(), i);
        score.expected += there != 0;
        if (point.found == 1) {
            const bool right = point.offset == there;
            score.right += right;
            score.wrong += !right;
            score.wrong_accepted += !right && survey.validated && !survey.problem[0] && !point.problem && !point.unchecked;
            if (!right) {
                std::printf("  %s: 0x%x instead of 0x%x\n", point.name, point.offset, there);
            }
        } else if (there) {
            ++(point.found ? score.ambiguous : score.missing);
        }
    }
    return score;
}
inline void Tell(std::string_view key, Hidden hidden, const char* what, const Score& score) {
    std::printf("  RESULT %s, %s, %s: expected %zu, right %zu, missing %zu, ambiguous %zu, wrong %zu, wrong accepted %zu, %s\n", std::string(key).c_str(),
                kHidingNames[size_t(hidden)], what, score.expected, score.right, score.missing, score.ambiguous, score.wrong, score.wrong_accepted, score.verdict());
}

// A made-up executable's code as the searches take it.
inline Guest MadeUpGuest() {
    const FeatureCode code("");
    Guest guest = BlankGuest(FeatureCode::kSize);
    std::copy(code.bytes().begin(), code.bytes().end(), guest.bytes.begin());
    return guest;
}
inline bool SameFinds(const CodeSurvey& a, const CodeSurvey& b) {
    bool same = a.point_count == b.point_count && a.validated == b.validated;
    for (size_t i = 0; same && i < a.point_count; ++i) {
        same = a.points[i].found == b.points[i].found && a.points[i].offset == b.points[i].offset;
    }
    return same;
}

// Nothing of the hidden builds may be in what a search tells.
inline bool NamesNoHidden(const CodeSurvey& survey, std::string_view key, Hidden hidden) {
    std::string told = survey.like;
    for (size_t i = 0; i < survey.point_count; ++i) {
        told += std::string(" ") + (survey.points[i].other_form ? survey.points[i].other_form : "");
    }
    const std::set<std::string> keys = CodeBuildKeys();
    return std::none_of(keys.begin(), keys.end(), [&](const std::string& build) { return IsHidden(build, key, hidden) && Has(told, build); });
}

// ------------------------------------------------------------------- made-up code ---

// The builds without the two that have the form of the made-up edition's code.
inline std::vector<GameBuild> EarlyBuilds() {
    std::vector<GameBuild> builds(Labs().begin(), Labs().end());
    std::erase_if(builds, [](const GameBuild& build) { return IsLater(CodeBuildKey(build)); });
    return builds;
}
inline constexpr uint32_t kFree = 0x2C00; // nothing is there up to FeatureCode::kCheats
inline constexpr uint32_t kUseCall = kFree + 0x80, kGaugeCall = kUseCall + 0x1A;
inline uint32_t CheatPlace(CheatSite site) { return FeatureCode::CheatAt(site) + uint32_t(CheatCode("CUSA10602-1.04", site).site); }

inline std::string Hex(std::string_view bytes) {
    std::string text;
    for (const char byte : bytes) {
        char digits[3];
        std::snprintf(digits, sizeof(digits), "%02x", static_cast<unsigned>(static_cast<unsigned char>(byte)));
        text += digits;
    }
    return text;
}
// The code an earlier build has for the place.
inline std::string EarlierForm(CheatSite site) {
    const std::vector<uint8_t> code = CheatCode("CUSA19610-1.00", site).bytes;
    return Hex(std::string_view(reinterpret_cast<const char*>(code.data()), code.size()));
}

// A getter of another class: the bytes of the earlier builds' Meta-Skill count, and nothing around it.
inline Files LoneGetter() {
    return WholeGame([](FeatureCode& code) {
        Erase(code, FeatureCode::kCheats, FeatureCode::kSize - FeatureCode::kCheats);
        code.Put(kFree, "8b8788010000c3909090909090909090");
    });
}
// The readiness is asked beside a getter that is not the one at the count's place.
inline Files OtherCount() {
    return WholeGame([](FeatureCode& code) {
        code.Put(kFree, "8b8700020000c3");
        code.Call(kFree + 0x40, CheatPlace(CHEAT_SITE_META_READY));
        code.Call(kFree + 0x48, kFree);
    });
}

// The Meta-Skill calls of an unknown family: nothing of their own form, only the functions they lead to. As in the games,
// padding stands between functions.
inline Files WithMetaCalls(uint32_t calls_of_use = 1) {
    return WholeGame([&](FeatureCode& code) {
        Erase(code, FeatureCode::CheatAt(CHEAT_SITE_META_USE), 0x80);
        Erase(code, FeatureCode::CheatAt(CHEAT_SITE_META_GAUGE), 0x80);
        for (uint32_t at = FeatureCode::kCheats - 0x80; at < FeatureCode::kSize; ++at) {
            if (code.bytes()[at] == '\xCC') {
                code.Put(at, "90");
            }
        }
        const uint32_t ready = CheatPlace(CHEAT_SITE_META_READY), count = CheatPlace(CHEAT_SITE_META_COUNT);
        code.Call(kFree + 0x40, ready);
        code.Call(kFree + 0x48, count);
        for (uint32_t i = 0; i < calls_of_use; ++i) {
            code.Call(kUseCall + 0x100 * i, count + 0x70);
        }
        code.Call(kGaugeCall, ready + 0x20);
    });
}

// A first page of letters in the order of ASCII; `seed` makes them nobody's.
inline std::string LettersPage(uint8_t seed) {
    std::string page(mods::kGlyphPageSize, '\0');
    for (size_t letter = 0; letter < 256; ++letter) {
        const size_t cell = letter >= 0x20 && letter < 0x7F ? letter - 0x20 : letter > 0xA0 ? letter - 0x40 : 0;
        const size_t at = letter * mods::kGlyphRecordSize;
        page[at] = char(cell);
        page[at + 2] = cell ? char(seed + letter % 7) : '\0';
    }
    return page;
}
inline Files WithLetters() {
    return WholeGame([](FeatureCode& code) { code.Put(kFree, Hex(LettersPage(3))); });
}

// Calls of the engine's conversion for the last pass of the world, which is six after its first one.
inline Files WithPasses(uint8_t last) {
    return WholeGame([&](FeatureCode& code) {
        for (uint32_t i = 0; i < 3; ++i) {
            const uint32_t at = kFree + 0x40 * i;
            code.Put(at, "ba" + Hex(std::string(1, char(last))) + "000000");
            code.Call(at + 5, kEngineConversion);
        }
    });
}
inline constexpr char kPassByCode[] = "first world render pass by the engine's conversions";

// The engine's first pass of the world in a build, as the conversions of its own image give it.
inline uint32_t FirstPassOf(const GameBuild& build) { return BuildKey(build) == "CUSA10602-1.00" ? 10 : 11; }
// The True Ultrawide search of a build's real image with every build known; null when this PC has no image of it.
inline const CodeSurvey* WideOfBuild(const GameBuild& build) {
    const Guest* image = ImageOrSkip(BuildKey(build));
    if (!image) {
        return nullptr;
    }
    const std::set<std::string> all = CodeBuildKeys();
    return &SearchIn(*image, RealImageOf(build)->content, {{all.begin(), all.end()}, &kSurveyors[FeatureIndex(kSurveyWideView)]});
}
inline constexpr char kPassOfForm[] = "first world render pass of the form";

// A CRILAYLA stream of literals alone: real packed content without a compressor.
inline std::string PackedFile(const std::string& data) {
    constexpr size_t kRaw = 0x100;
    std::string stream;
    uint32_t bits = 0;
    int held = 0;
    for (size_t i = data.size(); i-- > kRaw;) {
        bits = bits << 9 | uint8_t(data[i]);
        for (held += 9; held >= 8; held -= 8) {
            stream += char(bits >> (held - 8));
        }
        bits &= (1u << held) - 1;
    }
    if (held) {
        stream += char(bits << (8 - held));
    }
    std::reverse(stream.begin(), stream.end());
    std::string out = "CRILAYLA";
    for (const size_t value : {data.size() - kRaw, stream.size()}) {
        const uint32_t word = uint32_t(value);
        out.append(reinterpret_cast<const char*>(&word), 4);
    }
    return out + stream + data.substr(0, kRaw);
}
// A packed file that only claims a size.
inline std::string Claiming(uint32_t size) {
    std::string out = "CRILAYLA";
    for (const uint32_t word : {size, 0u}) {
        out.append(reinterpret_cast<const char*>(&word), 4);
    }
    return out + std::string(0x100, '\0');
}

// A texture pack with one BC7 texture and `pixels` bytes of nothing.
inline std::string TexturePack(uint32_t width, uint32_t height, uint32_t pitch, uint32_t pixels) {
    constexpr size_t kSection = 0x50, kGnf = kSection + 0x20;
    std::string file(kGnf + 0x100 + pixels, '\0');
    const auto put = [&](size_t at, uint32_t value) { file.replace(at, 4, reinterpret_cast<const char*>(&value), 4); };
    file.replace(0, 4, "FTEX");
    put(8, kSection);
    put(12, 1);
    file.replace(kSection, 4, "FTX0");
    put(kSection + 4, 0x100 + pixels);
    put(kSection + 8, kGnf - kSection);
    file.replace(kGnf, 4, "GNF ");
    put(kGnf + 20, 41u << 20);
    put(kGnf + 24, (width - 1) | (height - 1) << 14);
    put(kGnf + 28, 13u << 20);
    put(kGnf + 32, (pitch - 1) << 13);
    return file;
}

// A game whose two archives hold nothing but these title textures.
inline Files WithTitles(const std::string& first, const std::string& second) {
    Files game = WholeGame();
    std::erase_if(game, [](const auto& file) { return file.first.ends_with(".CPK"); });
    game["ROBO_CN.CPK"] = Cpk({{"GUI/Title.ftx", first}});
    game["ROBO_US.CPK"] = Cpk({{"GUI/Title.ftx", second}});
    return game;
}
inline std::vector<EntryFact> TitlesOf(const Files& game, std::span<const GameBuild> builds = Labs()) {
    return SurveyOf(MemorySource(game), game.at("sce_sys/param.sfo"), builds).title_files;
}
inline bool SameFacts(const std::vector<EntryFact>& a, const std::vector<EntryFact>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const EntryFact& x, const EntryFact& y) {
        return x.archive == y.archive && x.path == y.path && x.size == y.size && x.crc == y.crc && x.made == y.made;
    });
}

// The large features where the American 1.01 has them, all moved together, and the small ones exactly where the first
// Japanese build has them.
inline LineList MisleadingMap() {
    return MapOfSurvey(WholeGame(), [](BuildSurvey& survey) {
        const auto index = [&](const char* key) {
            return size_t(std::find(survey.code.compared.begin(), survey.code.compared.end(), key) - survey.code.compared.begin());
        };
        const size_t right = index("CUSA19610-1.01"), misleading = index("CUSA10602-1.00");
        for (SurveyedPoint& point : survey.code.points) {
            const bool large = std::string_view(point.feature) == kSurveyCheats || std::string_view(point.feature) == kSurveyWideView;
            const uint32_t there = point.known.at(large ? right : misleading);
            point.state = PointState::kUnique;
            point.found.problem = nullptr;
            point.found.found = point.found.expected = there != 0;
            point.found.offset = there ? there + (large ? 0x20 : 0) : 0;
        }
    });
}

} // namespace discovery
