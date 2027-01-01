// Code, letters and title textures of a version whose own reference is unknown: what is found, what stays open and that
// nothing wrong is taken for proven. The real images are only read; made-up code shows the rules they have no case of.
#include "bugreports04_discovery_lab.h"

#include "cpk_patch.h"

#include "announced.h"

#include "code_shape.h"
#include "exit_game_assets.h"
#include "title_facts.h"

using namespace discovery;

namespace {

constexpr char kClosest[] = "  closest reference: ", kLetters[] = "  letters at 0x2c00: ";

void NothingWrong(const Score& score) { CHECK(!score.wrong && !score.wrong_accepted); }

// ----------------------------------------------------------------------- cheats ---

// A place that stays open says what a maintainer can go on with.
bool Explained(const CodePoint& point) { return point.needs || point.other_form || point.near_matching || point.alike_offset; }

void CheatsIn(const char* key) {
    const Guest* image = ImageOrSkip(key);
    if (!image) {
        return;
    }
    const std::string code = CodeBuildKey(RealBuild(key));
    for (const Hidden hidden : kEveryHiding) {
        const About about(kHidingNames[size_t(hidden)]);
        const CodeSurvey& survey = LookAt(key, *image, hidden, kSurveyCheats);
        const Score score = ScoreOf(survey, code);
        Tell(key, hidden, "cheats", score);
        NothingWrong(score);
        CHECK(score.expected == CHEAT_SITE_COUNT && NamesNoHidden(survey, code, hidden));
        CHECK(hidden == Hidden::kFamily ? score.right >= 14 : score.right == CHEAT_SITE_COUNT);
        for (size_t i = 0; i < survey.point_count; ++i) {
            CHECK(survey.points[i].found == 1 || Explained(survey.points[i]));
        }
    }
}
void Usa100() { CheatsIn("CUSA19610-1.00"); }
void Usa101() { CheatsIn("CUSA19610-1.01"); }
void Usa102() { CheatsIn("CUSA19610-1.02"); }
void Japan100() { CheatsIn("CUSA10602-1.00"); }
void Japan103() { CheatsIn("CUSA10602-1.03"); }
void Japan104() { CheatsIn("CUSA10602-1.04"); }
void Asia101() { CheatsIn("CUSA18093-1.00"); }
// The same executable code as the American build, which is hidden with it: no proof of its own.
void European(const char* key) {
    CHECK(TitleOf(CodeBuildKey(RealBuild(key))) == "CUSA19610");
    CheatsIn(key);
}
void Europe100() { European("CUSA19620-1.00"); }
void Europe101() { European("CUSA19620-1.01"); }

void EveryFeatureHidden(Hidden hidden) {
    for (const char* key : kImages) {
        const Guest* image = ImageOrSkip(key);
        for (size_t i = 0; image && i < kSurveyCount; ++i) {
            const CodeSurvey& survey = LookAt(key, *image, hidden, kSurveyors[i].feature);
            const Score score = ScoreOf(survey, key);
            Tell(key, hidden, kSurveyors[i].feature, score);
            NothingWrong(score);
            CHECK(NamesNoHidden(survey, key, hidden));
        }
    }
}
void FamilyAbsent() { EveryFeatureHidden(Hidden::kFamily); }
void RegionAbsent() { EveryFeatureHidden(Hidden::kRegion); }

void OriginalWrongMatch() {
    const Place count = PlaceOf(MapOf(LoneGetter(), EarlyBuilds()), kSurveyCheats, "Meta-Skill count");
    CHECK(count.state == "UNRESOLVED" && !count.at && Has(count.line, "hangs on Meta-Skill readiness"));
    for (const char* key : {"CUSA19610-1.02", "CUSA10602-1.04"}) {
        if (const Guest* image = ImageOrSkip(key)) {
            const CodeSurvey& survey = LookAt(key, *image, Hidden::kFamily, kSurveyCheats);
            const CodePoint& point = survey.points[CHEAT_SITE_META_COUNT];
            CHECK(point.found != 1 || point.offset == survey.known(key, CHEAT_SITE_META_COUNT));
        }
    }
}
void InvalidStructure() {
    const LineList map = MapWith([](FeatureCode& code) { code.Put(CheatPlace(CHEAT_SITE_ACTIVE_UNIT), "ffffff7f"); });
    CHECK(IsAt(map, kSurveyCheats, "active unit", "INVALID") && Has(PlaceOf(map, kSurveyCheats, "active unit").line, "leads to no variable"));
    CHECK(StateIn(FeatureLine(map, "Cheat Infinite EP")) == "INVALID");
}
void WrongRelation() {
    const LineList map = MapOf(OtherCount());
    CHECK(IsAt(map, kSurveyCheats, "Meta-Skill count", "INVALID") && FeatureIs(map, "Cheat Infinite Meta-Skills", "INVALID"));
    CHECK(Has(PlaceOf(map, kSurveyCheats, "Meta-Skill count").line, "another getter is called beside"));
}
void MissingDependency() {
    const LineList map = MapWith([](FeatureCode& code) { Erase(code, FeatureCode::CheatAt(CHEAT_SITE_META_READY), 0x80); });
    CHECK(IsAt(map, kSurveyCheats, "Meta-Skill readiness", "MISSING") && IsAt(map, kSurveyCheats, "Meta-Skill count", "UNRESOLVED"));
    CHECK(FeatureIs(map, "Cheat Infinite Meta-Skills", "MISSING") && FeatureIs(map, "Cheat Infinite Health", "UNIQUE"));
}
void IncompleteSet() {
    const LineList map = MapWith([](FeatureCode& code) { Erase(code, FeatureCode::CheatAt(CHEAT_SITE_DAMAGE), 0x80); });
    for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
        CHECK(IsAt(map, kSurveyCheats, cheat_site_name(CheatSite(site)), site == CHEAT_SITE_DAMAGE ? "MISSING" : "UNIQUE"));
    }
}
void ElevenCheats() {
    CHECK(CHEAT_COUNT == 11);
    for (const char* key : kImages) {
        const Guest* image = ImageOrSkip(key);
        for (int cheat = 0; image && cheat < CHEAT_COUNT; ++cheat) {
            const About about(cheat_info(CheatId(cheat))->name);
            for (const Hidden hidden : kEveryHiding) {
                const Score score = ScoreOf(LookAt(key, *image, hidden, kSurveyCheats), key, cheat_sites_needed(CheatId(cheat)));
                NothingWrong(score);
                CHECK(hidden == Hidden::kFamily || score.right == score.expected);
                if (hidden == Hidden::kFamily) {
                    Tell(key, hidden, cheat_info(CheatId(cheat))->name, score);
                }
            }
        }
    }
}
void NoIndirectReference() {
    const std::string map = Joined(MapOf(WholeGame(), EarlyBuilds()));
    CHECK(!Has(map, "CUSA10602-1.04") && !Has(map, "CUSA19610-1.02"));
    for (const Surveyed& surveyor : kSurveyors) { // without any reference there is nothing to go by
        const std::optional<Guest> guest = BlankGuest(1u << 20);
        const CodeSurvey survey = SurveyWithout(*guest, {}, surveyor);
        CHECK(!survey.validated && !survey.like[0]);
        for (size_t i = 0; i < survey.point_count; ++i) {
            CHECK(!survey.points[i].found);
        }
    }
    for (const char* key : kImages) {
        for (const Hidden hidden : kEveryHiding) {
            const std::vector<std::string> known = Known(key, hidden);
            CHECK(!known.empty() && std::find(known.begin(), known.end(), key) == known.end());
        }
    }
}
void NoFalsePositive() {
    size_t accepted = 0, looked = 0;
    for (const char* key : kImages) {
        const Guest* image = ImageOrSkip(key);
        for (const Hidden hidden : kEveryHiding) {
            for (size_t i = 0; image && i < kSurveyCount; ++i, ++looked) {
                accepted += ScoreOf(LookAt(key, *image, hidden, kSurveyors[i].feature), key).wrong_accepted;
            }
        }
    }
    std::printf("  RESULT wrong places accepted: %zu in %zu searches\n", accepted, looked);
    CHECK(accepted == 0);
}
void KnownBehaviour() {
    CHECK(FeatureIs(WholeMap(), "Cheat Infinite Meta-Skills", "VERIFIED"));
    for (const GameBuild& build : SupportedBuilds()) {
        const Guest* image = ImageOrSkip(BuildKey(build));
        if (!image) {
            continue;
        }
        const About about(build.label);
        CheatSiteFound sites[CHEAT_SITE_COUNT];
        char why[160] = "";
        CHECK(cheat_sites_locate(image->bytes.data(), image->size, CodeBuildKey(build).c_str(), sites, why, sizeof(why)) == CHEAT_SITES_FOUND);
        CodeSurvey survey{};
        cheat_sites_survey(image->bytes.data(), image->size, &survey);
        CHECK(survey.validated && !survey.problem[0]);
        for (size_t i = 0; i < CHEAT_SITE_COUNT; ++i) {
            CHECK(sites[i].right && survey.points[i].offset == sites[i].offset && !survey.points[i].found_by);
        }
    }
}

// ---------------------------------------------------------------------- letters ---

std::span<const uint8_t> Whole(const Guest& image) { return std::span(image.bytes).first(image.size); }

// Every registered page is there; with its letters unknown it is told as nobody's.
void LettersOf(const char* key, Hidden hidden, const char* name) {
    const Guest* image = ImageOrSkip(key);
    if (!image) {
        return;
    }
    const std::vector<mods::GlyphTable> tables = mods::FindGlyphTables(Whole(*image), KnownBuilds(key, hidden));
    const GameBuild& build = RealBuild(key);
    std::set<uint64_t> registered;
    for (const TextLanguage& language : build.text_languages) {
        for (size_t font = 0; font < mods::GlyphFonts().size(); ++font) {
            if (const std::optional<uint64_t> address = mods::GlyphPageAddress(build, font, language.key)) {
                registered.insert(*address);
            }
        }
    }
    CHECK(!registered.empty());
    size_t found = 0;
    for (const mods::GlyphTable& table : tables) {
        std::printf("  letters at 0x%llx: %s, %zu pages, %zu letters\n", static_cast<unsigned long long>(table.address), table.known ? table.known : "nobody's", table.pages,
                    table.letters);
        CHECK(table.letters >= 95 && table.sha256.size() == 64);
        if (registered.contains(table.address)) {
            ++found;
            CHECK(name ? table.known && Has(table.known, name) : !table.known);
        }
    }
    CHECK(found == registered.size());
}
void AsianWithoutReference() { LettersOf("CUSA18093-1.00", Hidden::kBuild, nullptr); }
void FourAsianPages() {
    const Guest* image = ImageOrSkip("CUSA18093-1.00");
    if (!image) {
        return;
    }
    std::map<uint64_t, std::string> known;
    size_t nobodys = 0;
    for (const mods::GlyphTable& table : mods::FindGlyphTables(Whole(*image), SupportedBuilds())) {
        if (table.known) {
            known[table.address] = table.known;
        }
        nobodys += !table.known;
    }
    CHECK((known == std::map<uint64_t, std::string>{{0x711480, "font letters, Simplified Chinese"},
                                                    {0x744480, "font letters, Traditional Chinese"},
                                                    {0x785c80, "fontbt letters, Simplified Chinese"},
                                                    {0x7b8c80, "fontbt letters, Traditional Chinese"}}));
    CHECK(nobodys == 2); // two more tables of the edition that no supported language uses
}
void JapaneseLetters() {
    for (const char* key : {"CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04"}) {
        LettersOf(key, Hidden::kBuild, "Japanese");
        LettersOf(key, Hidden::kRegion, nullptr);
    }
}
void WesternLetters() {
    for (const char* key : {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02"}) {
        LettersOf(key, Hidden::kBuild, "western");
        LettersOf(key, Hidden::kRegion, nullptr);
    }
}
void UnknownTable() {
    const std::string line = After(MapOf(WithLetters()), kLetters);
    CHECK(line.starts_with("of no known build; first page of 2048 bytes, SHA-256 " + Sha256(LettersPage(3))));
    CHECK(Has(line, " letters, ") && Has(line, "last atlas cell ") && Has(line, "the number of pages is not known"));
}
void PartOfTable() {
    const std::string page = LettersPage(3);
    const auto tables = [](const std::string& bytes) { return mods::FindGlyphTables(Bytes(bytes), SupportedBuilds()); };
    CHECK(tables(page).size() == 1 && tables(page + page).size() == 2 && tables(page + page).front().pages == 1);
    CHECK(tables(page.substr(0, page.size() - 1)).empty());
    std::string changed = page;
    changed['A' * mods::kGlyphRecordSize] ^= 1;
    CHECK(tables(changed).empty());
}
void RegionalContent() {
    const std::pair<const char*, const char*> cases[] = {{"CUSA19620-1.00", "western"}, {"CUSA10602-1.03", "Japanese"}, {"CUSA18093-1.00", "Chinese"}};
    for (const auto& [key, name] : cases) {
        const Guest* image = ImageOrSkip(key);
        if (!image) {
            continue;
        }
        size_t named = 0;
        for (const mods::GlyphTable& table : mods::FindGlyphTables(Whole(*image), SupportedBuilds())) {
            named += table.known != nullptr;
            CHECK(!table.known || Has(table.known, name));
        }
        CHECK(named >= 2);
    }
    CHECK(Has(After(WholeMap(), "  closest by part: "), "letters none"));
}

// ---------------------------------------------------------------- the title menu ---

const ExitGameLabels& SomeLabels() {
    static const ExitGameAsset asset = [] {
        ExitGameAsset read{};
        size_t size = 0;
        const uint8_t* data = exit_game_embedded_asset(&size);
        REQUIRE(exit_game_asset_parse(data, size, &read) && read.count);
        return read;
    }();
    return asset.languages[0];
}

void FeatureEverywhere(const char* feature) {
    for (const char* key : kImages) {
        const Guest* image = ImageOrSkip(key);
        if (!image) {
            continue;
        }
        for (const Hidden hidden : kEveryHiding) {
            const Score score = ScoreOf(LookAt(key, *image, hidden, feature), key);
            Tell(key, hidden, feature, score);
            NothingWrong(score);
            CHECK(hidden == Hidden::kFamily || score.right == score.expected);
        }
    }
}
void ExitGame() {
    FeatureEverywhere(kSurveyExitGame);
    for (const char* key : {"CUSA19610-1.00", "CUSA10602-1.00", "CUSA18093-1.00"}) {
        const fs::path folder = RealGame(RealBuild(key));
        if (folder.empty()) {
            Skip(std::string("no local game folder of ") + key + ": its title files");
            continue;
        }
        const About about(key);
        const BuildSurvey survey = SurveyOf(*OpenFolderSource(folder), ReadWhole(folder / "sce_sys" / "param.sfo"), KnownBuilds(key, Hidden::kBuild));
        std::string made;
        for (const EntryFact& entry : survey.title_files) {
            made += Joined(entry.made);
        }
        CHECK(Has(made, "the size and arrangement of a known text atlas") && Has(made, "the art of "));
    }
}
void UnknownTexture() {
    const ExitGameLabels& labels = SomeLabels();
    const std::string blank = Joined(TitleTextureFacts(Bytes(TexturePack(labels.width, labels.height, labels.pitch, labels.data_size))));
    CHECK(Has(blank, "of a known text atlas") && Has(blank, "its letters are no known language's: new art is needed"));
    const std::string other = Joined(TitleTextureFacts(Bytes(TexturePack(64, 32, 64, 2048))));
    CHECK(Has(other, "texture 0: 64 x 32, pitch 64, format 41, tiling 13, 2048 bytes, CRC32 ") && Has(other, "no texture is arranged as a known atlas"));
    const std::string pack = TexturePack(64, 32, 64, 2048);
    for (const size_t size : {size_t(0), size_t(3), size_t(0x30), pack.size() - 1}) {
        CHECK(Has(Joined(TitleTextureFacts(Bytes(pack.substr(0, size)))), "no texture pack of a known kind"));
    }
    CHECK(Has(Joined(TitleLayoutFacts(Bytes("FMBS"))), "no menu layout of a known kind"));
    CHECK(Has(Joined(TitleLayoutFacts(Bytes("FMBS" + std::string(0x400, '\0')))), "a section is outside the file"));
    CHECK(Says(WholeMap(), "  title file ROBO_KO.CPK gui/title.ftx / it is no texture pack of a known kind"));
}

// ---------------------------------------------------------------- the other code ---

void Ultrawide() { FeatureEverywhere(kSurveyWideView); }
void AspectRatio() {
    for (const char* key : kImages) {
        const Guest* image = ImageOrSkip(key);
        if (!image) {
            continue;
        }
        const CodeSurvey& survey = LookAt(key, *image, Hidden::kBuild, kSurveyWideView);
        CHECK(survey.validated && !survey.problem[0]);
        const Score score = ScoreOf(LookAt(key, *image, Hidden::kRegion, kSurveyWideView), key);
        CHECK(score.right == score.expected);
    }
    CHECK(FeatureIs(WholeMap(), "True Aspect Ratio", "VERIFIED"));
}
std::optional<uint32_t> ValueOf(const CodeSurvey& survey, std::string_view name) {
    for (size_t i = 0; i < survey.value_count; ++i) {
        if (survey.values[i].name == name) {
            return survey.values[i].value;
        }
    }
    return std::nullopt;
}
void FirstPass() {
    CHECK(After(MapOf(WithPasses(17)), std::string("  value ") + kSurveyWideView + " / " + kPassByCode + ": ") == "0xb");
    CHECK(After(WholeMap(), std::string("  value ") + kSurveyWideView + " / " + kPassByCode + ": ").empty()); // no call, no claim
    for (const char* key : kImages) {
        const Guest* image = ImageOrSkip(key);
        if (!image) {
            continue;
        }
        const uint32_t truth = wide_view_layout(CodeBuildKey(RealBuild(key)).c_str())->first_world_pass;
        for (const Hidden hidden : kEveryHiding) {
            const std::optional<uint32_t> found = ValueOf(LookAt(key, *image, hidden, kSurveyWideView), kPassByCode);
            CHECK(found ? *found == truth : hidden == Hidden::kFamily);
        }
    }
}
void LaterFamilyHidden() {
    for (const char* key : {"CUSA19610-1.02", "CUSA10602-1.04"}) {
        const Guest* image = ImageOrSkip(key);
        if (!image) {
            continue;
        }
        const CodeSurvey& survey = LookAt(key, *image, Hidden::kFamily, kSurveyWideView);
        const Score score = ScoreOf(survey, key);
        Tell(key, Hidden::kFamily, kSurveyWideView, score);
        NothingWrong(score);
        CHECK(score.right >= 24 && !survey.validated); // 11 were found by their bytes alone
        for (size_t i = 0; i < survey.point_count; ++i) {
            const CodePoint& point = survey.points[i];
            CHECK(point.found == 1 || !survey.known(key, i) || !point.expected || Explained(point));
        }
    }
}
void MenuButtons() { FeatureEverywhere(kSurveyMenuButtons); }
void SkipIntro() { FeatureEverywhere(kSurveySkipIntro); }

void Lzcnt() {
    for (const char* key : kImages) {
        const Guest* image = ImageOrSkip(key);
        if (!image) {
            continue;
        }
        const LzcntBuild& truth = *std::find_if(std::begin(lzcnt_builds), std::end(lzcnt_builds), [&](const LzcntBuild& build) { return std::string_view(build.build) == key; });
        for (const Hidden hidden : kEveryHiding) {
            const std::vector<std::string> known = Known(key, hidden);
            std::vector<const char*> keys;
            for (const std::string& name : known) {
                keys.push_back(name.c_str());
            }
            const CodeReferences references{keys.data(), keys.size()};
            const CodeRange everything{0, uint32_t(image->size)};
            std::vector<LzcntSite> sites(1u << 16);
            sites.resize(std::min(sites.size(), lzcnt_compat_sites(image->bytes.data(), image->size, &everything, 1, &references, sites.data(), sites.size())));
            size_t same = 0, other_cut = 0, absent = 0;
            std::vector<CodeRange> cuts;
            for (size_t i = 0; i < truth.count; ++i) {
                const uint32_t instruction = truth.offsets[i] + truth.shapes[i].first;
                const auto site = std::find_if(sites.begin(), sites.end(), [&](const LzcntSite& found) { return found.instruction == instruction; });
                if (site == sites.end()) {
                    ++absent;
                    continue;
                }
                const bool exact = site->offset == truth.offsets[i] && site->length == truth.shapes[i].length;
                same += exact;
                other_cut += !exact && site->length;
                cuts.push_back({site->offset, site->length});
            }
            std::vector<uint8_t> entered(cuts.size());
            code_shape_entered(image->bytes.data(), image->size, cuts.data(), cuts.size(), entered.data());
            const auto unsafe = std::count(entered.begin(), entered.end(), uint8_t(1));
            std::printf("  RESULT %s, %s, LZCNT: expected %zu, same cut %zu, another valid cut %zu, absent %zu, entered by a jump %zu\n", key, kHidingNames[size_t(hidden)],
                        truth.count, same, other_cut, absent, size_t(unsafe));
            CHECK(!absent && !unsafe);
        }
    }
}
void AlternativeForm() {
    const LineList map = MapWith([](FeatureCode& code) {
        Erase(code, FeatureCode::CheatAt(CHEAT_SITE_BRAIN_LOAD), 0x80);
        code.Put(FeatureCode::CheatAt(CHEAT_SITE_BRAIN_LOAD), EarlierForm(CHEAT_SITE_BRAIN_LOAD));
    });
    const Place place = PlaceOf(map, kSurveyCheats, "brain load");
    CHECK(place.state != "VERIFIED" && (Has(place.line, "; the form of A is at 0x3a") || Has(place.line, "; found by structure")));
}
void Inconclusive() {
    const LineList map = MapWith([](FeatureCode& code) {
        Erase(code, FeatureCode::CheatAt(CHEAT_SITE_BRAIN_LOAD), 0x80);
        code.Put(kFree, EarlierForm(CHEAT_SITE_BRAIN_LOAD));
        code.Put(kFree + 0x100, EarlierForm(CHEAT_SITE_BRAIN_LOAD));
    });
    CHECK(IsAt(map, kSurveyCheats, "brain load", "MISSING") && FeatureIs(map, "Cheat No Brain Overload", "MISSING"));
    // Two places in all are too few to name a reference.
    const LineList few = MapOfSurvey(WholeGame(), [](BuildSurvey& survey) {
        size_t left = 2;
        for (SurveyedPoint& point : survey.code.points) {
            point.found.found = left && point.known.front();
            point.found.offset = point.found.found ? point.known.front() : 0;
            left -= point.found.found;
        }
    });
    CHECK(After(few, kClosest).starts_with("inconclusive"));
}
void WrongReference() {
    const LineList map = MisleadingMap();
    CHECK(After(map, kClosest).starts_with("B;"));
    const std::string parts = After(map, "  closest by part: ");
    const std::string offsets = parts.substr(std::min(parts.size(), parts.find("offsets ")));
    CHECK(Has(offsets, Letter("CUSA10602-1.00")) && !Has(offsets, "B"));
}
void Tie() {
    const LineList map = MapOfSurvey(WholeGame(), [](BuildSurvey& survey) {
        for (SurveyedPoint& point : survey.code.points) {
            point.known[1] = point.known[0];
            point.found.found = point.found.expected = point.known[0] != 0;
            point.found.offset = point.known[0] ? point.known[0] + 0x40 : 0;
        }
    });
    const std::string closest = After(map, kClosest);
    CHECK(closest.starts_with("A B; equally close: A keeps ") && Has(closest, "; B keeps ") && closest.ends_with("none of its tables is used for this game"));
}

// ------------------------------------------------------- the family of code unknown ---

bool FoundRight(const char* key, const Guest& image, const char* feature, size_t site) {
    const CodeSurvey& survey = LookAt(key, image, Hidden::kFamily, feature);
    const CodePoint& point = survey.points[site];
    const bool right = point.found == 1 && point.offset == survey.known(CodeBuildKey(RealBuild(key)).c_str(), site) && point.unchecked;
    if (!right) {
        std::printf("  %s / %s: found %u at 0x%x\n", feature, point.name, unsigned(point.found), point.offset);
    }
    return right;
}
// The code before the render passes, the same in every family.
constexpr uint8_t kPassesLead[] = {0x41, 0x0f, 0x95, 0x84, 0x24, 0x48, 0x05, 0x00, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00};
CodePoint PassesOf(const char* key, Guest image, std::initializer_list<uint64_t> leads) {
    for (const uint64_t at : leads) {
        std::ranges::copy(kPassesLead, image.bytes.begin() + std::ptrdiff_t(at));
    }
    return SurveyWithout(image, Known(CodeBuildKey(RealBuild(key)), Hidden::kFamily), kSurveyors[FeatureIndex(kSurveyWideView)]).points[WIDE_SITE_PASSES];
}
// The earlier family's render passes have only that code in common with the later one's: there twice, it tells no place. The
// later family's have the whole structure of the earlier one's, which no second lead makes doubtful.
bool LeadTwiceTellsNothing(const char* key, const Guest& image) {
    const CodePoint once = LookAt(key, image, Hidden::kFamily, kSurveyWideView).points[WIDE_SITE_PASSES];
    const CodePoint twice = PassesOf(key, image, {image.size - 64});
    const bool by_lead = once.score == 0;
    const bool right = by_lead ? twice.found == 0 : twice.found == 1 && twice.offset == once.offset && twice.score == once.score;
    if (!right || by_lead == IsLater(key)) {
        std::printf("  render passes of %s: found %u at 0x%x with %u of %u; the lead twice: found %u at 0x%x\n", key, unsigned(once.found), once.offset,
                    once.score, once.full_score, unsigned(twice.found), twice.offset);
    }
    return right && by_lead != IsLater(key);
}
// Whichever family is unknown: where nothing else is, one lead tells the place behind it and two tell none.
bool LoneLeadsJudged(const char* key) {
    const Guest blank = BlankGuest(1u << 20);
    const CodePoint one = PassesOf(key, blank, {0x4000});
    return one.found == 1 && one.offset == 0x4000 + sizeof(kPassesLead) && PassesOf(key, blank, {0x4000, 0x8000}).found == 0;
}
// What only another place of the same game tells: a function's distance, a call's number, a constant's only reader.
void FamilyFound() {
    CHECK(LoneLeadsJudged("CUSA19610-1.01") && LoneLeadsJudged("CUSA19610-1.02"));
    const LineList map = MapOf(WithMetaCalls(), EarlyBuilds());
    CHECK(IsAt(map, kSurveyCheats, "active unit", "UNIQUE", CheatPlace(CHEAT_SITE_ACTIVE_UNIT)));
    for (const auto& [site, at] : {std::pair(CHEAT_SITE_META_USE, kUseCall), std::pair(CHEAT_SITE_META_GAUGE, kGaugeCall)}) {
        CHECK(IsAt(map, kSurveyCheats, cheat_site_name(site), "UNIQUE", at));
        CHECK(Has(PlaceOf(map, kSurveyCheats, cheat_site_name(site)).line, "; found by relation to Meta-Skill "));
    }
    for (const char* key : kImages) {
        const Guest* image = ImageOrSkip(key);
        if (!image) {
            continue;
        }
        const About about(key);
        for (const CheatSite site : {CHEAT_SITE_EP_SPEND, CHEAT_SITE_META_USE, CHEAT_SITE_META_GAUGE, CHEAT_SITE_ACTIVE_UNIT}) {
            CHECK(FoundRight(key, *image, kSurveyCheats, site));
        }
        CHECK(TitleOf(key) != "CUSA19610" || LeadTwiceTellsNothing(key, *image));
        for (const WideSite site : {WIDE_SITE_PASSES, WIDE_SITE_COPY_0, WideSite(WIDE_SITE_COPY_0 + 1), WideSite(WIDE_SITE_COPY_0 + 2), WIDE_SITE_TILE_TEXTURE}) {
            CHECK(FoundRight(key, *image, kSurveyWideView, site));
        }
        CHECK(ScoreOf(LookAt(key, *image, Hidden::kFamily, kSurveyCheats), key).right == 14);
        CHECK(ScoreOf(LookAt(key, *image, Hidden::kFamily, kSurveyWideView), key).right >= (IsLater(key) ? 24u : 21u));
    }
}
void EverythingFound(Hidden hidden) {
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build);
        const Guest* image = ImageOrSkip(key);
        for (size_t i = 0; image && i < kSurveyCount; ++i) {
            const Score score = ScoreOf(LookAt(key, *image, hidden, kSurveyors[i].feature), CodeBuildKey(build));
            Tell(key, hidden, kSurveyors[i].feature, score);
            CHECK(score.expected && score.right == score.expected && !score.wrong);
        }
    }
}
void BuildFound() { EverythingFound(Hidden::kBuild); }
void RegionFound() { EverythingFound(Hidden::kRegion); }

// Three calls of one function that look the same, or a constant's readers, in code made for the search alone.
struct SmallCode {
    SmallCode() : bytes(0x400, 0x90) {}
    void Put(size_t at, std::initializer_list<uint8_t> code) { std::copy(code.begin(), code.end(), bytes.begin() + std::ptrdiff_t(at)); }
    void Lead(uint32_t at, uint32_t length, uint32_t target) {
        const uint32_t distance = target - (at + length);
        std::memcpy(bytes.data() + at + length - 4, &distance, 4);
    }
    std::vector<uint8_t> bytes;
};
constexpr uint32_t kCalled = 0x300, kConstant = 0x380;
struct Asked {
    const SmallCode* code;
    unsigned number;
};
CodeShapePlace NumberedCall(unsigned number, bool second_differs) {
    constexpr short kAny = CODE_ANY;
    constexpr short kCall[] = {0x31, 0xf6, 0xe8, kAny, kAny, kAny, kAny, 0x48, 0x89, 0xc3, 0x48, 0x8b, 0x80, 0x20, 0x01, 0x00, 0x00};
    SmallCode code;
    for (uint32_t i = 1; i <= 3; ++i) {
        code.Put(0x40 * i, {0x31, 0xf6, 0xe8, 0, 0, 0, 0, 0x48, 0x89, 0xc3, 0x48, 0x8b, 0x80, 0x20, 0x01, 0x00, 0x00});
        code.Lead(0x40 * i + 2, 5, kCalled);
    }
    if (second_differs) {
        code.Put(0x80 + 7, {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90});
    }
    Asked asked{&code, number};
    const CodeShape shape{kCall, std::size(kCall), 2};
    CodeShapeSearch search{};
    search.forms = search.sites = search.places = 1;
    search.shapes = &shape;
    search.known = [](const void*, size_t, size_t) { return 0u; };
    search.context = &asked;
    search.callee = [](const void*, size_t) { return kCalled; };
    search.call_number = [](const void* context, const CodeShapePlace*, size_t, unsigned*) { return static_cast<const Asked*>(context)->number; };
    CodeShapePlace place{};
    code_shape_find(code.bytes.data(), code.bytes.size(), &search, &place);
    return place;
}
CodeShapePlace ReaderOfConstant(std::initializer_list<uint32_t> readers) {
    constexpr short kRead[] = {0x48, 0x8b, 0x05, CODE_ANY, CODE_ANY, CODE_ANY, CODE_ANY};
    SmallCode code;
    for (const uint32_t at : readers) {
        code.Put(at, {0x48, 0x8b, 0x05, 0, 0, 0, 0});
        code.Lead(at, 7, kConstant);
    }
    Asked asked{&code, 0};
    const CodeShape shapes[] = {{nullptr, 0, 0}, {kRead, std::size(kRead), 0}};
    CodeShapeSearch search{};
    search.forms = search.builds = 1;
    search.sites = search.places = 2;
    search.shapes = shapes;
    search.known = [](const void*, size_t, size_t place) { return place ? 0x180u : 0x140u; };
    search.context = &asked;
    search.fits = [](const void* context, size_t, uint32_t at) {
        const std::vector<uint8_t>& bytes = static_cast<const Asked*>(context)->code->bytes;
        int32_t distance = 0;
        std::memcpy(&distance, bytes.data() + at + 3, 4);
        return int(bytes[at] == 0x48 && int64_t(at) + 7 + distance == kConstant);
    };
    search.fits_alone = [](const void*, size_t site) { return int(site == 1); };
    CodeShapePlace places[2] = {{CODE_FOUND_EXACT, 0x140, 0, 0, 0, 0, 0}, {}};
    code_shape_find(code.bytes.data(), code.bytes.size(), &search, places);
    return places[1];
}
void NothingWrongAccepted() {
    CHECK(NumberedCall(2, false).how == CODE_FOUND_RELATION && NumberedCall(2, false).at == 0x82);
    CHECK(NumberedCall(0, false).how == CODE_FOUND_NOT && NumberedCall(4, false).how == CODE_FOUND_NOT && NumberedCall(2, true).how == CODE_FOUND_NOT);
    CHECK(ReaderOfConstant({0x1A0}).how == CODE_FOUND_RELATION && ReaderOfConstant({0x1A0}).at == 0x1A0);
    CHECK(ReaderOfConstant({0x1A0, 0x1B0}).how == CODE_FOUND_NOT && ReaderOfConstant({}).how == CODE_FOUND_NOT);
    const LineList twice = MapOf(WithMetaCalls(2), EarlyBuilds());
    for (const CheatSite site : {CHEAT_SITE_META_USE, CHEAT_SITE_META_GAUGE}) {
        CHECK(!PlaceOf(twice, kSurveyCheats, cheat_site_name(site)).at);
    }
    for (const char* key : kImages) {
        const Guest* image = ImageOrSkip(key);
        for (const Hidden hidden : kEveryHiding) {
            for (size_t i = 0; image && i < kSurveyCount; ++i) {
                const CodeSurvey& survey = LookAt(key, *image, hidden, kSurveyors[i].feature);
                NothingWrong(ScoreOf(survey, key));
                for (size_t point = 0; point < survey.point_count; ++point) {
                    CHECK(!survey.points[point].found_by || survey.points[point].unchecked);
                }
            }
        }
    }
}
// One image is searched once for one set of known builds, and what another set found is never the answer.
void IndependentSearches() {
    const Guest guest = MadeUpGuest();
    const std::string content = ContentOf(guest);
    const Surveyed& cheats = kSurveyors[FeatureIndex(kSurveyCheats)];
    const std::set<std::string> all = CodeBuildKeys();
    const Search open{{all.begin(), all.end()}, &cheats}, hidden{Known("CUSA10602-1.04", Hidden::kFamily), &cheats};
    const size_t before = AllSearches().found.size();
    const CodeSurvey& whole = SearchIn(guest, content, open);
    const CodeSurvey& part = SearchIn(guest, content, hidden);
    CHECK(AllSearches().found.size() == before + 2 && &whole != &part);
    CHECK(whole.validated && !part.validated && NamesNoHidden(part, "CUSA10602-1.04", Hidden::kFamily) && !NamesNoHidden(whole, "CUSA10602-1.04", Hidden::kFamily));
    CHECK(&SearchIn(guest, content, hidden) == &part && &SearchIn(guest, content, open) == &whole && AllSearches().found.size() == before + 2);
    CHECK(SameFinds(part, SurveyWithout(guest, hidden.known, cheats)) && SameFinds(whole, SurveyWithout(guest, open.known, cheats)));
    Guest changed = guest;
    changed.bytes[0x10] ^= 1;
    CHECK(ContentOf(changed) != content);

    std::set<std::string> contents;
    size_t images = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const RealImage* image = RealImageOf(build);
        const RealImage* same = build.code_build[0] ? RealImageOf(RealBuild(build.code_build)) : nullptr;
        if (image) {
            ++images;
            contents.insert(image->content);
            CHECK(!same || image->content == same->content);
        }
    }
    if (images == SupportedBuilds().size()) {
        CHECK(contents.size() == std::size(kImages));
    } else {
        Skip("not every real boot image is here: the European images as the American ones");
    }
}

// ------------------------------------------------------- the first render pass ---

std::string OfForm(const LineList& map) { return After(map, std::string("  value ") + kSurveyWideView + " / " + kPassOfForm + ": "); }
std::string ByCode(const LineList& map) { return After(map, std::string("  value ") + kSurveyWideView + " / " + kPassByCode + ": "); }
bool Says(const CodeSurvey& survey, std::string_view word) { return survey.undecided && Has(survey.undecided, word); }

void FirstJapanesePass() {
    const CodeSurvey* found = WideOfBuild(RealBuild("CUSA10602-1.00"));
    if (found) {
        CHECK(ValueOf(*found, kPassOfForm) == 10u && ValueOf(*found, kPassByCode) == 10u && Says(*found, "conversions agree"));
    }
}
void EveryFieldAgrees() {
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build));
        if (const CodeSurvey* found = WideOfBuild(build)) {
            const std::optional<uint32_t> form = ValueOf(*found, kPassOfForm);
            CHECK(form && form == ValueOf(*found, kPassByCode) && !Says(*found, "AMBIGUOUS"));
            CHECK(*form == wide_view_layout(CodeBuildKey(build).c_str())->first_world_pass);
        }
    }
    const std::string doubted = std::string("undecided ") + kSurveyWideView + ": AMBIGUOUS";
    const LineList agreeing = MapOf(WithPasses(17));
    CHECK(OfForm(agreeing) == "0xb" && ByCode(agreeing) == "0xb" && !Has(Joined(agreeing), doubted));
    const LineList against = MapOf(WithPasses(16));
    CHECK(OfForm(against).empty() && ByCode(against) == "0xa" && Has(Joined(against), doubted));
}
void StructuralTie() {
    const WideBlob blob = MakeWideBlob("CUSA10602-1.00");
    CodeSurvey survey{};
    wide_view_survey_with(blob.bytes.data(), blob.bytes.size(), nullptr, &survey);
    CHECK(!ValueOf(survey, kPassOfForm) && !ValueOf(survey, kPassByCode) && Says(survey, "AMBIGUOUS"));
}
void EveryFirstPass() {
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build));
        CHECK(wide_view_layout(CodeBuildKey(build).c_str())->first_world_pass == FirstPassOf(build));
        if (const CodeSurvey* found = WideOfBuild(build)) {
            CHECK(ValueOf(*found, kPassOfForm) == FirstPassOf(build));
        }
    }
}

// ------------------------------------------------------- the title textures ---

std::string Art(char fill, uint32_t pixels = 2048) {
    std::string pack = TexturePack(64, 32, 64, pixels);
    pack.back() = fill;
    return pack;
}
void LargeTexture() {
    constexpr uint32_t kPixels = 40u << 20;
    const std::string pack = Art('a', kPixels);
    ForgetTitleWork();
    const std::vector<EntryFact> facts = TitlesOf(WithTitles(PackedFile(pack), Art('b')));
    CHECK(facts.size() == 2 && facts[0].size == pack.size() && facts[0].size > (32u << 20));
    CHECK(facts.size() == 2 && facts[0].crc == Crc32(Bytes(pack)) && Has(Joined(facts[0].made), std::to_string(kPixels) + " bytes, CRC32 "));
}
void ReusedFacts() {
    const Files game = WithTitles(PackedFile(Art('a')), Art('b'));
    ForgetTitleWork();
    const std::vector<EntryFact> first = TitlesOf(game);
    const TitleWork once = TitleWorkSoFar();
    const std::vector<EntryFact> again = TitlesOf(game);
    CHECK(once.unpacked == 2 && !once.reused && TitleWorkSoFar().unpacked == 2 && TitleWorkSoFar().reused == 2);
    CHECK(first.size() == 2 && SameFacts(first, again));
}
void ChangedTexture() {
    ForgetTitleWork();
    const std::vector<EntryFact> before = TitlesOf(WithTitles(Art('a'), Art('a')));
    const std::vector<EntryFact> after = TitlesOf(WithTitles(Art('c'), Art('a')));
    CHECK(TitleWorkSoFar().unpacked == 2);
    CHECK(before.size() == 2 && after.size() == 2 && after[0].crc != before[0].crc && after[1].crc == before[1].crc);
}
bool SameSizeToldApart() {
    const std::vector<EntryFact> facts = TitlesOf(WithTitles(Art('a'), Art('b')));
    return facts.size() == 2 && facts[0].size == facts[1].size && facts[0].crc != facts[1].crc;
}
void SameSize() {
    ForgetTitleWork();
    CHECK(SameSizeToldApart());
    CHECK(TitleWorkSoFar().unpacked == 2 && !TitleWorkSoFar().reused);
}
void TruncatedTexture() {
    const std::string packed = PackedFile(Art('a'));
    ForgetTitleWork();
    CHECK(TitlesOf(WithTitles(packed.substr(0, packed.size() / 2), packed.substr(0, 12))).empty());
    const std::vector<EntryFact> cut = TitlesOf(WithTitles(packed.substr(0, packed.size() / 2), Art('a').substr(0, 0x200)));
    CHECK(cut.size() == 1 && Has(Joined(cut[0].made), "it is no texture pack of a known kind"));
}
void OversizedTexture() {
    for (const uint32_t size : {200u << 20, 0xFFFFFFFFu}) {
        ForgetTitleWork();
        CHECK(TitlesOf(WithTitles(Claiming(size), Claiming(size))).empty());
        CHECK(!TitleWorkSoFar().unpacked && !TitleWorkSoFar().reused);
    }
}
void UnpackedOnce() {
    const std::string packed = PackedFile(Art('a'));
    ForgetTitleWork();
    const std::vector<EntryFact> facts = TitlesOf(WithTitles(packed, packed));
    CHECK(TitleWorkSoFar().unpacked == 1 && TitleWorkSoFar().reused == 1);
    CHECK(facts.size() == 2 && facts[0].crc == facts[1].crc && facts[0].made == facts[1].made);
}
void NothingHiddenReused() {
    const Files game = WithTitles(Art('a'), Art('b'));
    ForgetTitleWork();
    const std::vector<EntryFact> every = TitlesOf(game);
    CHECK(SameFacts(every, TitlesOf(game, KnownBuilds("CUSA10602-1.00", Hidden::kBuild))));
    const Guest* image = ImageOrSkip("CUSA10602-1.00");
    for (const Hidden hidden : kEveryHiding) {
        if (image && WideOfBuild(RealBuild("CUSA10602-1.00"))) {
            const CodeSurvey& found = LookAt("CUSA10602-1.00", *image, hidden, kSurveyWideView);
            const std::optional<uint32_t> form = ValueOf(found, kPassOfForm);
            CHECK((!form || form == 10u) && NamesNoHidden(found, "CUSA10602-1.00", hidden));
        }
    }
}
// The facts a survey gives are the ones the content gives when it is read directly.
void SameAsDirect() {
    const std::string pack = Art('a'), packed = PackedFile(Art('b'));
    ForgetTitleWork();
    for (int round = 0; round < 2; ++round) {
        const std::vector<EntryFact> facts = TitlesOf(WithTitles(pack, packed));
        CHECK(facts.size() == 2);
        for (size_t i = 0; i < facts.size() && i < 2; ++i) {
            const std::string content = Art(i ? 'b' : 'a');
            CHECK(facts[i].size == content.size() && facts[i].crc == Crc32(Bytes(content)) && facts[i].made == TitleTextureFacts(Bytes(content)));
        }
    }
}

constexpr Scenario kScenarios[] = {
    {276, "cheats of USA 1.00 with its build, region and family unknown", Usa100},
    {277, "cheats of USA 1.01", Usa101},
    {278, "cheats of USA 1.02", Usa102},
    {279, "cheats of Japan 1.00", Japan100},
    {280, "cheats of Japan 1.03", Japan103},
    {281, "cheats of Japan 1.04", Japan104},
    {282, "cheats of Asia 01.01", Asia101},
    {283, "cheats of Europe 1.00", Europe100},
    {284, "cheats of Europe 1.01", Europe101},
    {285, "the whole family of code absent", FamilyAbsent},
    {286, "the whole region absent", RegionAbsent},
    {287, "the original wrong unique match", OriginalWrongMatch},
    {288, "a structural match that is invalid", InvalidStructure},
    {289, "a wrong relation", WrongRelation},
    {290, "a missing dependency", MissingDependency},
    {291, "an incomplete set", IncompleteSet},
    {292, "each of the eleven cheats", ElevenCheats},
    {293, "no reference used indirectly", NoIndirectReference},
    {294, "no false positive accepted", NoFalsePositive},
    {295, "the supported builds as before", KnownBehaviour},
    {296, "Asian letters without their reference", AsianWithoutReference},
    {297, "the four Asian pages", FourAsianPages},
    {298, "Japanese letters", JapaneseLetters},
    {299, "western letters", WesternLetters},
    {300, "an unknown table of letters", UnknownTable},
    {301, "a part of a table", PartOfTable},
    {302, "regional content told apart", RegionalContent},
    {303, "Exit Game", ExitGame},
    {304, "an unknown title texture", UnknownTexture},
    {305, "True Ultrawide", Ultrawide},
    {306, "True Aspect Ratio", AspectRatio},
    {307, "the first render pass of the world", FirstPass},
    {308, "True Ultrawide with the later family unknown", LaterFamilyHidden},
    {309, "Japanese Menu Buttons", MenuButtons},
    {310, "Skip Intro", SkipIntro},
    {311, "LZCNT in the seven images", Lzcnt},
    {312, "a known alternative form", AlternativeForm},
    {313, "evidence that does not decide", Inconclusive},
    {314, "a misleading structural reference", WrongReference},
    {315, "a tie between references", Tie},
    {456, "the family of code hidden: what other places tell", FamilyFound},
    {457, "everything found with the build hidden", BuildFound},
    {458, "everything found with the region hidden", RegionFound},
    {459, "no wrong place accepted", NothingWrongAccepted},
    {466, "the first render pass of the first Japanese build", FirstJapanesePass},
    {467, "every field of the diagnosis agrees", EveryFieldAgrees},
    {468, "a structural tie in an unknown version", StructuralTie},
    {470, "the first render pass of the nine builds", EveryFirstPass},
    {471, "a title texture above 32 MiB", LargeTexture},
    {472, "facts used again safely", ReusedFacts},
    {473, "a changed texture unpacked anew", ChangedTexture},
    {474, "files of one size told apart", SameSize},
    {475, "a truncated texture", TruncatedTexture},
    {476, "a texture above the limit", OversizedTexture},
    {477, "equal content unpacked once", UnpackedOnce},
    {478, "nothing hidden comes back through reuse", NothingHiddenReused},
    {479, "reused facts equal direct ones", SameAsDirect},
    {460, "searches kept apart by what they may know", IndependentSearches},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, independent discovery", argc, argv); }
