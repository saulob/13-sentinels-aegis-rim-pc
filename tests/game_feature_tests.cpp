// Controller icons, language support, build status and Skip Intro settings on the launcher side: the embedded Xbox patches,
// the prompt archives and voice banks each of the nine builds really reads, the patch applied to, switched on and reverted
// from the real entries it changes, refusals, an earlier patch, rollback, shared hard links and the settings. The game's
// archives are read in place, from a prepared game or from the packages of TSR_TEST_PACKAGES; what is in neither is told as
// skipped, never replaced by synthetic data.
#include "announced.h"
#include "official_sprites.h"
#include "virtual_archive.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "controller_prompts.h"
#include "cpk_patch.h"
#include "game_files.h"
#include "game_profile.h"
#include "settings.h"
#include "tsr_launcher.h"
#include "language_support.h"
#include "utf8.h"

namespace fs = std::filesystem;
using namespace tsr;
using fixture::Read;
using fixture::Skip;

namespace {

const GameBuild& Build(const char* version) {
    for (const GameBuild& build : SupportedBuilds()) {
        if (std::string_view(build.version) == version) {
            return build;
        }
    }
    throw fixture::Unprepared(std::string("the build ") + version);
}

const fixture::TempFolder& Scratch() {
    static const fixture::TempFolder folder;
    return folder;
}

bool IsManualEntry(std::string_view name) {
    return name.starts_with("Manual/Manual") && name.ends_with(".ftx");
}

bool Contains(std::span<const char* const> names, std::string_view name) {
    for (const char* candidate : names) {
        if (name == candidate) {
            return true;
        }
    }
    return false;
}

void TestEmbeddedPatches() {
    for (const char* version : {"1.00", "1.01", "1.02"}) {
        const GameBuild& build = Build(version);
        std::string error;
        const std::optional<BlockPatch> patch = ParseBlockPatch(XboxPromptsPatch(build), &error);
        CHECK(patch.has_value());
        if (!patch) {
            continue;
        }
        const bool update = std::string_view(version) == "1.02";
        size_t atlas = 0;
        for (const BlockPatchTarget& target : patch->targets) {
            CHECK(Contains(build.prompt_archives, target.archive));
            CHECK(target.crc_before != target.crc_after && !target.runs.empty());
            uint64_t end = 0;
            bool runs_ordered = true;
            for (const BlockRun& run : target.runs) {
                runs_ordered = runs_ordered && run.offset >= end && uint64_t(run.offset) + 16 <= target.size;
                end = uint64_t(run.offset) + 16;
            }
            CHECK(runs_ordered);
            if (IsManualEntry(target.name)) {
                CHECK(target.size == 2089424);
            } else {
                ++atlas;
                CHECK(target.name == (update ? "gui/interface.ftx" : "GUI/Interface.ftx"));
                CHECK(target.size == 5768336);
                CHECK(update == target.archive.starts_with("ROBO_PATCH2_"));
            }
        }
        CHECK(atlas == 5);
        for (const char* archive : build.prompt_archives) {
            size_t manual = 0;
            for (const BlockPatchTarget& target : PatchForArchive(*patch, archive).targets) {
                manual += IsManualEntry(target.name);
            }
            CHECK(!PatchForArchive(*patch, archive).targets.empty());
            CHECK(manual >= 10 || std::string_view(archive).starts_with("ROBO_PATCH2_"));
        }
    }
    CHECK(XboxPromptsPatch(Build("1.01")).data() == XboxPromptsPatch(Build("1.00")).data());
    CHECK(XboxPromptsPatch(Build("1.02")).data() != XboxPromptsPatch(Build("1.00")).data());
    CHECK(Build("1.00").prompt_archives.size() == 5 && Build("1.01").prompt_archives.size() == 5);
    CHECK(Build("1.02").prompt_archives.size() == 10);
    CHECK(Build("1.00").prompt_archives.front() == std::string_view("ROBO_US.CPK"));
    CHECK(Build("1.02").prompt_archives.back() == std::string_view("ROBO_PATCH2_SP.CPK"));

    const std::span<const uint8_t> bytes = XboxPromptsPatch(Build("1.00"));
    CHECK(!ParseBlockPatch(std::span<const uint8_t>()).has_value());
    CHECK(!ParseBlockPatch(bytes.first(bytes.size() - 1)).has_value());
    std::vector<uint8_t> trailing(bytes.begin(), bytes.end());
    trailing.push_back(0);
    CHECK(!ParseBlockPatch(trailing).has_value());
    std::vector<uint8_t> older(bytes.begin(), bytes.end());
    older[4] = '2';
    CHECK(!ParseBlockPatch(older).has_value());
}

// Runs `act` while the file cannot be written; false where the system lets this account write it all the same.
bool WhileReadOnly(const fs::path& file, const std::function<void()>& act) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(file.c_str());
    SetFileAttributesW(file.c_str(), attributes | FILE_ATTRIBUTE_READONLY);
#else
    const fixture::OrdinaryAccount account;
    fs::permissions(file, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
#endif
    const bool kept = !std::fstream(file, std::ios::binary | std::ios::in | std::ios::out);
    if (kept) act();
#ifdef _WIN32
    SetFileAttributesW(file.c_str(), attributes);
#else
    fs::permissions(file, fs::perms::owner_write, fs::perm_options::add);
#endif
    return kept;
}

const char* const kOneArchive[] = {"ROBO_FR.CPK"};
const char* const kTwoArchives[] = {"ROBO_FR.CPK", "ROBO_GE.CPK"};

GameBuild BuildWith(std::span<const char* const> archives) {
    GameBuild build = Build("1.00");
    build.prompt_archives = archives;
    return build;
}

// ------------------------------------------------------------------------------ the archives a build reads ---

using OpenArchive = std::function<std::unique_ptr<std::istream>()>;

// The game's own archive of this name for a build: its update's before its base's. Empty with the reason in `why`.
OpenArchive OfficialArchive(const GameBuild& build, const std::string& name, std::string& why, std::string& from) {
    const auto prepared = [&](const GameBuild& installed) -> OpenArchive {
        const fs::path folder = lab::RealGame(installed);
        std::error_code ec;
        if (folder.empty() || !fs::is_regular_file(folder / name, ec)) return {};
        CpkArchive archive;
        if (!archive.OpenOriginal(folder / name) || !official::IsOfficial(name, archive)) return {};
        const auto whole = std::make_shared<const virtual_archive::Archive>(virtual_archive::OfInstalled(folder / name));
        from = "the prepared " + std::string(installed.label);
        return [whole] { return std::make_unique<virtual_archive::Stream>(whole); };
    };
    const auto packaged = [&](const PackageLayer& layer) -> OpenArchive {
        official::Package* const package = official::LayerOf(build, layer, {name});
        if (!package || !package->Archive(name)) return {};
        from = package->Name();
        return [package, name] { return package->Stream(name); };
    };
    if (OpenArchive own = prepared(build)) return own;
    for (const PackageLayer& layer : build.layers) {
        if (layer.update) {
            if (OpenArchive own = packaged(layer)) return own;
        }
    }
    if (const GameBuild* const base = BaseBuildOf(build, SupportedBuilds())) {
        if (OpenArchive own = prepared(*base)) return own;
    }
    for (const PackageLayer& layer : build.layers) {
        if (!layer.update) {
            if (OpenArchive own = packaged(layer)) return own;
        }
    }
    why = std::string(build.label) + ", " + name + ": neither in a prepared game nor in an official package of TSR_TEST_PACKAGES";
    return {};
}

// A game folder with an empty file for each archive, read through from the real ones while this lives.
class GameView {
public:
    GameView(const GameBuild& build, const std::set<std::string>& names) : root_(Scratch().path() / "views" / build.folder) {
        fs::create_directories(root_);
        for (const std::string& name : names) {
            std::string why, from;
            if (OpenArchive open = OfficialArchive(build, name, why, from)) {
                fixture::Write(root_ / name, "");
                archives_[name] = std::move(open);
                sources_.insert(from);
            } else {
                missing_ += (missing_.empty() ? "" : "; ") + why;
            }
        }
        UseArchivesForTests([this](const fs::path& file) -> std::unique_ptr<std::istream> {
            const auto held = file.parent_path() == root_ ? archives_.find(Utf8(file.filename())) : archives_.end();
            return held == archives_.end() ? nullptr : held->second();
        });
    }
    ~GameView() { UseArchivesForTests({}); }
    GameView(const GameView&) = delete;
    GameView& operator=(const GameView&) = delete;

    const fs::path& root() const { return root_; }
    const std::string& missing() const { return missing_; }
    std::string Sources() const {
        std::string all;
        for (const std::string& source : sources_) all += (all.empty() ? "" : ", ") + source;
        return all;
    }

private:
    fs::path root_;
    std::map<std::string, OpenArchive> archives_;
    std::set<std::string> sources_;
    std::string missing_;
};

std::set<std::string> ArchivesOfFeatures(const GameBuild& build) {
    std::set<std::string> names(build.prompt_archives.begin(), build.prompt_archives.end());
    for (const TextLanguage& language : build.text_languages) names.emplace(language.archive);
    names.insert(build.voice_archive);
    if (*build.english_voice_archive) names.insert(build.english_voice_archive);
    return names;
}

// Every build's own archives: the Xbox icons fit each of them, and the voices and languages are the ones its profile tells.
void PromptsAndVoicesOfEveryBuild() {
    size_t whole = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const fixture::About about(build.label);
        const GameView game(build, ArchivesOfFeatures(build));
        if (!game.missing().empty()) {
            Skip("prompt fit, voice banks and languages of " + game.missing());
            continue;
        }
        const int failures_before = fixture::failures;
        const std::span<const uint8_t> xbox = XboxPromptsPatch(build);
        const std::optional<BlockPatch> patch = ParseBlockPatch(xbox);
        REQUIRE(patch.has_value());
        std::string why;
        std::vector<std::string> lines;
        CHECK(PromptPatchFits(game.root(), build, *patch, &why, &lines) && why.empty() && lines.empty());
        CHECK(InstalledPromptState(game.root(), build, xbox) == PromptState::kPlayStation);

        CHECK(VoiceBankPresent(game.root(), JapaneseVoicesOf(build)));
        CHECK(VoiceBankPresent(game.root(), EnglishVoicesOf(build)) == build.english_voices);
        CHECK(EnglishVoicesAvailable(game.root(), &build) == build.english_voices);
        const LanguageSupport support = LanguagesOf(game.root(), &build);
        CHECK(support.english_voices == build.english_voices && support.text.size() == build.text_languages.size());
        GameBuild without_english = build; // counterproof: the executable decides too, not the archive alone
        without_english.english_voices = false;
        CHECK(!EnglishVoicesAvailable(game.root(), &without_english));

        // Counterproof: one entry of the last archive is another file, and the refusal names this build and archive.
        BlockPatch wrong = *patch;
        const char* const last[] = {build.prompt_archives.back()};
        GameBuild one = build;
        one.prompt_archives = last;
        const auto changed = std::ranges::find(wrong.targets, std::string(last[0]), &BlockPatchTarget::archive);
        REQUIRE(changed != wrong.targets.end());
        const std::string name = changed->name;
        for (BlockPatchTarget& target : wrong.targets) {
            if (target.archive == last[0] && target.name == name) target.crc_before ^= 1, target.crc_after ^= 1;
        }
        CHECK(!PromptPatchFits(game.root(), one, wrong, &why, &lines));
        CHECK(!lines.empty() && lines[0].starts_with(std::string("Controller prompts unsupported asset: build ") + build.label + ", archive " + last[0] + ", entry " + name));
        whole += fixture::failures == failures_before;
        std::printf("note: %s: %zu prompt archives, %s voices, read from %s\n", build.label, build.prompt_archives.size(),
                    build.english_voices ? "Japanese and English" : "Japanese", game.Sources().c_str());
    }
    std::printf("note: prompts, voices and languages: %zu of %zu builds\n", whole, SupportedBuilds().size());
}

enum class Installed { kNone, kWhole, kPart, kBroken };
struct Installation {
    Installed state = Installed::kNone;
    std::string absent; // the archives that are missing or empty
};
// A folder is a whole game only with every archive its version reads. One whose marker says so without having them is broken;
// without that marker it is a part, like the files of an update alone.
Installation InstallationAt(const fs::path& app0, const GameBuild& build) {
    std::error_code ec;
    if (app0.empty() || !fs::is_directory(app0, ec)) return {};
    Installation found{Installed::kWhole, {}};
    for (const std::string& name : ArchivesOfFeatures(build)) {
        const uint64_t size = fs::is_regular_file(app0 / name, ec) ? fs::file_size(app0 / name, ec) : 0;
        if (!size || ec) found.absent += (found.absent.empty() ? "" : ", ") + name;
    }
    if (!found.absent.empty()) found.state = PreparationScope(app0) == "full" ? Installed::kBroken : Installed::kPart;
    return found;
}

// What of a game's icons and voices is not as its profile tells; empty when all of it is.
std::string ProfileProblems(const fs::path& app0, const GameBuild& build) {
    std::string problems, why;
    const auto want = [&](bool holds, const std::string& what) { problems += holds ? "" : (problems.empty() ? "" : "; ") + what; };
    const std::optional<BlockPatch> patch = ParseBlockPatch(XboxPromptsPatch(build));
    want(patch && PromptPatchFits(app0, build, *patch, &why) && why.empty(), "the Xbox icons do not fit: " + why);
    want(VoiceBankPresent(app0, JapaneseVoicesOf(build)), "no Japanese voices");
    want(VoiceBankPresent(app0, EnglishVoicesOf(build)) == build.english_voices && EnglishVoicesAvailable(app0, &build) == build.english_voices,
         build.english_voices ? "no English voices" : "English voices that this version has not");
    return problems;
}

void Proved(const GameBuild& build, std::string& all) {
    all += (all.empty() ? "" : ", ") + BuildKey(build);
    std::printf("coverage: Xbox icons and voices in the game's archives | %s\n", BuildKey(build).c_str());
}

// Every build as it is here: a whole game in its folder, anything less with the archives its packages have.
void InstalledGames() {
    size_t in_place = 0, with_packages = 0;
    std::string proved;
    for (const GameBuild& build : SupportedBuilds()) {
        const fs::path app0 = lab::RealGame(build);
        const Installation installation = InstallationAt(app0, build);
        const std::string folder = Utf8(app0.filename());
        if (installation.state == Installed::kBroken) {
            const fixture::About about(std::string(build.label) + ": " + folder + " is told as a whole game, without " + installation.absent);
            CHECK(installation.absent.empty());
            continue;
        }
        if (installation.state == Installed::kWhole) {
            const std::string problems = ProfileProblems(app0, build);
            const fixture::About about(std::string(build.label) + " in " + folder + ": " + problems);
            CHECK(problems.empty());
            const PromptState state = InstalledPromptState(app0, build, XboxPromptsPatch(build));
            std::printf("note: the installed %s shows %s icons\n", build.label, state == PromptState::kPlayStation ? "PlayStation" : state == PromptState::kXbox ? "Xbox" : "another patch's");
            in_place += problems.empty();
            if (problems.empty()) Proved(build, proved);
            continue;
        }
        if (installation.state == Installed::kPart) {
            std::printf("note: %s: %s is no whole game, without %s\n", build.label, folder.c_str(), installation.absent.c_str());
        }
        const GameView game(build, ArchivesOfFeatures(build));
        if (!game.missing().empty()) {
            Skip("icons and voices of " + game.missing());
            continue;
        }
        const std::string problems = ProfileProblems(game.root(), build);
        const fixture::About about(std::string(build.label) + " from " + game.Sources() + ": " + problems);
        CHECK(problems.empty());
        with_packages += problems.empty();
        if (problems.empty()) Proved(build, proved);
    }
    std::printf("note: Icons and voices %zu/%zu: %s\n", in_place + with_packages, SupportedBuilds().size(), proved.empty() ? "none" : proved.c_str());
    std::printf("note: %zu whole games in place, %zu versions with the archives of their packages\n", in_place, with_packages);
}

// Counterproof: what is taken for a whole game, and that the checks see the archives a part of one lacks.
void PartsOfGames() {
    const GameBuild& build = Build("1.02");
    const fs::path root = Scratch().path() / "installed";
    const std::set<std::string> names = ArchivesOfFeatures(build);
    const std::string english = build.english_voice_archive;
    REQUIRE(build.english_voices && names.contains(english));
    const auto made = [&](const char* folder, const char* marker, const std::set<std::string>& absent, const std::string& empty = {}) {
        const fs::path app0 = root / folder;
        fs::create_directories(app0);
        fixture::Write(app0 / "eboot.bin", "a program");
        if (*marker) fixture::Write(app0 / kPreparedMarker, std::string("{\"scope\": \"") + marker + "\"}");
        for (const std::string& name : names) {
            if (!absent.contains(name)) fixture::Write(app0 / name, name == empty ? "" : "an archive");
        }
        return InstallationAt(app0, build);
    };
    CHECK(InstallationAt({}, build).state == Installed::kNone && InstallationAt(root / "nowhere", build).state == Installed::kNone);
    CHECK(made("whole", "full", {}).state == Installed::kWhole && made("whole-unmarked", "", {}).state == Installed::kWhole);
    const Installation update = made("update-alone", "", names); // a folder with the program and no archive
    CHECK(update.state == Installed::kPart && update.absent.find(english) != std::string::npos);
    CHECK(made("core", "core", names).state == Installed::kPart);
    const Installation lost = made("lost", "full", {english}), empty = made("empty", "full", {}, english);
    CHECK(lost.state == Installed::kBroken && lost.absent == english);
    CHECK(empty.state == Installed::kBroken && empty.absent == english);
    const std::string problems = ProfileProblems(root / "update-alone", build);
    CHECK(problems.find("the Xbox icons do not fit") != std::string::npos && problems.find("no Japanese voices") != std::string::npos &&
          problems.find("no English voices") != std::string::npos);
}

// ------------------------------------------------------------------------------ writing ---

// The archive with its own header and table of contents and, of its files, only those the patch changes, as they are stored.
bool WriteCompact(const GameBuild& build, const std::string& name, const BlockPatch& patch, const fs::path& folder, std::string& why) {
    std::string from;
    const OpenArchive open = OfficialArchive(build, name, why, from);
    if (!open) return false;
    const std::unique_ptr<std::istream> in = open();
    CpkArchive whole;
    REQUIRE(whole.OpenStream(*in));
    const auto read = [&](uint64_t offset, uint64_t size) {
        std::string bytes(size_t(size), '\0');
        in->clear();
        in->seekg(std::streamoff(offset));
        in->read(bytes.data(), std::streamsize(size));
        fixture::Require(uint64_t(in->gcount()) == size, __LINE__, "the archive is whole");
        return bytes;
    };
    uint64_t tables = whole.toc_offset() + 16 + whole.StoredToc().size();
    tables = (tables + whole.align() - 1) / whole.align() * whole.align();
    std::vector<EntryReplacement> entries;
    std::vector<std::string> stored;
    for (const BlockPatchTarget& target : PatchForArchive(patch, PathFromUtf8(name)).targets) {
        if (std::ranges::any_of(entries, [&](const EntryReplacement& entry) { return entry.path == target.name; })) continue;
        const CpkEntry* const entry = whole.Find(target.name);
        REQUIRE(entry && entry->offset >= tables);
        entries.push_back({target.name, entry->size});
        stored.push_back(read(entry->offset, entry->size));
    }
    std::string bytes = read(0, tables);
    std::istringstream head(bytes);
    CpkArchive cut;
    REQUIRE(cut.OpenStream(head) && cut.length() == tables);
    const std::optional<ArchivePlacement> placed = PlaceEntries(cut, entries);
    REQUIRE(placed.has_value());
    bytes.resize(size_t(placed->length));
    for (const auto& [at, table] : placed->tables) std::ranges::copy(table, bytes.begin() + std::ptrdiff_t(at));
    for (size_t i = 0; i < stored.size(); ++i) bytes.replace(size_t(placed->offsets[i]), stored[i].size(), stored[i]);
    fixture::Write(folder / PathFromUtf8(name), bytes);
    return true;
}

bool AllOriginal(const fs::path& archive, const BlockPatch& patch) {
    const std::vector<EntryReport> reports = InspectArchive(archive, patch);
    return !reports.empty() && std::all_of(reports.begin(), reports.end(),
                                           [](const EntryReport& r) { return r.state == EntryState::kOriginal; });
}

void Put(std::vector<uint8_t>& out, uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out.push_back(uint8_t(value >> (8 * i)));
    }
}

// A DCPX3 file of the patch, headed like `like`; the test edits targets and hands the result to SetPromptStyle.
std::vector<uint8_t> Serialize(const BlockPatch& patch, std::span<const uint8_t> like) {
    std::vector<uint8_t> out(like.begin(), like.begin() + 8);
    Put(out, patch.targets.size(), 4);
    for (const BlockPatchTarget& target : patch.targets) {
        for (const std::string& text : {target.archive, target.name}) {
            Put(out, text.size(), 2);
            out.insert(out.end(), text.begin(), text.end());
        }
        Put(out, target.size, 4);
        Put(out, target.crc_before, 4);
        Put(out, target.crc_after, 4);
        Put(out, target.runs.size(), 4);
        for (const BlockRun& run : target.runs) {
            Put(out, run.offset, 4);
            out.insert(out.end(), run.data.begin(), run.data.end());
        }
    }
    return out;
}

// The first manual page of the archive in `wrong` that differs from `patch`: the one entry a test made unsupported.
const BlockPatchTarget* TamperedTarget(const BlockPatch& patch, const BlockPatch& wrong, std::string_view archive) {
    for (size_t i = 0; i < wrong.targets.size() && i < patch.targets.size(); ++i) {
        if (wrong.targets[i].archive == archive && wrong.targets[i].crc_before != patch.targets[i].crc_before) {
            return &wrong.targets[i];
        }
    }
    return nullptr;
}

std::string Hex8(uint32_t value) {
    char text[9];
    std::snprintf(text, sizeof(text), "%08x", value);
    return text;
}

bool AnyContains(const std::vector<std::string>& lines, std::string_view text) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& line) { return line.find(text) != std::string::npos; });
}

// An entry that is not the file the patch was made for is named by build, archive and entry with its size and CRC32, and
// the check says why no target takes it. Nothing is written, and the build's other archives stay original.
void TestMismatchReport(const fs::path& app0, const GameBuild& build, const BlockPatch& patch, const fs::path& archive,
                        const BlockPatch& wrong) {
    const std::string file = Utf8(archive.filename());
    const BlockPatchTarget* tampered = TamperedTarget(patch, wrong, file);
    CHECK(tampered != nullptr);
    if (!tampered) {
        return;
    }
    CpkArchive reader;
    CHECK(reader.Open(archive));
    const CpkEntry* entry = reader.Find(tampered->name);
    const std::vector<uint8_t> bytes = entry ? reader.Read(*entry) : std::vector<uint8_t>();
    const std::string identity = std::string("Controller prompts unsupported asset: build ") + build.label + ", archive " + file +
                                 ", entry " + tampered->name + ", size " + std::to_string(bytes.size()) + ", CRC32 " +
                                 Hex8(Crc32(bytes));
    std::string why;
    std::vector<std::string> lines;
    CHECK(!PromptPatchFits(app0, build, wrong, &why, &lines));
    CHECK(why == tampered->name + " in " + file + " is not the file the patch was made for");
    CHECK(lines.size() == 2 && !lines.empty() && lines[0] == identity);
    CHECK(AnyContains(lines, "source check: found size " + std::to_string(bytes.size()) + ", CRC32 " + Hex8(Crc32(bytes))));
    CHECK(AnyContains(lines, "same size, no replacement block present: not the file the patch was made for"));
    CHECK(AnyContains(lines, "patch copies: size " + std::to_string(tampered->size) + ", original CRC32 " +
                                 Hex8(tampered->crc_before) + ", patched CRC32 " + Hex8(tampered->crc_after)));

    // The same entry through SetPromptStyle: refused, every archive of the build untouched, the original icons stay.
    const std::vector<uint8_t> edited = Serialize(wrong, XboxPromptsPatch(build));
    const PromptsResult result = SetPromptStyle(app0, build, PromptStyle::kXbox, edited);
    std::error_code ec;
    CHECK(!result.ok && !result.cancelled && result.rolled_back == 0 && !result.rollback_incomplete);
    CHECK(result.detail.find("do not fit " + std::string(build.label)) != std::string::npos);
    CHECK(result.unsupported == lines);
    CHECK(!fs::exists(UndoPath(archive), ec) && InstalledPromptState(app0, build, edited) == PromptState::kPlayStation);

    // Entries that are not the file are told apart from a missing entry, a missing archive and a partial patch.
    BlockPatch absent = wrong;
    for (BlockPatchTarget& target : absent.targets) {
        if (&target - absent.targets.data() == tampered - wrong.targets.data()) {
            target.name = "Manual/Manual99.ftx";
        }
    }
    std::vector<std::string> absent_lines;
    CHECK(!PromptPatchFits(app0, build, absent, nullptr, &absent_lines));
    CHECK(AnyContains(absent_lines, "Controller prompts missing asset: build " + std::string(build.label) + ", archive " + file +
                                        ", entry Manual/Manual99.ftx: not in the archive"));

    static const char* const kMissingArchive[] = {"ROBO_FR.CPK", "ROBO_XX.CPK"};
    GameBuild incomplete = build;
    incomplete.prompt_archives = kMissingArchive;
    const PromptsResult gone = SetPromptStyle(app0, incomplete, PromptStyle::kXbox, XboxPromptsPatch(build));
    CHECK(!gone.ok && gone.unsupported.size() == 1);
    CHECK(AnyContains(gone.unsupported, "Controller prompts missing archive: build " + std::string(build.label) + ", archive ROBO_XX.CPK"));
    CHECK(!fs::exists(UndoPath(archive), ec));

    const std::span<const uint8_t> shipped = XboxPromptsPatch(build);
    CHECK(Serialize(patch, shipped) == std::vector<uint8_t>(shipped.begin(), shipped.end()));
}

// Some entries carry the patch and no undo record names them: a partial patch, never added to. A file holding all of the
// patch's replacement blocks without being its result is a damaged patch.
void TestPartialPatchReport(const fs::path& app0, const GameBuild& build, const BlockPatch& patch, const fs::path& archive,
                            const std::string& original_bytes, const fs::path& scratch) {
    const std::string file = Utf8(archive.filename());
    BlockPatch half;
    for (const BlockPatchTarget& target : PatchForArchive(patch, archive).targets) {
        if (half.targets.size() < 2 || target.name == "GUI/Interface.ftx") {
            half.targets.push_back(target);
        }
    }
    std::error_code ec;
    CHECK(half.targets.size() < PatchForArchive(patch, archive).targets.size() && ApplyBlockPatch(archive, half).ok);
    const fs::path saved = scratch / "partial.undo";
    fs::copy_file(UndoPath(archive), saved, fs::copy_options::overwrite_existing, ec);
    fs::remove(UndoPath(archive), ec);
    std::string why;
    std::vector<std::string> lines;
    CHECK(!PromptPatchFits(app0, build, patch, &why, &lines));
    CHECK(why == file + " holds part of the patch without an undo record");
    CHECK(AnyContains(lines, "Controller prompts partial patch: build " + std::string(build.label) + ", archive " + file + ": "));
    CHECK(AnyContains(lines, " entries already carry the patch and no undo record names them"));
    CHECK(!AnyContains(lines, "unsupported asset"));

    // A patch whose result differs from what the archive holds: its blocks are in the file, the file is not the result.
    BlockPatch damaged = half;
    damaged.targets.front().crc_before ^= 1;
    damaged.targets.front().crc_after ^= 1;
    bool found = false;
    for (const EntryReport& report : InspectArchive(archive, damaged)) {
        if (report.name == damaged.targets.front().name) {
            found = true;
            CHECK(report.state == EntryState::kUnknown && report.damaged_patch);
            CHECK(report.analysis.find("all ") != std::string::npos && report.analysis.find("damaged patch") != std::string::npos);
        }
    }
    CHECK(found);

    fs::copy_file(saved, UndoPath(archive), fs::copy_options::overwrite_existing, ec);
    CHECK(RevertBlockPatch(archive).ok && Read(archive) == original_bytes);
}

// Real entries of USA 1.00 in archives of its own tables: the patch applied, switched and reverted on them.
void RealArchives() {
    const fs::path scratch = Scratch().path();
    const GameBuild one = BuildWith(kOneArchive), two = BuildWith(kTwoArchives);
    const std::span<const uint8_t> xbox = XboxPromptsPatch(one);
    const std::optional<BlockPatch> patch = ParseBlockPatch(xbox);
    REQUIRE(patch.has_value());
    const fs::path a = scratch / "a";
    for (const char* const name : kTwoArchives) {
        if (std::string why; !WriteCompact(Build("1.00"), name, *patch, a, why)) return Skip("switching, refusals, rollback and shared links of the icons on real files: " + why);
    }
    const fs::path fr = a / "ROBO_FR.CPK", ge = a / "ROBO_GE.CPK";
    REQUIRE(AllOriginal(fr, *patch) && AllOriginal(ge, *patch));
    const std::string original_fr = Read(fr), original_ge = Read(ge);
    std::error_code ec;

    CHECK(XboxPromptsAvailable(a, two, xbox));
    CHECK(InstalledPromptState(a, two, xbox) == PromptState::kPlayStation);
    for (int round = 0; round < 3; ++round) {
        CHECK(SetPromptStyle(a, two, PromptStyle::kXbox, xbox).ok);
        CHECK(InstalledPromptState(a, two, xbox) == PromptState::kXbox);
        CHECK(InstalledPromptStyle(a, two, xbox) == PromptStyle::kXbox);
        CHECK(SetPromptStyle(a, two, PromptStyle::kXbox, xbox).ok);
        CHECK(!AllOriginal(fr, *patch) && ArchiveHolds(fr, *patch) && ArchiveHolds(ge, *patch));
        CHECK(SetPromptStyle(a, two, PromptStyle::kPlayStation, xbox).ok);
        CHECK(InstalledPromptState(a, two, xbox) == PromptState::kPlayStation);
        CHECK(Read(fr) == original_fr && Read(ge) == original_ge);
        CHECK(!fs::exists(UndoPath(fr), ec) && !fs::exists(UndoPath(ge), ec));
    }

    // An entry that is not the file the patch was made for refuses the archive whole; so does a missing entry.
    BlockPatch wrong = *patch;
    for (BlockPatchTarget& target : wrong.targets) {
        if (target.archive == "ROBO_FR.CPK" && IsManualEntry(target.name)) {
            target.crc_before ^= 1;
            target.crc_after ^= 1;
            break;
        }
    }
    const PatchResult refused = ApplyBlockPatch(fr, wrong);
    CHECK(!refused.ok && refused.detail.find("refused") != std::string::npos);
    CHECK(Read(fr) == original_fr && !fs::exists(UndoPath(fr), ec));
    BlockPatch missing = *patch;
    for (BlockPatchTarget& target : missing.targets) {
        if (target.archive == "ROBO_FR.CPK" && IsManualEntry(target.name)) {
            target.name = "Manual/Manual99.ftx";
            break;
        }
    }
    const PatchResult not_there = ApplyBlockPatch(fr, missing);
    CHECK(!not_there.ok && not_there.detail.find("missing") != std::string::npos);
    CHECK(Read(fr) == original_fr && !fs::exists(UndoPath(fr), ec));
    CHECK(refused.detail.find("size ") != std::string::npos && refused.detail.find("CRC32 ") != std::string::npos);

    // The refusal names the build, archive and entry with the file's size and CRC32, and says why no target takes it.
    TestMismatchReport(a, one, *patch, fr, wrong);
    TestPartialPatchReport(a, one, *patch, fr, original_fr, scratch);

    // A patch of another kind already in the archive is detected, replaced on request, and taken back byte for byte.
    BlockPatch earlier = *patch;
    {
        CpkArchive archive;
        CHECK(archive.Open(fr));
        for (BlockPatchTarget& target : earlier.targets) {
            if (target.archive == "ROBO_FR.CPK" && target.name == "GUI/Interface.ftx") {
                std::vector<uint8_t> data = archive.Read(*archive.Find(target.name));
                for (const BlockRun& run : target.runs) {
                    std::copy(run.data.begin(), run.data.end(), data.begin() + run.offset);
                }
                data[target.runs.front().offset] ^= 0x55;
                target.runs.front().data[0] ^= 0x55;
                target.crc_after = Crc32(data);
            }
        }
        earlier.targets.erase(std::remove_if(earlier.targets.begin(), earlier.targets.end(),
                                             [](const BlockPatchTarget& t) {
                                                 return t.archive != "ROBO_FR.CPK" || t.name != "GUI/Interface.ftx";
                                             }),
                              earlier.targets.end());
    }
    CHECK(ApplyBlockPatch(fr, earlier).ok);
    CHECK(ArchiveState(fr) == ArchivePatchState::kPatched);
    CHECK(InstalledPromptState(a, one, xbox) == PromptState::kOther);
    CHECK(InstalledPromptStyle(a, one, xbox) == PromptStyle::kPlayStation);
    CHECK(XboxPromptsAvailable(a, one, xbox));
    CHECK(SetPromptStyle(a, one, PromptStyle::kXbox, xbox).ok);
    CHECK(InstalledPromptState(a, one, xbox) == PromptState::kXbox);
    CHECK(SetPromptStyle(a, one, PromptStyle::kPlayStation, xbox).ok);
    CHECK(Read(fr) == original_fr);

    // The second archive cannot be written: the first one is put back and nothing is reported as done.
    PromptsResult failed;
    REQUIRE(WhileReadOnly(ge, [&] { failed = SetPromptStyle(a, two, PromptStyle::kXbox, xbox); }));
    CHECK(!failed.ok);
    CHECK(Read(fr) == original_fr && Read(ge) == original_ge);
    CHECK(!fs::exists(UndoPath(fr), ec) && !fs::exists(UndoPath(ge), ec));
    CHECK(InstalledPromptState(a, two, xbox) == PromptState::kPlayStation);
    CHECK(failed.rolled_back == 2 && !failed.rollback_incomplete && failed.unsupported.empty());
    CHECK(failed.detail.find("rollback: 2 of 2 archives read back as original") != std::string::npos);
    CHECK(SetPromptStyle(a, two, PromptStyle::kPlayStation, xbox).ok && Read(fr) == original_fr);

    // The first archive's undo record is damaged before the second one fails: the rollback cannot take it back, and says so.
    {
        std::string real_undo;
        PatchHooks damage;
        damage.phase = [&](const char* text) {
            if (std::string_view(text) == "Patching ROBO_GE.CPK...") {
                real_undo = Read(UndoPath(fr));
                std::ofstream(UndoPath(fr), std::ios::binary | std::ios::trunc) << "damaged";
            }
        };
        PromptsResult stuck;
        REQUIRE(WhileReadOnly(ge, [&] { stuck = SetPromptStyle(a, two, PromptStyle::kXbox, xbox, damage); }));
        CHECK(!stuck.ok && stuck.rollback_incomplete && stuck.rolled_back == 1);
        CHECK(stuck.detail.find("not restored: ROBO_FR.CPK") != std::string::npos);
        CHECK(Read(ge) == original_ge && !fs::exists(UndoPath(ge), ec));
        CHECK(InstalledPromptState(a, two, xbox) != PromptState::kXbox);
        CHECK(!real_undo.empty());
        std::ofstream(UndoPath(fr), std::ios::binary | std::ios::trunc) << real_undo;
        CHECK(RevertBlockPatch(fr).ok && Read(fr) == original_fr && !fs::exists(UndoPath(fr), ec));
    }

    // A hard-linked archive of another installed build is patched in place, with no copy, and reverted the same way.
    const fs::path b = scratch / "b", c = scratch / "c";
    fs::create_directories(b);
    fs::create_directories(c);
    fs::create_hard_link(fr, b / "ROBO_FR.CPK", ec);
    const bool linked = !ec;
    if (linked) {
        CHECK(SetPromptStyle(a, one, PromptStyle::kXbox, xbox, {}, {b}).ok);
        CHECK(fs::equivalent(fr, b / "ROBO_FR.CPK", ec));
        CHECK(InstalledPromptState(b, one, xbox) == PromptState::kXbox);
        CHECK(SetPromptStyle(b, one, PromptStyle::kPlayStation, xbox, {}, {a}).ok);
        CHECK(Read(fr) == original_fr && Read(b / "ROBO_FR.CPK") == original_fr);
        CHECK(fs::equivalent(fr, b / "ROBO_FR.CPK", ec));
        CHECK(!fs::exists(UndoPath(fr), ec) && !fs::exists(UndoPath(b / "ROBO_FR.CPK"), ec));

        // A link nobody told about: the archive is copied first and the other folders keep the original.
        fs::create_hard_link(fr, c / "ROBO_FR.CPK", ec);
        CHECK(SetPromptStyle(a, one, PromptStyle::kXbox, xbox, {}, {b}).ok);
        CHECK(!fs::equivalent(fr, b / "ROBO_FR.CPK", ec) && !fs::equivalent(fr, c / "ROBO_FR.CPK", ec));
        CHECK(Read(b / "ROBO_FR.CPK") == original_fr && Read(c / "ROBO_FR.CPK") == original_fr);
        CHECK(InstalledPromptState(b, one, xbox) == PromptState::kPlayStation);
        CHECK(SetPromptStyle(a, one, PromptStyle::kPlayStation, xbox).ok);
        CHECK(Read(fr) == original_fr);
    } else {
        Skip("one archive shared by two installed builds: no hard links in the temporary folder");
    }
}

// Each edition's own patch on its own files: one archive of the base and one of the update, switched and taken back.
void SwitchedInEveryEdition() {
    std::set<std::string_view> done;
    for (const GameBuild& build : SupportedBuilds()) {
        if (!done.insert(build.prompt_patch).second) continue; // the builds that share a patch share these archives
        const fixture::About about(build.label);
        const std::span<const uint8_t> xbox = XboxPromptsPatch(build);
        const std::optional<BlockPatch> patch = ParseBlockPatch(xbox);
        REQUIRE(patch.has_value());
        std::vector<const char*> names{build.prompt_archives.front()};
        if (build.prompt_archives.size() > 1) names.push_back(build.prompt_archives.back());
        const fs::path folder = Scratch().path() / "editions" / build.folder;
        std::string why;
        if (!std::ranges::all_of(names, [&](const char* name) { return WriteCompact(build, name, *patch, folder, why); })) {
            Skip("switching the icons on the files of " + why);
            continue;
        }
        GameBuild own = build;
        own.prompt_archives = names;
        const auto contents = [&] {
            std::vector<std::string> all;
            for (const char* const name : names) all.push_back(fixture::Sha256(Read(folder / name)));
            return all;
        };
        const std::vector<std::string> before = contents();
        CHECK(InstalledPromptState(folder, own, xbox) == PromptState::kPlayStation);
        const PromptsResult on = SetPromptStyle(folder, own, PromptStyle::kXbox, xbox);
        CHECK(on.ok && on.unsupported.empty() && InstalledPromptState(folder, own, xbox) == PromptState::kXbox);
        CHECK(contents() != before);
        CHECK(SetPromptStyle(folder, own, PromptStyle::kPlayStation, xbox).ok && contents() == before);
        std::error_code ec;
        for (const char* const name : names) CHECK(!fs::exists(UndoPath(folder / name), ec));
        CHECK(fixture::Remove(folder));
    }
    CHECK(done.size() == 7);
}

LanguageSupport Support(bool english_voices) {
    LanguageSupport support;
    support.text.assign(Build("1.00").text_languages.begin(), Build("1.00").text_languages.end());
    support.english_voices = english_voices;
    return support;
}

std::string ReadSource(const char* relative) {
    return Read(fs::path(TSR_SOURCE_DIR) / relative);
}

void TestLanguageModel() {
    const fs::path scratch = Scratch().path();
    // Synthetic: an empty folder offers the build's text languages and no English voices.
    const fs::path empty = scratch / "no-game";
    for (const char* version : {"1.00", "1.01", "1.02"}) {
        const LanguageSupport support = LanguagesOf(empty, &Build(version));
        CHECK(support.text.size() == 5 && support.text.front().key == "english");
        CHECK(!support.english_voices);
    }
    CHECK(!Build("1.00").english_voices && Build("1.01").english_voices && Build("1.02").english_voices);
    LanguageSupport english_only_text = Support(true);
    english_only_text.text.resize(1);
    CHECK(EffectiveTextLanguage(english_only_text, "german").key == "english");
    CHECK(EffectiveTextLanguage(Support(true), "german").ps4_id == 4);
    CHECK(EffectiveTextLanguage(Support(false), "spanish").ps4_id == 3);

    // Japan shows Japanese only; Asia Traditional (its default) or Simplified Chinese. A Western preference falls back.
    for (const GameBuild& build : SupportedBuilds()) {
        const LanguageSupport support = LanguagesOf(empty, &build);
        const std::string_view title = build.title_id;
        if (title == "CUSA10602") {
            CHECK(support.text.size() == 1 && support.text.front().key == "japanese");
            CHECK(EffectiveTextLanguage(support, "english").ps4_id == 0);
        } else if (title == "CUSA18093") {
            CHECK(support.text.size() == 2 && support.text.front().key == "tchinese");
            CHECK(EffectiveTextLanguage(support, "english").ps4_id == 10);
            CHECK(EffectiveTextLanguage(support, "schinese").ps4_id == 11);
        } else {
            CHECK(support.text.size() == 5 && support.text.front().key == "english");
            CHECK(EffectiveTextLanguage(support, "japanese").ps4_id == 1);
        }
        CHECK(!support.english_voices);
    }
}

// The loader and the build no longer carry a voice override: the game's own Audio Language option decides.
void TestNoVoiceOverride() {
    const fs::path root = fs::path(TSR_SOURCE_DIR);
    std::error_code ec;
    CHECK(!fs::exists(root / "src" / "voice_language.c", ec) && !fs::exists(root / "src" / "voice_language.h", ec));
    const std::string loader = ReadSource("src/loader.c");
    CHECK(!loader.empty());
    CHECK(loader.find("voice_language") == std::string::npos && loader.find("tsr_voice") == std::string::npos);
    CHECK(ReadSource("CMakeLists.txt").find("voice_language") == std::string::npos);
    CHECK(ReadSource("launcher/tsr_launcher.h").find("voice") == std::string::npos);
    CHECK(ReadSource("launcher/settings.cpp").find("kVoiceLanguageKey") == std::string::npos);
    for (const ManagedSetting& setting : ManagedSettings()) {
        CHECK(setting.key.find("voice") == std::string_view::npos);
    }
}

void TestSettings() {
    const fs::path scratch = Scratch().path();
    CHECK(IsValidSetting(kSkipIntroKey, "1") && !IsValidSetting(kSkipIntroKey, "yes"));
    CHECK(IsValidSetting(kControllerIconsKey, "xbox") && !IsValidSetting(kControllerIconsKey, "nintendo"));

    // An older file with a voice_language line keeps it untouched and nothing reads it.
    const fs::path file = scratch / "features.ini";
    {
        std::ofstream out(file);
        out << "voice_language = english\nskip_intro = 1\ntext_language = german\n";
    }
    {
        LauncherSettings settings(file);
        CHECK(settings.Get("voice_language").empty());
        CHECK(settings.GetBool(kSkipIntroKey, false));
        CHECK(settings.Get(kTextLanguageKey) == "german");
        settings.Set(kTextLanguageKey, "spanish");
        CHECK(settings.SaveNow({{kControllerIconsKey, "xbox"}}));
        CHECK(settings.Save());
    }
    CHECK(Read(file).find("voice_language = english") != std::string::npos);
    LauncherSettings reloaded(file);
    CHECK(reloaded.Get(kTextLanguageKey) == "spanish");
    CHECK(reloaded.GetBool(kSkipIntroKey, false));
    CHECK(reloaded.Get(kControllerIconsKey) == "xbox");
    reloaded.ResetToDefaults();
    CHECK(!reloaded.GetBool(kSkipIntroKey, true));
    CHECK(reloaded.Get(kControllerIconsKey) == "xbox");
    CHECK(Read(file).find("voice_language = english") != std::string::npos);

    const fs::path absent = scratch / "absent.ini";
    CHECK(tsr_skip_intro(absent.string().c_str()) == 0);
    CHECK(tsr_skip_intro(file.string().c_str()) == 1);

    reloaded.Set(kTextLanguageKey, "french");
    const std::string base = SettingsSummary(reloaded, &Build("1.00"), Support(false), nullptr);
    CHECK(base.find("Text Language French") != std::string::npos);
    CHECK(base.find("Voice Language Japanese") != std::string::npos);
    CHECK(base.find("Skip intro off") != std::string::npos);
    const std::string update = SettingsSummary(reloaded, &Build("1.01"), Support(true), nullptr);
    CHECK(update.find("Voice Language game settings") != std::string::npos);
    CHECK(update.find("Text Language French") != std::string::npos);
    LanguageSupport english_only = Support(true);
    english_only.text.resize(1);
    CHECK(SettingsSummary(reloaded, &Build("1.01"), english_only, nullptr).find("Text Language English (preferred french)") !=
          std::string::npos);
    reloaded.Set(kTextLanguageKey, "portuguese_brazil");
    CHECK(SettingsSummary(reloaded, &Build("1.01"), english_only, nullptr).find("Text Language Portuguese (Brazil) requested in place of English,") !=
          std::string::npos);
}

// A build in the profile table is supported: the Play page shows no per-build verification warning.
void TestBuildStatus() {
    for (const char* file : {"launcher/launcher.cpp", "launcher/game_profile.cpp", "launcher/game_profile.h"}) {
        const std::string source = ReadSource(file);
        CHECK(source.find("Early development") == std::string::npos);
        CHECK(source.find("Not yet verified to run") == std::string::npos);
        CHECK(source.find("support_note") == std::string::npos);
    }
}

constexpr fixture::Scenario kScenarios[] = {
    {1, "the Xbox patches in the program: archives, entries, blocks, damaged ones refused", TestEmbeddedPatches},
    {2, "the prompt archives, voices and languages each of the nine builds reads, with a changed file refused", PromptsAndVoicesOfEveryBuild},
    {3, "the icons and voices of every build as it is here: whole games in place, the others with their packages", InstalledGames},
    {10, "counterproof: a part of a game or a damaged one taken for a whole game", PartsOfGames},
    {4, "the icons switched three times on real files: refusals, an earlier patch, rollback, shared links", RealArchives},
    {5, "the icons switched and taken back on the files of every edition", SwitchedInEveryEdition},
    {6, "text languages and voices of every build", TestLanguageModel},
    {7, "no voice override", TestNoVoiceOverride},
    {8, "no build is told as unverified", TestBuildStatus},
    {9, "the settings", TestSettings},
};

} // namespace

int main(int argc, char** argv) {
    return fixture::RunAnnounced<kScenarios>("game features", argc, argv);
}
