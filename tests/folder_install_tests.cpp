// Issue 12: installing from an extracted game folder. The real installer runs on made-up games in temporary folders; the
// local game files, when there are any, are only read.
#include "install_fixture.h"
#include "icons_patch.h"
#include "real_files.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <optional>
#include <set>
#include <thread>

#include "build_diagnostics.h"
#include "controller_prompts.h"
#include "cpk_patch.h"
#include "install_source.h"

using namespace fixture;
using namespace tsr;

namespace {

constexpr PackageKind kAny = PackageKind::kAny, kBase = PackageKind::kBase, kUpdate = PackageKind::kUpdate;
using Status = InstallStatus;

const std::vector<std::string> kFolderPhases = {
    "Checking game folder...", "Checking game version...", "Preparing installation...", "Copying game files...",
    "Verifying game files...", "Preparing game...",        "Verifying game files...",   "Finishing installation...",
    "Installation complete"};

bool Has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

bool Says(const InstallResult& result, std::string_view part) {
    const InstallMessage message = DescribeInstall(result);
    return Has(message.title + "\n" + message.text, part);
}

std::string Joined(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) {
        text += line + "\n";
    }
    return text;
}

std::error_code Error(std::errc code) { return std::make_error_code(code); }

// Refused, cancelled or failed: the chosen folder, the installed games and the player's files are as they were.
InstallResult Unchanged(const Port& port, const fs::path& source, PackageKind kind, Status status, const InstallHooks& hooks = {}) {
    const Snapshot original = Take(source);
    const Files games = port.GameFiles();
    const InstallResult result = port.Install(source, kind, hooks);
    CHECK(Expect(result, status));
    CHECK(result.source == InstallSource::kFolder);
    CHECK(Take(source) == original);
    CHECK(port.GameFiles() == games);
    CHECK(port.UserFilesIntact());
    CHECK(port.Clean());
    return result;
}

void Install(const Port& port, const GameBuild& build, const Files& files) {
    InstallHooks hooks;
    hooks.replace_active = true;
    const fs::path source = port.Source("install of " + BuildKey(build), files);
    CHECK(Expect(port.Install(source, kBase, hooks), Status::kInstalled));
    CHECK(port.Holds(build, files));
    Remove(source);
}

// The same game with a file no check fingerprints, so that two installations can be told apart.
Files Marked(Files files, const std::string& mark) {
    files["sce_discmap.plt"] = "disc map " + mark;
    return files;
}

// The build installed last plays, by the time of its marker; some file systems only tell milliseconds apart.
void LetTimePass() { std::this_thread::sleep_for(std::chrono::milliseconds(20)); }

template <typename Done> bool WaitFor(const Done& done) {
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!done()) {
        if (std::chrono::steady_clock::now() > limit) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

// ----------------------------------------------------------------- identity ---

void AllBuilds() {
    CHECK(All().size() == 9);
    for (const GameBuild& build : All()) {
        const Files game = CompleteGame(build);
        const Port port;
        const InstallResult result = port.Install(port.Source("any name", game), kBase);
        CHECK(Expect(result, Status::kInstalled));
        CHECK(result.build == &build);
        CHECK(Has(result.recognition, build.label));
        CHECK(port.Holds(build, game));
        CHECK(port.Active() == BuildKey(build));
        CHECK(port.Clean());

        if (const GameBuild* base = BaseBuildOf(build, All())) {
            const Port updated;
            Install(updated, *base, CompleteGame(*base));
            const InstallResult update = updated.Install(updated.Source("any name", UpdateAlone(build)), kUpdate);
            CHECK(Expect(update, Status::kInstalled));
            CHECK(update.build == &build);
            CHECK(updated.Holds(build, game));
            CHECK(updated.Holds(*base, CompleteGame(*base)));
            CHECK(updated.Active() == BuildKey(build));
        }
    }
}

void EuropeanBase() {
    const GameBuild& europe = Build("CUSA19620-1.00");
    const Files game = CompleteGame(europe);
    CHECK(SfoString(game.at("sce_sys/param.sfo"), "VERSION") == "01.01");
    const Port port;
    // The folder's name is not looked at, not even when it names another region.
    const InstallResult result = port.Install(port.Source("CUSA19610", game), kBase);
    CHECK(Expect(result, Status::kInstalled));
    CHECK(result.build == &europe);
    CHECK(std::string(result.build->region) == "Europe");
    CHECK(port.Holds(europe, game));
    CHECK(port.Paths(europe).app0.filename() == "CUSA19620-1.00");
}

void EuropeanUpdate() {
    const GameBuild &europe = Build("CUSA19620-1.00"), &update = Build("CUSA19620-1.01");
    const GameBuild &real = RealBuild(update), &american = RealBuild(Build("CUSA19610-1.01"));
    CHECK(std::string_view(real.eboot_sha256) == american.eboot_sha256);
    CHECK(real.alternate_eboots.size() == 1);
    for (const char* alternate : real.alternate_eboots) {
        CHECK(IsBuildExecutable(real, alternate));
        CHECK(!IsBuildExecutable(american, alternate));
    }

    std::vector<std::string> executables{Executable(update)};
    for (const char* alternate : real.alternate_eboots) {
        executables.push_back(ExecutableFor(alternate));
    }
    for (const std::string& executable : executables) {
        const Files alone = Overlay(UpdateAlone(update), {{"eboot.bin", executable}});
        const Port port;
        Install(port, europe, CompleteGame(europe));
        CHECK(Expect(port.Install(port.Source("update", alone), kUpdate), Status::kInstalled));
        CHECK(port.Holds(update, Overlay(CompleteGame(europe), alone)));

        const Port whole;
        const Files complete = Overlay(CompleteGame(europe), alone);
        CHECK(Expect(whole.Install(whole.Source("complete", complete), kBase), Status::kInstalled));
        CHECK(whole.Holds(update, complete));
    }
}

void MetadataMissing() {
    const Port port;
    const Files game = CompleteGame(Build("CUSA19610-1.00"));
    const InstallResult result = Unchanged(port, port.Source("no metadata", Without(game, "sce_sys/param.sfo")), kBase, Status::kIncomplete);
    CHECK(result.file == "sce_sys/param.sfo");
    CHECK(Says(result, "sce_sys/param.sfo is missing"));

    Unchanged(port, port.Source("empty", {}), kBase, Status::kNotGameFolder);
    port.Source("collection/the game", game);
    Unchanged(port, port.temp() / "player" / "collection", kBase, Status::kNotGameFolder);
    CHECK(Expect(port.Install(port.temp() / "player" / "nowhere", kBase), Status::kNotGameFolder));
    CHECK(Expect(port.Install(port.temp() / "player" / "collection" / "the game" / "eboot.bin", kBase), Status::kNotGameFolder));
    CHECK(!Exists(port.roots().prepared));
}

void MetadataInvalid() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files game = CompleteGame(build);
    for (const std::string& damaged : {std::string("not a param.sfo at all, only text"), GameSfo(build).substr(0, 30), std::string(400, '\0')}) {
        const InstallResult result =
            Unchanged(port, port.Source("damaged", Overlay(game, {{"sce_sys/param.sfo", damaged}})), kBase, Status::kReadFailed);
        CHECK(result.file == "sce_sys/param.sfo");
        CHECK(Says(result, "sce_sys/param.sfo is damaged"));
    }
    const std::string other_content = Sfo({{"APP_VER", "01.00"}, {"CATEGORY", "gd"}, {"CONTENT_ID", "UP0177-CUSA19610_00-SOMETHINGELSE000"},
                                           {"TITLE_ID", "CUSA19610"}, {"VERSION", "01.00"}});
    const InstallResult result =
        Unchanged(port, port.Source("content", Overlay(game, {{"sce_sys/param.sfo", other_content}})), kBase, Status::kUnsupportedBuild);
    CHECK(Has(Joined(result.diagnostics), "SOMETHINGELSE000"));
}

void ExecutableMissing() {
    const Port port;
    for (const char* key : {"CUSA19610-1.00", "CUSA19610-1.02", "CUSA10602-1.04"}) {
        const InstallResult result =
            Unchanged(port, port.Source("no executable", Without(CompleteGame(Build(key)), "eboot.bin")), kAny, Status::kIncomplete);
        CHECK(result.file == "eboot.bin");
        CHECK(Says(result, "eboot.bin is missing"));
        Remove(port.temp() / "player");
    }
}

void ExecutableIncompatible() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const Files stale = Overlay(CompleteGame(update), {{"eboot.bin", Executable(base)}});
    const InstallResult result = Unchanged(port, port.Source("stale", stale), kBase, Status::kMixedFiles);
    CHECK(Says(result, "Files of different versions"));
    CHECK(Has(result.detail, "stale executable"));
    CHECK(Has(Joined(result.diagnostics), Sha256(Executable(base))));

    const Files early = Overlay(CompleteGame(base), {{"eboot.bin", Executable(update)}});
    Unchanged(port, port.Source("early", early), kBase, Status::kMixedFiles);
}

void AnotherGame() {
    const Port port;
    const auto with = [](const std::string& sfo) { return Overlay(CompleteGame(Build("CUSA19610-1.00")), {{"sce_sys/param.sfo", sfo}}); };
    const InstallResult other = Unchanged(
        port, port.Source("other", with(Sfo({{"APP_VER", "01.00"}, {"CATEGORY", "gd"}, {"CONTENT_ID", "UP0000-CUSA00001_00-ANOTHERGAME00000"},
                                             {"TITLE", "Another Game"}, {"TITLE_ID", "CUSA00001"}, {"VERSION", "01.00"}}))),
        kBase, Status::kWrongGame);
    CHECK(Says(other, "This is not 13 Sentinels: Aegis Rim"));
    CHECK(other.diagnostics.empty());

    // The same game in a version or release the port does not know.
    const InstallResult version = Unchanged(
        port, port.Source("version", with(Sfo({{"APP_VER", "01.05"}, {"CATEGORY", "gp"}, {"CONTENT_ID", "UP0177-CUSA19610_00-13SENTINELSEFIGS"},
                                               {"TITLE", kGameTitle}, {"TITLE_ID", "CUSA19610"}, {"VERSION", "01.00"}}))),
        kAny, Status::kUnsupportedBuild);
    CHECK(Has(Joined(version.diagnostics), "APP_VER: 01.05"));
    const InstallResult release = Unchanged(
        port, port.Source("release", with(Sfo({{"APP_VER", "01.00"}, {"CATEGORY", "gd"}, {"CONTENT_ID", "XX0000-CUSA99999_00-13SENTINELS00000"},
                                               {"TITLE", kGameTitle}, {"TITLE_ID", "CUSA99999"}, {"VERSION", "01.00"}}))),
        kBase, Status::kUnsupportedBuild);
    CHECK(Has(Joined(release.diagnostics), "CUSA99999"));
}

void AnotherRegion() {
    const GameBuild &usa = Build("CUSA19610-1.00"), &europe = Build("CUSA19620-1.00");
    const Port port;
    const Files mixed = Overlay(CompleteGame(usa), {{"sce_sys/param.sfo", GameSfo(europe)}});
    Unchanged(port, port.Source("mixed", mixed), kBase, Status::kMixedFiles);

    // Each region has its own folders; installing one switches to it and leaves the others alone.
    const fs::path american = port.Source("usa", CompleteGame(usa));
    CHECK(Expect(port.Install(american, kBase), Status::kInstalled));
    CHECK(Expect(port.Install(port.Source("europe", CompleteGame(europe)), kBase), Status::kInstalled));
    CHECK(port.Active() == "CUSA19620-1.00");
    CHECK(port.Holds(usa, CompleteGame(usa)));
    CHECK(port.Holds(europe, CompleteGame(europe)));
    CHECK(Expect(port.Install(american, kBase), Status::kUpToDate));
    CHECK(port.Active() == "CUSA19610-1.00");
}

void BaseChosenAsUpdate() {
    for (const GameBuild& build : All()) {
        if (IsUpdateBuild(build)) {
            continue;
        }
        const Port port;
        const fs::path source = port.Source("base", CompleteGame(build));
        const InstallResult result = Unchanged(port, source, kUpdate, Status::kExpectedUpdatePackage);
        CHECK(RefusedPackageKind(result.status));
        CHECK(Says(result, "This folder holds the base game"));
        CHECK(Says(result, "Use Install game"));
        CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
        Unchanged(port, source, kUpdate, Status::kExpectedUpdatePackage);
    }
}

void UpdateChosenAsBase() {
    for (const GameBuild& build : All()) {
        if (const GameBuild* base = BaseBuildOf(build, All())) {
            const Port port;
            const fs::path source = port.Source("update", UpdateAlone(build));
            const InstallResult result = Unchanged(port, source, kBase, Status::kExpectedBasePackage);
            CHECK(RefusedPackageKind(result.status));
            CHECK(Says(result, "This folder holds only an update"));
            CHECK(Says(result, "Use Install update"));
            Install(port, *base, CompleteGame(*base));
            Unchanged(port, source, kBase, Status::kExpectedBasePackage);
        }
    }
}

void UpdateWithoutBase() {
    for (const GameBuild& build : All()) {
        if (IsUpdateBuild(build)) {
            const Port port;
            const InstallResult result = Unchanged(port, port.Source("update", UpdateAlone(build)), kUpdate, Status::kUpdateNeedsBase);
            CHECK(Says(result, "Base game required"));
            CHECK(!Exists(port.roots().prepared));
        }
    }
}

void UpdateOfAnotherRegion() {
    const Port port;
    const GameBuild &usa = Build("CUSA19610-1.00"), &europe = Build("CUSA19620-1.00"), &update = Build("CUSA19620-1.01");
    Install(port, usa, CompleteGame(usa));
    for (const Files& files : {UpdateAlone(update), CompleteGame(update)}) {
        const InstallResult result = Unchanged(port, port.Source("european update", files), kUpdate, Status::kUpdateForOtherTitle);
        CHECK(result.update_title_id == "CUSA19620");
        CHECK(result.installed_title_id == "CUSA19610");
        CHECK(Says(result, "This update is for CUSA19620, but the installed game is CUSA19610"));
        Remove(port.temp() / "player");
    }
    // Not even when that region's base is installed too, as long as another one is active.
    Install(port, europe, CompleteGame(europe));
    CHECK(Expect(port.Install(port.Source("usa", CompleteGame(usa)), kBase), Status::kUpToDate));
    CHECK(port.Active() == "CUSA19610-1.00");
    Unchanged(port, port.Source("european update", UpdateAlone(update)), kUpdate, Status::kUpdateForOtherTitle);
}

void ConsolidatedFolder() {
    for (const GameBuild& build : All()) {
        if (!IsUpdateBuild(build)) {
            continue;
        }
        const Files game = CompleteGame(build);
        for (const PackageKind kind : {kBase, kUpdate}) {
            const Port port;
            const InstallResult result = port.Install(port.Source("complete", game), kind);
            CHECK(Expect(result, Status::kInstalled));
            CHECK(result.build == &build);
            CHECK(Has(result.recognition, "complete, with the update applied"));
            CHECK(port.Holds(build, game));
            CHECK(!port.Installed(*BaseBuildOf(build, All())));
            CHECK(LinkedFiles(port.Paths(build).app0) == 0);
        }
    }
}

void PartialUpdate() {
    for (const GameBuild& build : All()) {
        const GameBuild* base = BaseBuildOf(build, All());
        if (!base) {
            continue;
        }
        const Port port;
        Install(port, *base, CompleteGame(*base));
        const Files update = UpdateAlone(build);
        const fs::path source = port.Source("update", update);
        for (const auto& [name, contents] : update) {
            if (name == "sce_sys/changeinfo/changeinfo.xml") {
                continue;
            }
            Remove(source / name);
            const InstallResult result = Unchanged(port, source, kUpdate, Status::kIncomplete);
            CHECK(result.file == name);
            CHECK(!port.Installed(build));
            Write(source / name, contents);
        }
        CHECK(Expect(port.Install(source, kUpdate), Status::kInstalled));
    }
    // A complete folder that lost one archive is not taken for an update.
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    Install(port, base, CompleteGame(base));
    const fs::path source = port.Source("lost one", Without(CompleteGame(update), "ROBO_FR.CPK"));
    for (const PackageKind kind : {kBase, kUpdate}) {
        CHECK(Unchanged(port, source, kind, Status::kIncomplete).file == "ROBO_FR.CPK");
    }
}

void EveryRequiredFile() {
    for (const GameBuild& build : All()) {
        const Port port;
        const Files game = CompleteGame(build);
        const fs::path source = port.Source("game", game);
        std::vector<std::string> required = ArchivesOf(build);
        required.insert(required.end(), std::begin(kSharedGameFiles), std::end(kSharedGameFiles));
        const GameBuild* base = BaseBuildOf(build, All());
        for (const std::string& name : required) {
            Remove(source / name);
            // Without its only base archive the Japanese folder holds what the update alone would.
            const bool update_left = base && base->extra_files.empty() && name == base->regional_archive;
            const InstallResult result = Unchanged(port, source, kBase, update_left ? Status::kExpectedBasePackage : Status::kIncomplete);
            CHECK(update_left || result.file == name);
            Write(source / name, game.at(name));
        }
        CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
    }
}

void UnknownFingerprint() {
    for (const GameBuild& build : All()) {
        const std::string unknown = Executable(build) + "!";
        const Port port;
        const InstallResult result = Unchanged(port, port.Source("game", Overlay(CompleteGame(build), {{"eboot.bin", unknown}})), kBase,
                                               Status::kUnknownExecutable);
        const std::string report = Joined(result.diagnostics);
        CHECK(Has(report, Sha256(unknown)));
        CHECK(Has(report, build.title_id));
        CHECK(result.diagnostics.front() == kDiagnosticsBegin);
        CHECK(result.diagnostics.back() == kDiagnosticsEnd);
        CHECK(Says(result, "Executable not recognized"));
        if (const GameBuild* base = BaseBuildOf(build, All())) {
            Install(port, *base, CompleteGame(*base));
            Unchanged(port, port.Source("update", Overlay(UpdateAlone(build), {{"eboot.bin", unknown}})), kUpdate, Status::kUnknownExecutable);
        }
    }
}

void EuropeanVariant() {
    // The executable reported in issue 4 has not been validated: no build may accept it.
    constexpr std::string_view kReported = "bcee9bea5f6a146efbdec240cfd6cf43ce8bdc63165b2d4aebc7feac9a4f8039";
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(!IsBuildExecutable(build, kReported));
    }

    const GameBuild& europe = Build("CUSA19620-1.00");
    const Port port;
    const std::string variant = ExecutableFor(kReported);
    const Files game = Overlay(CompleteGame(europe), {{"eboot.bin", variant}});
    const fs::path source = port.Source("variant", game);
    const InstallResult result = Unchanged(port, source, kBase, Status::kUnknownExecutable);
    CHECK(Says(result, "its eboot.bin is not one this port knows"));
    CHECK(Says(result, "latest log"));
    const std::string report = Joined(result.diagnostics);
    CHECK(Has(report, "TITLE_ID: CUSA19620"));
    CHECK(Has(report, "APP_VER: 01.00"));
    CHECK(Has(report, "VERSION: 01.01"));
    CHECK(Has(report, "supported build of this TITLE_ID: CUSA19620 1.00 Europe"));
    CHECK(Has(report, "eboot.bin: " + std::to_string(variant.size()) + " bytes, SHA-256 " + Sha256(variant)));
    CHECK(Has(report, "sce_module/libc.prx: "));
    CHECK(Has(report, Sha256(game.at("sce_module/libc.prx"))));
    CHECK(Has(report, "eboot.bin matches no supported executable"));

    // Registering the fingerprint is all that separates it from an installation.
    const std::string sha256 = Sha256(variant);
    std::vector<GameBuild> registered(All().begin(), All().end());
    for (GameBuild& build : registered) {
        if (BuildKey(build) == "CUSA19620-1.00") {
            build.eboot_sha256 = sha256.c_str();
        }
    }
    InstallHooks hooks;
    hooks.build_image = MakeImage;
    CHECK(Expect(InstallFromFolder(source, port.roots(), hooks, registered), Status::kInstalled));
}

// --------------------------------------------------------------- filesystem ---

void UnicodePaths() {
    const Port port(PathFromUtf8("Jogos de ação 日本 Ω"));
    const GameBuild &base = Build("CUSA10602-1.00"), &update = Build("CUSA10602-1.04");
    Files game = CompleteGame(base);
    game["sce_sys/十三機兵防衛圏 é.txt"] = "notes";
    const fs::path source = port.Source(PathFromUtf8("十三機兵防衛圏 Édition São Paulo"), game);
    CHECK(Expect(port.Install(PathFromUtf8(Utf8(source)), kBase), Status::kInstalled));
    CHECK(port.Holds(base, game));
    CHECK(Expect(port.Install(port.Source(PathFromUtf8("Atualização ü"), UpdateAlone(update)), kUpdate), Status::kInstalled));
    CHECK(port.Holds(update, Overlay(game, UpdateAlone(update))));
    CHECK(port.UserFilesIntact());
}

void PathsWithSpaces() {
    const Port port("My  Port (PC) & more");
    const GameBuild& build = Build("CUSA18093-1.00");
    const Files game = CompleteGame(build);
    const fs::path source = port.Source("  My Games/13 Sentinels  [dump] 'copy'", game);
    CHECK(Expect(port.Install(source / "", kBase), Status::kInstalled));
    CHECK(port.Holds(build, game));
    CHECK(Expect(port.Install(source / ".", kBase), Status::kUpToDate));
}

void LongPaths() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.01");
    fs::path name;
    std::string deep = "data/";
    for (const char letter : {'a', 'b', 'c', 'd', 'e'}) {
        name /= std::string(60, letter);
        deep += std::string(60, letter) + "/";
    }
    const Files game = Overlay(CompleteGame(base), {{deep + "file.bin", "deep"}});
    const fs::path source = port.Source(name / "base", game);
    CHECK(Utf8(source).size() > 300);
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
    CHECK(port.Holds(base, game));
    const Files newer = Overlay(UpdateAlone(update), {{deep + "newer.bin", "deeper"}});
    CHECK(Expect(port.Install(port.Source(name / "update", newer), kUpdate), Status::kInstalled));
    CHECK(port.Holds(update, Overlay(game, newer)));
    CHECK(RemoveInstalledUpdatesOf(port.roots(), "CUSA19610", All()).ok());
    CHECK(port.Clean());
}

void SetWritable(const fs::path& folder, bool writable) {
    const auto set = [&](const fs::path& path) {
        fs::permissions(path, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                        writable ? fs::perm_options::add : fs::perm_options::remove);
    };
    std::vector<fs::path> folders{Long(folder)};
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(Long(folder))) {
        entry.is_directory() ? folders.push_back(entry.path()) : set(entry.path());
    }
#ifndef _WIN32
    for (const fs::path& path : folders) {
        set(path);
    }
#endif
}

void ReadOnlySource() {
    const Port port;
    const GameBuild& build = Build("CUSA19620-1.00");
    const Files game = CompleteGame(build);
    const fs::path source = port.Source("read-only", game);
    SetWritable(source, false);
    const Snapshot before = Take(source);
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
    CHECK(Take(source) == before);
    CHECK(port.Holds(build, game));
    // The installed archives have to stay writable: the Xbox icons are written into them.
    for (const auto& [name, contents] : game) {
        std::ofstream file(port.Paths(build).app0 / name, std::ios::binary | std::ios::app);
        CHECK(file.is_open());
    }
    SetWritable(source, true);
}

void SameVolume() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const fs::path game = port.Source("game", CompleteGame(base)), newer = port.Source("update", UpdateAlone(update));
    CHECK(Expect(port.Install(game, kBase), Status::kInstalled));
    CHECK(Expect(port.Install(newer, kUpdate), Status::kInstalled));
    CHECK(LinkedFiles(game) == 0);
    CHECK(LinkedFiles(newer) == 0);
    CHECK(fs::hard_link_count(port.Paths(update).app0 / "eboot.bin") == 1);
    for (const fs::path& source : {game, newer}) {
        for (const auto& [name, contents] : ReadTree(source)) {
            Write(source / name, "overwritten");
        }
    }
    CHECK(port.Holds(base, CompleteGame(base)));
    CHECK(port.Holds(update, CompleteGame(update)));
}

// A writable folder on another volume than `here`, where a hard link cannot reach.
std::optional<fs::path> OtherVolume(const fs::path& here) {
    const fs::path file = here / "volume test";
    Write(file, "x");
    std::vector<fs::path> candidates{fs::current_path(), PathFromUtf8(TSR_SOURCE_DIR) / "build"};
#ifndef _WIN32
    candidates.insert(candidates.end(), {"/dev/shm", "/var/tmp"});
#endif
    for (const fs::path& candidate : candidates) {
        if (std::error_code ec; !fs::is_directory(candidate, ec)) {
            continue;
        }
        try {
            const TempFolder folder(candidate);
            Write(folder.path() / "writable", "x");
            installfs::FsError error;
            if (!installfs::HardLink(file, folder.path() / "link", error)) {
                return candidate;
            }
        } catch (const std::exception&) {
            continue;
        }
    }
    return std::nullopt;
}

void OtherVolumes() {
    const GameBuild &base = Build("CUSA10602-1.00"), &update = Build("CUSA10602-1.03");
    const Files game = CompleteGame(base), alone = UpdateAlone(update);
    {
        // A drive without hard links: the base game's files are copied too.
        const Port port;
        Install(port, base, game);
        const Faults faults([](std::string_view operation, const fs::path&) {
            return operation == "link" ? Error(std::errc::cross_device_link) : std::error_code();
        });
        CHECK(Expect(port.Install(port.Source("update", alone), kUpdate), Status::kInstalled));
        CHECK(port.Holds(update, CompleteGame(update)));
        CHECK(port.Holds(base, game));
        CHECK(LinkedFiles(port.Paths(base).app0) == 0);
    }
    const TempFolder here;
    const std::optional<fs::path> there = OtherVolume(here.path());
    if (!there) {
        Skip("installing from another drive (this computer has no second writable one)");
        return;
    }
    const Port first, second("port", *there);
    const std::pair<const Port&, const Port&> directions[] = {{first, second}, {second, first}};
    for (const auto& [port, player] : directions) {
        const fs::path source = player.Source("game", game), newer = player.Source("update", alone);
        const Snapshot before = Take(source);
        CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
        CHECK(Expect(port.Install(newer, kUpdate), Status::kInstalled));
        CHECK(port.Holds(base, game));
        CHECK(port.Holds(update, CompleteGame(update)));
        CHECK(Take(source) == before);
        CHECK(port.Clean());
    }
}

void RefusedInPlace(const Port& port, const fs::path& chosen, Status status) {
    const Files before = port.GameFiles();
    for (const PackageKind kind : {kBase, kUpdate}) {
        InstallHooks hooks;
        hooks.replace_active = true;
        CHECK(Expect(port.Install(chosen, kind, hooks), status));
    }
    CHECK(port.GameFiles() == before);
    CHECK(port.Clean());
}

void SourceIsDestination() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    Install(port, build, CompleteGame(build));
    const GamePaths paths = port.Paths(build);
    for (const fs::path& chosen : {paths.app0, paths.app0 / "", paths.app0 / ".." / build.folder, paths.app0 / "sce_sys" / ".."}) {
        RefusedInPlace(port, chosen, Status::kOverlapping);
    }
#ifdef _WIN32
    std::wstring upper = paths.app0.native();
    std::transform(upper.begin(), upper.end(), upper.begin(), [](wchar_t c) { return c < 128 ? wchar_t(std::toupper(c)) : c; });
    RefusedInPlace(port, upper, Status::kOverlapping);
#endif
    const InstallResult result = port.Install(paths.app0, kBase);
    CHECK(Says(result, "Choose another folder"));
    CHECK(port.Ready(build));
}

void OverlappingFolders() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files game = CompleteGame(build);
    Install(port, build, game);
    const GamePaths paths = port.Paths(build);
    for (const fs::path& chosen : {paths.app0 / "sce_sys", paths.image_dir, port.roots().prepared, port.roots().image,
                                   port.folder() / "game", port.folder(), port.temp()}) {
        RefusedInPlace(port, chosen, Status::kOverlapping);
    }
    const fs::path alias = port.temp() / "alias";
    LinkFolder(port.folder() / "game", alias);
    RefusedInPlace(port, alias / "prepared" / build.folder, Status::kOverlapping);
    CHECK(port.Holds(build, game));

    // The port's folder itself may hold the player's dump, as long as it is outside the game folder.
    const GameBuild& other = Build("CUSA18093-1.00");
    const fs::path beside = port.folder() / "my dump";
    WriteTree(beside, CompleteGame(other));
    CHECK(Expect(port.Install(beside, kBase), Status::kInstalled));
    CHECK(ReadTree(beside) == CompleteGame(other));
}

#ifdef _WIN32
bool SetReparsePoint(const fs::path& file, const void* data, size_t size) {
    const HANDLE handle = CreateFileW(Long(file).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    DWORD returned = 0;
    const bool made = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, const_cast<void*>(data), DWORD(size), nullptr, 0, &returned, nullptr);
    CloseHandle(handle);
    return made;
}

// A symbolic link as WSL leaves it on a Windows drive. Any account may make one.
bool MakeWslLink(std::string_view target, const fs::path& link) {
    struct {
        DWORD tag = 0xA000001D;
        WORD length = 0, reserved = 0;
        DWORD version = 2;
        char target[64] = {};
    } data;
    data.length = WORD(sizeof(data.version) + target.copy(data.target, sizeof(data.target)));
    Write(link, "");
    return SetReparsePoint(link, &data, offsetof(decltype(data), version) + data.length);
}
#endif

void SymbolicLinks() {
    const Port port;
    const GameBuild& build = Build("CUSA19620-1.00");
    const Files game = CompleteGame(build);
    const fs::path outside = port.Source("outside", {{"ROBO_US.CPK", game.at("ROBO_US.CPK")}, {"eboot.bin", game.at("eboot.bin")}});
    const auto refused = [&](const char* name, const std::function<void(const fs::path&, std::error_code&)>& link) {
        const fs::path source = port.Source(name, game);
        std::error_code ec;
        link(source, ec);
        if (ec) {
            return false;
        }
        const InstallResult result = port.Install(source, kBase);
        CHECK(Expect(result, Status::kUnsafeFolder));
        CHECK(Says(result, "links or special files"));
        CHECK(!port.Installed(build));
        CHECK(port.Clean());
        CHECK(Read(outside / "ROBO_US.CPK") == game.at("ROBO_US.CPK"));
        return true;
    };
#ifdef _WIN32
    for (const std::string name : {"notes.bin", "ROBO_US.CPK", "sce_sys/icon0.png"}) {
        if (!refused(("wsl/" + name).c_str(), [&](const fs::path& source, std::error_code& ec) {
                if (!MakeWslLink("../outside/ROBO_US.CPK", source / name)) {
                    ec = Error(std::errc::operation_not_supported);
                }
            })) {
            Skip("WSL's symbolic links (this drive does not take them)");
            break;
        }
    }
#endif
    if (!refused("extra file", [&](const fs::path& source, std::error_code& ec) {
            fs::create_symlink(outside / "ROBO_US.CPK", source / "notes.bin", ec);
        })) {
#ifdef _WIN32
        // Windows lets only some accounts make these; the links any account can make are WSL's, above, and junctions, scenario 38.
        std::printf("not applicable: symbolic links of Windows itself, which this account may not create\n");
#else
        Skip("symbolic links (this folder does not take them)");
#endif
        return;
    }
    for (const char* required : {"ROBO_US.CPK", "eboot.bin"}) {
        CHECK(refused(required, [&](const fs::path& source, std::error_code& ec) {
            Remove(source / required);
            fs::create_symlink(outside / required, source / required, ec);
        }));
    }
    CHECK(refused("own file", [](const fs::path& source, std::error_code& ec) { fs::create_symlink("eboot.bin", source / "copy.bin", ec); }));
    CHECK(refused("dangling", [](const fs::path& source, std::error_code& ec) { fs::create_symlink("nowhere", source / "lost", ec); }));
    CHECK(refused("folder", [&](const fs::path& source, std::error_code& ec) {
        fs::create_directory_symlink(outside, source / "sce_sys" / "extra", ec);
    }));
}

void Junctions() {
    const Port port;
    const GameBuild& build = Build("CUSA19620-1.00");
    const Files game = CompleteGame(build), kept{{"save.bin", "somebody's file"}};
    const fs::path outside = port.Source("outside", kept);
    const fs::path source = port.Source("game", game), inner = source / "sce_sys" / "linked";
    LinkFolder(outside, inner);
    CHECK(installfs::IsLink(inner));
    const InstallResult result = port.Install(source, kBase);
    CHECK(Expect(result, Status::kUnsafeFolder));
    CHECK(Has(result.detail, "linked"));
    CHECK(!port.Installed(build));
    CHECK(installfs::IsLink(inner));

    CHECK(Remove(inner));
    CHECK(ReadTree(outside) == kept);
    const fs::path root = port.temp() / "link to the game";
    LinkFolder(source, root);
    for (const fs::path& chosen : {root, root / ""}) {
        CHECK(Expect(port.Install(chosen, kBase), Status::kUnsafeFolder));
    }
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
    CHECK(port.Holds(build, game));

    // Deleting an installed folder never reaches through a link that was put into it.
    LinkFolder(outside, port.Paths(build).app0 / "linked");
    InstallHooks hooks;
    hooks.replace_active = true;
    CHECK(Expect(port.Install(source, kBase, hooks), Status::kInstalled));
    CHECK(port.Holds(build, game));
    CHECK(ReadTree(outside) == kept);
}

void SpecialFiles() {
    const Port port;
    const GameBuild& build = Build("CUSA19620-1.00");
    const fs::path source = port.Source("game", CompleteGame(build)), special = source / "special";
#ifdef _WIN32
    const GUID owner = {0x5f1d2a30, 0x9c11, 0x4a5e, {0x8a, 0x10, 0x13, 0x51, 0x2e, 0x0c, 0x4d, 0x77}};
    for (const DWORD tag : {DWORD(0x00001313), DWORD(0x20001313)}) {
        Write(special, "");
        REPARSE_GUID_DATA_BUFFER data{};
        data.ReparseTag = tag;
        data.ReparseGuid = owner;
        if (!SetReparsePoint(special, &data, REPARSE_GUID_DATA_BUFFER_HEADER_SIZE)) {
            Skip("unknown reparse points (this drive does not take them)");
            return;
        }
        CHECK(Expect(port.Install(source, kBase), Status::kUnsafeFolder));
        CHECK(!port.Installed(build));
        CHECK(Remove(special));
    }
#else
    if (mkfifo(special.c_str(), 0600) != 0) {
        Skip("special files (this drive does not take them)");
        return;
    }
    const InstallResult result = port.Install(source, kBase);
    CHECK(Expect(result, Status::kUnsafeFolder));
    CHECK(Has(result.detail, "special file"));
    CHECK(!port.Installed(build));
    CHECK(Remove(special));
#endif
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
}

void FolderCycles() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const fs::path source = port.Source("collection/game", CompleteGame(build));
    for (const fs::path& target : {source, source.parent_path(), source / "sce_sys"}) {
        const fs::path again = source / "sce_sys" / "again";
        LinkFolder(target, again);
        CHECK(Expect(port.Install(source, kBase), Status::kUnsafeFolder));
        CHECK(Remove(again));
    }
    fs::path deep = source;
    for (int level = 0; level < 70; ++level) {
        deep /= "d";
    }
    fs::create_directories(Long(deep));
    const InstallResult result = port.Install(source, kBase);
    CHECK(Expect(result, Status::kUnsafeFolder));
    CHECK(Has(result.detail, "nested too deep"));
    CHECK(!port.Installed(build));
    Remove(source / "d");
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
}

void InaccessibleFiles() {
#ifndef _WIN32
    const OrdinaryAccount account;
#endif
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const fs::path source = port.Source("game", CompleteGame(build));
    const std::pair<const char*, const char*> cases[] = {{"open file", "ROBO_FR.CPK"}, {"list folder", "sce_module"}};
    for (const auto& [operation, name] : cases) {
        const Faults faults([&](std::string_view running, const fs::path& path) {
            return running == operation && path.filename() == name ? Error(std::errc::permission_denied) : std::error_code();
        });
        const InstallResult result = Unchanged(port, source, kBase, Status::kReadFailed);
        CHECK(Has(result.detail, name));
        CHECK(Says(result, "could not be read"));
    }
    const auto refused = [&](const char* name, const InstallResult& result) {
        CHECK(Expect(result, Status::kReadFailed));
        CHECK(Has(result.detail, name));
        CHECK(!port.Installed(build));
        CHECK(port.Clean());
    };
#ifdef _WIN32
    const HANDLE held = CreateFileW((source / "ROBO_IT.CPK").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    const InstallResult result = port.Install(source, kBase);
    CloseHandle(held);
    refused("ROBO_IT.CPK", result);
#else
    if (!account.ordinary()) {
        Skip("files without read permission: the system does not let the administrator do without its rights here");
    } else {
        for (const char* name : {"ROBO_IT.CPK", "sce_module"}) {
            const fs::perms before = fs::status(source / name).permissions();
            fs::permissions(source / name, fs::perms::none);
            const InstallResult result = port.Install(source, kBase);
            fs::permissions(source / name, before);
            refused(name, result);
        }
    }
#endif
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
}

// A file of that size that takes no room on the drive.
bool MakeSparse(const fs::path& file, uint64_t size) {
    Write(file, "");
#ifdef _WIN32
    const HANDLE handle = CreateFileW(Long(file).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    DWORD returned = 0;
    LARGE_INTEGER end;
    end.QuadPart = static_cast<LONGLONG>(size);
    const bool made = DeviceIoControl(handle, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr) &&
                      SetFilePointerEx(handle, end, nullptr, FILE_BEGIN) && SetEndOfFile(handle);
    CloseHandle(handle);
    return made;
#else
    return truncate(file.c_str(), static_cast<off_t>(size)) == 0;
#endif
}

void NotEnoughSpace() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.01");
    const fs::path source = port.Source("game", CompleteGame(base));
    {
        const Faults faults([](std::string_view operation, const fs::path&) {
            return operation == "read the free space of" ? Error(std::errc::io_error) : std::error_code();
        });
        Unchanged(port, source, kBase, Status::kWriteFailed);
    }
    uint64_t available = 0;
    installfs::FsError error;
    CHECK(installfs::SpaceAvailable(port.temp(), available, error));
    const uint64_t huge = available + (4ull << 30);
    if (!MakeSparse(source / "huge.bin", huge)) {
        Skip("a folder larger than the free space (this drive does not take a sparse file of that size)");
        return;
    }
    const InstallResult result = port.Install(source, kBase);
    CHECK(Expect(result, Status::kNoSpace));
    CHECK(result.space_needed > huge);
    CHECK(result.space_available > 0 && result.space_available < huge);
    CHECK(Says(result, "Not enough free space"));
    CHECK(Says(result, "GB"));
    CHECK(!port.Installed(base));
    CHECK(port.Clean());

    // An update takes the base game's size too where its files cannot be linked.
    Remove(source / "huge.bin");
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
    CHECK(MakeSparse(port.Paths(base).app0 / "huge.bin", huge));
    const fs::path newer = port.Source("update", UpdateAlone(update));
    {
        const Faults faults([](std::string_view operation, const fs::path&) {
            return operation == "link" ? Error(std::errc::cross_device_link) : std::error_code();
        });
        CHECK(Expect(port.Install(newer, kUpdate), Status::kNoSpace));
        CHECK(!port.Installed(update));
        CHECK(port.Clean());
    }
    CHECK(Expect(port.Install(newer, kUpdate), Status::kInstalled));
}

void EmptyAndTruncatedFiles() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files game = CompleteGame(build);
    const fs::path source = port.Source("game", game);
    const struct {
        const char* name;
        std::string contents;
        Status status;
    } cases[] = {
        {"eboot.bin", "", Status::kIncomplete},
        {"ROBO_US.CPK", "", Status::kIncomplete},
        {"ROBO_SP.CPK", "", Status::kIncomplete},
        {"sce_module/libc.prx", "", Status::kIncomplete},
        {"sce_discmap.plt", "", Status::kIncomplete},
        {"sce_sys/param.sfo", "", Status::kReadFailed},
        {"eboot.bin", game.at("eboot.bin").substr(0, 3000), Status::kUnknownExecutable},
        {"ROBO_US.CPK", game.at("ROBO_US.CPK").substr(0, game.at("ROBO_US.CPK").size() - 1), Status::kReadFailed},
        {"ROBO_IT.CPK", game.at("ROBO_IT.CPK").substr(0, 100), Status::kReadFailed},
        {"ROBO_GE.CPK", std::string(9000, 'x'), Status::kReadFailed},
    };
    for (const auto& damage : cases) {
        Write(source / damage.name, damage.contents);
        const InstallResult result = Unchanged(port, source, kBase, damage.status);
        CHECK(damage.status == Status::kUnknownExecutable || result.file == damage.name);
        CHECK(damage.status == Status::kUnknownExecutable || Says(result, damage.name));
        Write(source / damage.name, game.at(damage.name));
    }
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
}

// ---------------------------------------------------------------- integrity ---

void CompleteInstall() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files game = CompleteGame(build);
    uint64_t size = 0;
    for (const auto& [name, contents] : game) {
        size += contents.size();
    }
    std::vector<std::string> phases;
    std::vector<uint64_t> copied;
    bool total_right = true;
    InstallHooks hooks;
    hooks.phase = [&](const char* text) { phases.push_back(text); };
    hooks.progress = [&](uint64_t done, uint64_t total) {
        total_right = total_right && total == size && done <= total;
        if (phases.back() == "Copying game files...") {
            copied.push_back(done);
        }
        return true;
    };
    const InstallResult result = port.Install(port.Source("game", game), kBase, hooks);
    CHECK(Expect(result, Status::kInstalled));
    CHECK(phases == kFolderPhases);
    CHECK(total_right);
    CHECK(copied.size() >= game.size());
    CHECK(std::is_sorted(copied.begin(), copied.end()));
    CHECK(!copied.empty() && copied.back() == size);
    CHECK(result.bytes == size);
    CHECK(result.files == game.size());
    CHECK(Says(result, "The folder you selected is no longer needed"));
    CHECK(port.Holds(build, game));
    CHECK(InstalledTextLanguages(port.Paths(build).app0, &build).size() == 5);
    CHECK(port.UserFilesIntact());
    CHECK(port.Clean());
}

void Reinstall() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files first = Marked(CompleteGame(build), "one"), second = Marked(CompleteGame(build), "two");
    const fs::path source = port.Source("first", Overlay(first, {{"only in the first.txt", "x"}}));
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
    const InstallResult again = Unchanged(port, source, kBase, Status::kUpToDate);
    CHECK(Says(again, "Already installed"));

    InstallHooks hooks;
    hooks.replace_active = true;
    CHECK(Expect(port.Install(port.Source("second", second), kBase, hooks), Status::kInstalled));
    CHECK(port.Holds(build, second));
    CHECK(port.Clean());

    // A damaged installation is repaired without being asked for a reinstallation.
    for (const char* lost : {"ROBO_US.CPK", "eboot.bin"}) {
        Remove(port.Paths(build).app0 / lost);
        CHECK(!port.Ready(build));
        CHECK(Expect(port.Install(port.Source("second", second), kBase), Status::kInstalled));
        CHECK(port.Holds(build, second));
    }
    Remove(port.Paths(build).image_dir);
    CHECK(!port.Ready(build));
    CHECK(Expect(port.Install(port.Source("second", second), kBase), Status::kInstalled));
    CHECK(port.Holds(build, second));
}

void ApplyUpdate() {
    const Port port;
    const GameBuild &base = Build("CUSA10602-1.00"), &update = Build("CUSA10602-1.03"), &latest = Build("CUSA10602-1.04");
    Install(port, base, CompleteGame(base));
    std::vector<std::string> phases;
    InstallHooks hooks;
    hooks.phase = [&](const char* text) { phases.push_back(text); };
    CHECK(Expect(port.Install(port.Source("1.03", UpdateAlone(update)), kUpdate, hooks), Status::kInstalled));
    std::vector<std::string> expected = kFolderPhases;
    expected.insert(expected.begin() + 4, "Installing update...");
    CHECK(phases == expected);
    CHECK(port.Holds(update, CompleteGame(update)));
    CHECK(Read(port.Paths(update).app0 / "sce_module" / "libc.prx") == UpdateAlone(update).at("sce_module/libc.prx"));

    CHECK(Expect(port.Install(port.Source("1.04", UpdateAlone(latest)), kUpdate), Status::kInstalled));
    CHECK(port.Holds(latest, CompleteGame(latest)));
    CHECK(!Exists(port.Paths(latest).app0 / "ROBO_PATCH2.CPK")); // laid over the base, not over 1.03
    CHECK(port.Holds(update, CompleteGame(update)));
    CHECK(port.Holds(base, CompleteGame(base)));
    CHECK(port.UserFilesIntact());
    CHECK(port.Clean());
}

void RemoveUpdate() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &first = Build("CUSA19610-1.01"), &second = Build("CUSA19610-1.02");
    const fs::path game = port.Source("base", CompleteGame(base)), update = port.Source("update", UpdateAlone(second));
    CHECK(Expect(port.Install(game, kBase), Status::kInstalled));
    CHECK(!CanRemoveUpdatesOf(port.roots(), "CUSA19610", All()));
    CHECK(Expect(port.Install(port.Source("1.01", CompleteGame(first)), kUpdate), Status::kInstalled));
    CHECK(Expect(port.Install(update, kUpdate), Status::kInstalled));
    CHECK(CanRemoveUpdatesOf(port.roots(), "CUSA19610", All()));
    const Snapshot original = Take(update);
    const RemoveAllResult removed = RemoveInstalledUpdatesOf(port.roots(), "CUSA19610", All());
    CHECK(removed.ok());
    CHECK(removed.removed == 2);
    CHECK(removed.base_selected);
    CHECK(!port.Installed(first) && !port.Installed(second));
    CHECK(port.Holds(base, CompleteGame(base)));
    CHECK(port.Active() == "CUSA19610-1.00");
    CHECK(Take(update) == original);
    CHECK(Expect(port.Install(update, kUpdate), Status::kInstalled));
    CHECK(port.Active() == "CUSA19610-1.02");

    // A complete folder leaves no base to go back to.
    const Port alone;
    CHECK(Expect(alone.Install(alone.Source("complete", CompleteGame(second)), kBase), Status::kInstalled));
    CHECK(!CanRemoveUpdatesOf(alone.roots(), "CUSA19610", All()));
}

void BasePreserved() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    Install(port, base, CompleteGame(base));
    const auto state = [&] {
        Snapshot snapshot = Take(port.Paths(base).app0);
        for (auto& [name, file] : snapshot) {
            file.links = 0; // the update's folder shares the files it does not replace
        }
        return snapshot;
    };
    const Snapshot before = state(), image = Take(port.Paths(base).image_dir);
    const fs::path source = port.Source("update", UpdateAlone(update));
    CHECK(Expect(port.Install(source, kUpdate), Status::kInstalled));
    CHECK(state() == before);
    InstallHooks hooks;
    hooks.replace_active = true;
    CHECK(Expect(port.Install(source, kUpdate, hooks), Status::kInstalled));
    CHECK(state() == before);
    CHECK(RemoveInstalledUpdate(port.roots(), update, All()).ok());
    CHECK(state() == before);
    CHECK(Take(port.Paths(base).image_dir) == image);
    CHECK(LinkedFiles(port.Paths(base).app0) == 0);
    CHECK(port.Ready(base));
}

// Everything the installer does, successful or not, with one of the player's own folders or files watched throughout.
void PlayerDataPreserved(const fs::path& watched) {
    const Port port;
    const auto state = [&] { return fs::is_directory(port.folder() / watched) ? Take(port.folder() / watched)
                                                                             : Snapshot{{"", {Read(port.folder() / watched),
                                                                                              fs::last_write_time(port.folder() / watched),
                                                                                              ModeOf(port.folder() / watched), 1}}}; };
    const Snapshot before = state();
    CHECK(!before.empty());
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02"), &europe = Build("CUSA19620-1.00");
    const fs::path game = port.Source("base", CompleteGame(base)), newer = port.Source("update", UpdateAlone(update));
    InstallHooks again;
    again.replace_active = true;
    CHECK(Expect(port.Install(game, kBase), Status::kInstalled));
    CHECK(state() == before);
    CHECK(Expect(port.Install(game, kBase, again), Status::kInstalled));
    CHECK(state() == before);
    CHECK(Expect(port.Install(newer, kUpdate), Status::kInstalled));
    CHECK(state() == before);
    InstallHooks cancelled = again;
    cancelled.progress = [](uint64_t, uint64_t) { return false; };
    CHECK(Expect(port.Install(game, kBase, cancelled), Status::kCancelled));
    InstallHooks failing = again;
    failing.build_image = [](const fs::path&, const fs::path&) { return std::string("made-up failure"); };
    CHECK(Expect(port.Install(game, kBase, failing), Status::kPrepareFailed));
    CHECK(state() == before);
    CHECK(Expect(port.Install(port.Source("europe", CompleteGame(europe)), kBase), Status::kInstalled));
    CHECK(RemoveInstalledUpdatesOf(port.roots(), "CUSA19610", All()).ok());
    CHECK(state() == before);
}
void SavesPreserved() { PlayerDataPreserved(fs::path("user") / "savedata"); }
void TrophiesPreserved() { PlayerDataPreserved(fs::path("user") / "trophies"); }
void SettingsPreserved() { PlayerDataPreserved(fs::path("user") / "tsr.ini"); }

void OriginalsPreserved() {
    const GameBuild &base = Build("CUSA19620-1.00"), &update = Build("CUSA19620-1.01");
    const Port port;
    const fs::path sources[] = {port.Source("base", CompleteGame(base)), port.Source("update", UpdateAlone(update)),
                                port.Source("complete", CompleteGame(update))};
    // Times of their own, so that a rewritten file cannot pass by being recent.
    for (const fs::path& source : sources) {
        for (const auto& [name, contents] : ReadTree(source)) {
            fs::last_write_time(source / name, fs::file_time_type::clock::now() - std::chrono::hours(24 * 400));
        }
    }
    InstallHooks again;
    again.replace_active = true;
    InstallHooks cancelled = again;
    cancelled.progress = [](uint64_t done, uint64_t) { return done < 2000; };
    InstallHooks failing = again;
    failing.build_image = [](const fs::path&, const fs::path&) { return std::string("made-up failure"); };
    for (const fs::path& source : sources) {
        const Snapshot before = Take(source);
        const PackageKind kind = source.filename() == "base" ? kBase : kUpdate;
        const std::pair<const InstallHooks&, Status> runs[] = {
            {again, Status::kInstalled}, {cancelled, Status::kCancelled}, {failing, Status::kPrepareFailed}, {again, Status::kInstalled}};
        for (const auto& [hooks, status] : runs) {
            CHECK(Expect(port.Install(source, kind, hooks), status));
            CHECK(Take(source) == before);
        }
        const Faults faults([](std::string_view operation, const fs::path&) {
            return operation == "write" ? Error(std::errc::no_space_on_device) : std::error_code();
        });
        CHECK(Expect(port.Install(source, kind, again), Status::kNoSpace));
        CHECK(Take(source) == before);
    }
    CHECK(RemoveInstalledUpdatesOf(port.roots(), "CUSA19620", All()).ok());
}

void XboxIcons() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files game = CompleteGame(build);
    const fs::path source = port.Source("game", game), app0 = port.Paths(build).app0;
    const Snapshot before = Take(source);
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
    const std::vector<uint8_t> patch = IconsPatch(build);
    CHECK(XboxPromptsAvailable(app0, build, patch));
    const PromptsResult xbox = SetPromptStyle(app0, build, PromptStyle::kXbox, patch);
    CHECK(xbox.ok);
    CHECK(InstalledPromptStyle(app0, build, patch) == PromptStyle::kXbox);
    CHECK(Read(app0 / "ROBO_US.CPK") != game.at("ROBO_US.CPK"));
    CHECK(Take(source) == before);
    CHECK(port.Ready(build));
    CHECK(SetPromptStyle(app0, build, PromptStyle::kPlayStation, patch).ok);
    CHECK(port.Holds(build, game));
    CHECK(Take(source) == before);
}

void SourceDeleted() {
    const Port port;
    const GameBuild &base = Build("CUSA18093-1.00"), &usa = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.01");
    const fs::path asia = port.Source("asia", CompleteGame(base));
    CHECK(Expect(port.Install(asia, kBase), Status::kInstalled));
    LetTimePass();
    CHECK(Expect(port.Install(port.Source("usa", CompleteGame(usa)), kBase), Status::kInstalled));
    CHECK(Expect(port.Install(port.Source("update", UpdateAlone(update)), kUpdate), Status::kInstalled));
    fs::rename(asia, port.temp() / "moved elsewhere");
    CHECK(port.Holds(base, CompleteGame(base)));
    CHECK(Remove(port.temp() / "player"));
    CHECK(Remove(port.temp() / "moved elsewhere"));
    CHECK(port.Holds(base, CompleteGame(base)));
    CHECK(port.Holds(usa, CompleteGame(usa)));
    CHECK(port.Holds(update, CompleteGame(update)));
    CHECK(port.Active() == "CUSA19610-1.01");
}

void IndependentValidation() {
    const Port port;
    const GameBuild& build = Build("CUSA19620-1.01");
    const Files game = CompleteGame(build);
    const fs::path source = port.Source("game", game);
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
    for (const auto& [name, contents] : game) {
        Write(source / name, "");
    }
    CHECK(port.Holds(build, game));
    CHECK(ActivateInstalledBuild(port.roots(), build, All()));
    // The installed copy is what is checked, not the folder it came from.
    WriteTree(source, game);
    Write(port.Paths(build).app0 / "eboot.bin", "damaged");
    CHECK(!port.Ready(build));
}

void Markers() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.02");
    const Files game = CompleteGame(build);
    const Files leftovers{{kPreparedMarker, "{\"version\": \"9.99\", \"scope\": \"core\"}"}, {".pkg_extracted", "{}"}, {"ROBO_US.CPK.part", "half"}};
    const InstallResult result = port.Install(port.Source("prepared before", Overlay(game, leftovers)), kBase);
    CHECK(Expect(result, Status::kInstalled));
    CHECK(result.files == game.size());
    CHECK(port.Holds(build, game));
    const std::string marker = Read(port.Paths(build).app0 / kPreparedMarker);
    CHECK(JsonString(marker, "version") == "1.02");
    CHECK(JsonString(marker, "scope") == "full");
    CHECK(Has(marker, "CUSA19610 1.02"));
    CHECK(PreparationScope(port.Paths(build).app0) == "full");
    const std::string image = Read(port.Paths(build).image_dir / "image.json");
    CHECK(JsonString(image, "eboot_sha256") == build.eboot_sha256);
    CHECK(JsonString(image, "app_ver") == "01.02");
}

void ActiveBuild() {
    const Port port;
    const auto install = [&](const char* key, bool alone) {
        const GameBuild& build = Build(key);
        const PackageKind kind = alone ? kUpdate : kBase;
        LetTimePass();
        CHECK(Expect(port.Install(port.Source(key, alone ? UpdateAlone(build) : CompleteGame(build)), kind), Status::kInstalled));
        const GamePaths active = ActiveBuildPaths(port.roots(), All());
        CHECK(active.app0 == BuildPaths(port.roots(), Build(port.Active())).app0);
        return port.Active();
    };
    CHECK(install("CUSA19610-1.00", false) == "CUSA19610-1.00");
    CHECK(install("CUSA19610-1.02", true) == "CUSA19610-1.02");
    CHECK(install("CUSA19610-1.01", true) == "CUSA19610-1.02");
    CHECK(install("CUSA10602-1.00", false) == "CUSA10602-1.00");
    CHECK(install("CUSA10602-1.04", true) == "CUSA10602-1.04");
    CHECK(install("CUSA19620-1.01", false) == "CUSA19620-1.01");
    CHECK(PreparedBuilds(port.roots(), All()).size() == 6);
}

// ----------------------------------------------------------------- rollback ---

InstallHooks CancelIn(const std::string& phase, std::shared_ptr<std::string> current = std::make_shared<std::string>()) {
    InstallHooks hooks;
    hooks.replace_active = true;
    hooks.phase = [current](const char* text) { *current = text; };
    hooks.progress = [current, phase](uint64_t done, uint64_t) { return *current != phase || done == 0; };
    return hooks;
}

void Cancelled() {
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    for (const bool installed : {false, true}) {
        const Port port;
        if (installed) {
            Install(port, base, Marked(CompleteGame(base), "old"));
        }
        const fs::path source = port.Source("game", CompleteGame(base));
        for (const char* phase : {"Copying game files...", "Verifying game files..."}) {
            const InstallResult result = Unchanged(port, source, kBase, Status::kCancelled, CancelIn(phase));
            CHECK(Says(result, "The installed game was not changed"));
            CHECK(port.Installed(base) == installed);
        }
        Install(port, base, CompleteGame(base));
        const fs::path newer = port.Source("update", UpdateAlone(update));
        for (const char* phase : {"Copying game files...", "Installing update...", "Verifying game files..."}) {
            Unchanged(port, newer, kUpdate, Status::kCancelled, CancelIn(phase));
            CHECK(!port.Installed(update));
        }
        CHECK(Expect(port.Install(newer, kUpdate), Status::kInstalled));
    }
}

installfs::FaultHook FailOn(std::string operation, std::string name, std::errc code) {
    return [operation = std::move(operation), name = std::move(name), code](std::string_view running, const fs::path& path) {
        return running == operation && path.filename() == name ? Error(code) : std::error_code();
    };
}

InstallHooks Replacing() {
    InstallHooks hooks;
    hooks.replace_active = true;
    return hooks;
}

void ReadFailure() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    Install(port, build, Marked(CompleteGame(build), "old"));
    const fs::path source = port.Source("game", CompleteGame(build));
    for (const char* name : {"eboot.bin", "ROBO_US.CPK", "param.sfo"}) {
        const Faults faults(FailOn("read", name, std::errc::io_error));
        const InstallResult result = Unchanged(port, source, kBase, Status::kReadFailed, Replacing());
        CHECK(Has(result.detail, name));
        CHECK(Says(result, "Could not read the game files"));
    }
    // A file that changes while it is copied is not installed half old and half new.
    for (const bool grows : {true, false}) {
        bool changed = false;
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            if (operation == "read" && path.filename() == "sce_discmap.plt" && !changed) {
                changed = true;
                Write(path, grows ? std::string(100, 'g') : std::string("s"));
            }
            return std::error_code();
        });
        CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kReadFailed));
        CHECK(changed);
        CHECK(port.Holds(build, Marked(CompleteGame(build), "old")));
        CHECK(port.Clean());
        WriteTree(source, CompleteGame(build));
    }
}

void WriteFailure() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.01");
    Install(port, base, Marked(CompleteGame(base), "old"));
    const fs::path source = port.Source("game", CompleteGame(base)), newer = port.Source("update", UpdateAlone(update));
    const std::pair<std::errc, Status> causes[] = {{std::errc::no_space_on_device, Status::kNoSpace},
                                                   {std::errc::permission_denied, Status::kWriteFailed},
                                                   {std::errc::io_error, Status::kWriteFailed}};
    for (const auto& [code, status] : causes) {
        const Faults faults(FailOn("write", "eboot.bin", code));
        const InstallResult result = Unchanged(port, source, kBase, status, Replacing());
        CHECK(Has(result.detail, "eboot.bin"));
        CHECK(Says(result, status == Status::kNoSpace ? "Not enough free space" : "could not be written"));
        Unchanged(port, newer, kUpdate, status);
    }
}

void StagingFailure() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.01");
    Install(port, base, Marked(CompleteGame(base), "old"));
    const fs::path source = port.Source("game", CompleteGame(base)), newer = port.Source("update", UpdateAlone(update));
    {
        const Faults faults(FailOn("create folder", "sce_module", std::errc::permission_denied));
        Unchanged(port, source, kBase, Status::kWriteFailed, Replacing());
    }
    {
        // Laying the update over the staged base game.
        const Faults faults(FailOn("rename", "ROBO_PATCH_US.CPK", std::errc::permission_denied));
        Unchanged(port, newer, kUpdate, Status::kWriteFailed);
    }
    {
        const Faults faults(FailOn("remove", "eboot.bin", std::errc::permission_denied));
        Unchanged(port, newer, kUpdate, Status::kWriteFailed);
    }
    CHECK(Expect(port.Install(newer, kUpdate), Status::kInstalled));
}

void ReplacementFailure() {
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files old = Marked(CompleteGame(build), "old"), fresh = Marked(CompleteGame(build), "new");
    for (const bool installed : {true, false}) {
        const Port port;
        const fs::path source = port.Source("game", fresh);
        if (installed) {
            Install(port, build, old);
        }
        const GamePaths paths = port.Paths(build);
        std::vector<fs::path> moved{paths.app0.native() + PathFromUtf8(".install-temp").native(),
                                    paths.image_dir.native() + PathFromUtf8(".install-temp").native()};
        if (installed) {
            moved.push_back(paths.app0);
            moved.push_back(paths.image_dir);
        }
        for (const fs::path& from : moved) {
            // The first attempt only: putting the installed folders back has to work.
            bool failed = false;
            const Faults faults([&](std::string_view operation, const fs::path& path) {
                if (operation == "rename" && path == from && !failed) {
                    failed = true;
                    return Error(std::errc::no_space_on_device);
                }
                return std::error_code();
            });
            Unchanged(port, source, kBase, Status::kWriteFailed, Replacing());
            CHECK(failed);
            CHECK(port.Ready(build) == installed);
            CHECK(!installed || port.Holds(build, old));
        }
        // A scanner that holds the new folder for a moment only delays the installation.
        int attempts = 0;
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            return operation == "rename" && path == moved.front() && ++attempts < 3 ? Error(std::errc::permission_denied) : std::error_code();
        });
        CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kInstalled));
        CHECK(attempts == 3);
        CHECK(port.Holds(build, fresh));
        CHECK(port.Clean());
    }
}

void BootImageFailure() {
    const Port port;
    const GameBuild &build = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const Files old = Marked(CompleteGame(build), "old");
    Install(port, build, old);
    const fs::path source = port.Source("game", CompleteGame(build)), newer = port.Source("update", UpdateAlone(update));
    InstallHooks failing = Replacing();
    failing.build_image = [](const fs::path&, const fs::path&) { return std::string("no such import"); };
    InstallHooks wrong = Replacing();
    wrong.build_image = [](const fs::path& app0, const fs::path& image) {
        MakeImage(app0, image);
        Write(image / "image.json", "{\"title_id\": \"CUSA19610\", \"app_ver\": \"01.00\", \"eboot_sha256\": \"" + std::string(64, '0') + "\"}");
        return std::string();
    };
    InstallHooks half = Replacing();
    half.build_image = [](const fs::path& app0, const fs::path& image) {
        MakeImage(app0, image);
        Remove(image / "boot.bin");
        return std::string();
    };
    InstallHooks real = Replacing();
    real.build_image = BuildBootImage; // refuses the made-up executable
    for (const InstallHooks& hooks : {failing, wrong, half, real}) {
        const InstallResult result = Unchanged(port, source, kBase, Status::kPrepareFailed, hooks);
        CHECK(Says(result, "Could not prepare the game"));
        Unchanged(port, newer, kUpdate, Status::kPrepareFailed, hooks);
    }
    CHECK(port.Holds(build, old));
}

void Recovery() {
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files old = Marked(CompleteGame(build), "old"), fresh = Marked(CompleteGame(build), "new");
    const auto beside = [](const fs::path& folder, const char* suffix) { return folder.parent_path() / (Utf8(folder.filename()) + suffix); };

    // What an installation leaves when it stops at each step, and the version that has to be there afterwards.
    enum class Step { kCopying, kOldAside, kNewGame, kOldImageAside, kSwapped, kNewDamaged, kFirstGame };
    const std::pair<Step, const Files&> steps[] = {
        {Step::kCopying, old},   {Step::kOldAside, old},   {Step::kNewGame, fresh}, {Step::kOldImageAside, fresh},
        {Step::kSwapped, fresh}, {Step::kNewDamaged, old}, {Step::kFirstGame, fresh}};
    for (const auto& [step, expected] : steps) {
        for (const bool by_installer : {false, true}) {
            const Port port, donor;
            const GamePaths paths = port.Paths(build), made = donor.Paths(build);
            if (step != Step::kFirstGame) {
                Install(port, build, old);
            }
            Install(donor, build, fresh);
            fs::create_directories(port.roots().prepared);
            fs::create_directories(port.roots().image);
            const fs::path app0_stage = beside(paths.app0, ".install-temp"), app0_backup = beside(paths.app0, ".install-backup");
            const fs::path image_stage = beside(paths.image_dir, ".install-temp"), image_backup = beside(paths.image_dir, ".install-backup");
            fs::rename(made.app0, app0_stage);
            if (step != Step::kNewDamaged) {
                fs::rename(made.image_dir, image_stage);
            }
            if (step == Step::kCopying) {
                Remove(app0_stage / "ROBO_US.CPK");
                Remove(image_stage);
                Write(beside(paths.app0, ".install-update") / "eboot.bin", "half");
            } else if (step == Step::kFirstGame) {
                fs::rename(app0_stage, paths.app0);
            } else {
                fs::rename(paths.app0, app0_backup);
                if (step != Step::kOldAside) {
                    fs::rename(app0_stage, paths.app0);
                }
                if (step == Step::kNewDamaged) {
                    Remove(paths.app0 / "eboot.bin");
                }
                if (step == Step::kOldImageAside || step == Step::kSwapped) {
                    fs::rename(paths.image_dir, image_backup);
                }
                if (step == Step::kSwapped) {
                    fs::rename(image_stage, paths.image_dir);
                }
            }
            CHECK(!port.Leftover().empty());
            if (by_installer) {
                CHECK(Expect(port.Install(port.Source("again", expected), kBase), Status::kUpToDate));
            } else {
                CHECK(FinishInterruptedInstalls(port.roots(), All()));
                CHECK(!FinishInterruptedInstalls(port.roots(), All()));
            }
            CHECK(port.Holds(build, expected));
            CHECK(port.Active() == "CUSA19610-1.00");
            CHECK(port.Clean());
            CHECK(port.UserFilesIntact());
        }
    }

    // While another installer holds the lock, its folders are not recovered under it.
    const Port port;
    Install(port, build, old);
    const fs::path staged = beside(port.Paths(build).app0, ".install-temp");
    Write(staged / "eboot.bin", "being written");
    {
        const FileLock lock(port.folder() / "game" / kInstallLockFile);
        CHECK(lock.held());
        CHECK(!FinishInterruptedInstalls(port.roots(), All()));
        CHECK(Read(staged / "eboot.bin") == "being written");
    }
    CHECK(FinishInterruptedInstalls(port.roots(), All()));
    CHECK(!Exists(staged));
}

void Cleanup() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files old = Marked(CompleteGame(build), "old"), fresh = CompleteGame(build);
    Install(port, build, old);
    const fs::path source = port.Source("game", fresh), app0 = port.Paths(build).app0;
    const Files neighbours{{"notes.txt", "mine"}, {"CUSA19610-1.00 - copy/eboot.bin", "mine too"}, {"CUSA19610-1.00.old/x", "also mine"}};
    WriteTree(port.roots().prepared, neighbours);
    const fs::path stage = app0.parent_path() / "CUSA19610-1.00.install-temp", backup = app0.parent_path() / "CUSA19610-1.00.install-backup";

    // A leftover that cannot be deleted stops the installation before it starts.
    Write(stage / "eboot.bin", "left by an earlier run");
    {
        const Faults faults(FailOn("remove", "CUSA19610-1.00.install-temp", std::errc::permission_denied));
        CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kWriteFailed));
        CHECK(port.Holds(build, old));
    }
    Remove(stage);
    WriteTree(backup, old);
    {
        const Faults faults(FailOn("remove", "CUSA19610-1.00.install-backup", std::errc::permission_denied));
        const InstallResult result = port.Install(source, kBase, Replacing());
        CHECK(Expect(result, Status::kWriteFailed));
        CHECK(Has(result.detail, "still in use"));
        CHECK(ReadTree(backup) == old);
        CHECK(port.Holds(build, old));
    }
    CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kInstalled));
    CHECK(port.Holds(build, fresh));
    CHECK(port.Clean());
    for (const auto& [name, contents] : neighbours) {
        CHECK(Read(port.roots().prepared / name) == contents);
    }
}

void ForeignFolders() {
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.01");
    const Files photos{{"photos/cat.jpg", "a cat"}, {"notes.txt", "mine"}};
    for (const bool image : {false, true}) {
        const Port port;
        const auto target = [&](const GameBuild& build) { return image ? port.Paths(build).image_dir : port.Paths(build).app0; };
        WriteTree(target(base), photos);
        const auto kept = [&](const GameBuild& build) { return ReadTree(target(build).parent_path() / (std::string(build.folder) + ".kept-files")); };
        const InstallResult result = port.Install(port.Source("game", CompleteGame(base)), kBase, Replacing());
        CHECK(Expect(result, Status::kInstalled) && port.Holds(base, CompleteGame(base)));
        CHECK(Says(result, "Files that are not part of the game were kept in game/"));
        CHECK(kept(base) == photos);

        WriteTree(target(update), photos);
        CHECK(Expect(port.Install(port.Source("update", UpdateAlone(update)), kUpdate), Status::kInstalled));
        CHECK(port.Ready(update) && kept(update) == photos && port.Clean());
    }
}

// ------------------------------------------------------------ mixed versions ---

fs::path RealImages() {
    const char* named = std::getenv("TSR_TEST_IMAGES");
    return named && *named ? PathFromUtf8(named) : PathFromUtf8(TSR_SOURCE_DIR) / "cache" / "test-images";
}

std::string ModuleFile(size_t module) { return std::string("sce_module/") + kBundledModules[module]; }

void ModuleTable() {
    using Keys = std::set<std::string>;
    std::map<std::string, Keys> groups;
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(build.modules.size() == std::size(kBundledModules));
        const GameBuild* base = BaseBuildOf(build, SupportedBuilds());
        std::string group;
        for (size_t i = 0; i < build.modules.size(); ++i) {
            const std::string_view sha256 = build.modules[i];
            CHECK(sha256.size() == 64 && sha256.find_first_not_of("0123456789abcdef") == std::string_view::npos);
            const GameBuild& made_up = Build(BuildKey(build));
            const std::string module = ModuleFor(sha256);
            const FileIdentity own = IdentifyModule({reinterpret_cast<const uint8_t*>(module.data()), module.size()}, i, &made_up,
                                                    made_up.title_id, All());
            CHECK(own.kind == FileKind::kOfficial && own.build == &made_up);
            CHECK(Has(BuildsWithModule(i, sha256), build.label));
            CHECK(BuildsWithModule((i + 1) % build.modules.size(), sha256).empty());
            CHECK(!base || build.update_modules == (sha256 != base->modules[i]));
            group += sha256;
        }
        groups[group].insert(BuildKey(build));
    }
    std::set<Keys> shared;
    for (const auto& [group, keys] : groups) {
        shared.insert(keys);
    }
    CHECK((shared == std::set<Keys>{Keys{"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19620-1.00", "CUSA19620-1.01", "CUSA10602-1.03"},
                                    Keys{"CUSA19610-1.02", "CUSA10602-1.04"}, Keys{"CUSA10602-1.00"}, Keys{"CUSA18093-1.00"}}));

    // The reports of the real boot images list the modules they were linked from.
    size_t compared = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string report = Read(RealImages() / BuildKey(build) / "image.json");
        if (JsonString(report, "eboot_sha256") != build.eboot_sha256) {
            continue;
        }
        ++compared;
        for (const char* sha256 : build.modules) {
            CHECK(Has(report, "\"" + std::string(sha256) + "\""));
        }
    }
    if (compared != SupportedBuilds().size()) {
        Skip("the modules of " + std::to_string(SupportedBuilds().size() - compared) + " real boot images (TSR_TEST_IMAGES)");
    }
}

void ModuleCombinations() {
    size_t accepted = 0, refused = 0;
    for (const GameBuild& build : All()) {
        const TempFolder temp;
        const Files own = ModulesOf(build);
        WriteTree(temp.path(), CompleteGame(build));
        for (const GameBuild& other : All()) {
            for (size_t i = 0; i < std::size(kBundledModules); ++i) {
                const std::string name = ModuleFile(i), contents = ModulesOf(other).at(name);
                Write(temp.path() / name, contents);
                const GameCheck check = CheckGameTree(temp.path(), All());
                CHECK(check.build == &build);
                if (contents == own.at(name)) {
                    ++accepted;
                    CHECK(check.state == GameFileState::kValid && check.detail.empty() && !check.foreign);
                } else {
                    ++refused;
                    CHECK(check.state == GameFileState::kDifferentVersion);
                    CHECK(check.file == name);
                    CHECK(check.foreign && std::string_view(check.foreign->modules[i]) == other.modules[i]);
                    CHECK(Has(check.detail, Sha256(contents)));
                }
                Write(temp.path() / name, own.at(name));
            }
        }
    }
    CHECK(accepted == 31 * std::size(kBundledModules));
    CHECK(refused == 50 * std::size(kBundledModules));
}

void CorrectModules() {
    const auto installed = [](const Port& port, const GameBuild& build) {
        const GameCheck check = CheckGameFiles(port.Paths(build), All());
        CHECK(check.state == GameFileState::kValid && check.build == &build);
        CHECK(check.detail.empty() && check.file.empty() && MixedFilesText(check).empty());
        for (const auto& [name, contents] : ModulesOf(build)) {
            CHECK(Read(port.Paths(build).app0 / name) == contents);
        }
    };
    for (const GameBuild& build : All()) {
        for (const InstallSource source : {InstallSource::kFolder, InstallSource::kPackage}) {
            const Port port;
            const GameBuild* base = BaseBuildOf(build, All());
            if (base) {
                Install(port, *base, CompleteGame(*base));
            }
            const Files files = base ? UpdateAlone(build) : CompleteGame(build);
            fs::path path = port.temp() / "player" / "game.pkg";
            if (source == InstallSource::kFolder) {
                path = port.Source("game", files);
            } else {
                Write(path, FakePackage(files));
            }
            CHECK(Expect(port.Install(path, base ? kUpdate : kBase, {}, source), Status::kInstalled));
            installed(port, build);
            if (base) {
                installed(port, *base);
            }
        }
    }
}

void SharedModules() {
    for (const char* key : {"CUSA19610-1.01", "CUSA19620-1.01"}) {
        const GameBuild &update = Build(key), &base = *BaseBuildOf(update, All());
        const Files alone = UpdateAlone(update);
        CHECK(!alone.contains(ModuleFile(0)));
        for (const Files& files : {alone, Overlay(alone, ModulesOf(base))}) {
            const Port port;
            Install(port, base, CompleteGame(base));
            CHECK(Expect(port.Install(port.Source("update", files), kUpdate), Status::kInstalled));
            CHECK(port.Holds(update, CompleteGame(update)));
            CHECK(CheckGameFiles(port.Paths(update), All()).detail.empty());
        }
    }
    const std::pair<const char*, const char*> regions[] = {
        {"CUSA19620-1.00", "CUSA19610-1.00"}, {"CUSA10602-1.03", "CUSA19620-1.01"}, {"CUSA10602-1.04", "CUSA19610-1.02"}};
    for (const auto& [key, other] : regions) {
        const GameBuild& build = Build(key);
        const Port port;
        CHECK(Expect(port.Install(port.Source("game", Overlay(CompleteGame(build), ModulesOf(Build(other)))), kBase), Status::kInstalled));
        CHECK(port.Holds(build, CompleteGame(build)));
        CHECK(CheckGameFiles(port.Paths(build), All()).detail.empty());
    }
}

void MixedModules() {
    const struct {
        const char *game, *modules, *from;
    } cases[] = {{"CUSA19610-1.02", "CUSA19610-1.00", "CUSA19610 1.00 USA"},   {"CUSA19610-1.00", "CUSA19610-1.02", "CUSA19610 1.02 USA"},
                 {"CUSA19610-1.01", "CUSA19610-1.02", "CUSA19610 1.02 USA"},   {"CUSA19620-1.01", "CUSA19610-1.02", "CUSA19610 1.02 USA"},
                 {"CUSA10602-1.03", "CUSA10602-1.00", "CUSA10602 1.00 Japan"}, {"CUSA10602-1.04", "CUSA10602-1.03", "CUSA10602 1.03 Japan"},
                 {"CUSA18093-1.00", "CUSA10602-1.00", "CUSA10602 1.00 Japan"}};
    for (const auto& mix : cases) {
        const GameBuild& build = Build(mix.game);
        const Files game = CompleteGame(build), old = Marked(game, "old");
        const Port port;
        Install(port, build, old);
        const fs::path source = port.Source("game", Overlay(game, ModulesOf(Build(mix.modules))));
        const InstallResult result = Unchanged(port, source, kBase, Status::kMixedFiles, Replacing());
        CHECK(result.file == ModuleFile(0));
        CHECK(Says(result, "Files of different versions"));
        CHECK(Says(result, "sce_module/libc.prx is from " + std::string(mix.from) + ", but param.sfo names " + build.label + "."));
        CHECK(Has(result.detail, Build(mix.modules).modules[0]));
        CHECK(port.Holds(build, old));
        // Its own modules are all that was wrong.
        WriteTree(source, ModulesOf(build));
        CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kInstalled));
        CHECK(port.Holds(build, game));
    }
}

void MixedExecutables() {
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const Files older = CompleteGame(base), newer = CompleteGame(update);
    const struct {
        Files files;
        std::string file;
        const GameBuild &from, &named;
    } cases[] = {
        {Overlay(older, {{"eboot.bin", Executable(update)}}), "eboot.bin", update, base},
        {Overlay(newer, {{"eboot.bin", Executable(base)}}), "eboot.bin", base, update},
        {Overlay(newer, ModulesOf(base)), ModuleFile(0), base, update},
        {Overlay(older, ModulesOf(update)), ModuleFile(0), update, base},
    };
    const Port port;
    Install(port, base, Marked(older, "old"));
    for (const auto& mix : cases) {
        const InstallResult result = Unchanged(port, port.Source("mixed", mix.files), kBase, Status::kMixedFiles, Replacing());
        CHECK(result.file == mix.file);
        CHECK(Says(result, mix.file + " is from " + mix.from.label + ", but param.sfo names " + mix.named.label + "."));
        CHECK(port.Holds(base, Marked(older, "old")));
        Remove(port.temp() / "player");
    }
}

void MixedUpdateFolders() {
    for (const GameBuild& update : All()) {
        const GameBuild* base = BaseBuildOf(update, All());
        if (!base) {
            continue;
        }
        const Files alone = UpdateAlone(update), foreign = ModulesOf(update.update_modules ? *base : Build("CUSA19610-1.02"));
        const Port port;
        Install(port, *base, CompleteGame(*base));
        for (const auto& [name, contents] : foreign) {
            const InstallResult result =
                Unchanged(port, port.Source("update", Overlay(alone, {{name, contents}})), kUpdate, Status::kMixedFiles);
            CHECK(result.file == name);
            CHECK(Says(result, name + " is from "));
            CHECK(Says(result, std::string("but param.sfo names ") + update.label));
            CHECK(!port.Installed(update));
            Remove(port.temp() / "player");
        }
        CHECK(Expect(port.Install(port.Source("update", alone), kUpdate), Status::kInstalled));
        CHECK(port.Holds(update, CompleteGame(update)));
    }
}

void PartlyConsolidated() {
    for (const GameBuild& update : All()) {
        const GameBuild* base = BaseBuildOf(update, All());
        if (!base) {
            continue;
        }
        const Files older = CompleteGame(*base), alone = UpdateAlone(update);
        const Port port;
        Install(port, *base, older);
        for (const auto& [name, contents] : alone) {
            if (name == "sce_sys/changeinfo/changeinfo.xml") {
                continue;
            }
            const bool added = !older.contains(name);
            const fs::path source = port.Source("one file short", Overlay(older, Without(alone, name)));
            const InstallResult result = Unchanged(port, source, kBase, added ? Status::kIncomplete : Status::kMixedFiles);
            CHECK(result.file == (name == "sce_sys/param.sfo" ? "eboot.bin" : name));
            CHECK(!port.Installed(update));
            Write(source / name, contents);
            CHECK(CheckGameTree(source, All()).state == GameFileState::kValid);
            Remove(source);
        }
    }
}

void DamagedModules() {
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const Port port;
    Install(port, base, Marked(CompleteGame(base), "old"));
    const std::string unknown = SelfFile("a module no table names");
    for (const bool alone : {true, false}) {
        const Files files = alone ? UpdateAlone(update) : CompleteGame(update);
        const fs::path source = port.Source("update", files);
        for (size_t i = 0; i < std::size(kBundledModules); ++i) {
            const std::string name = ModuleFile(i), own = files.at(name);
            Remove(source / name);
            CHECK(Unchanged(port, source, kUpdate, Status::kIncomplete).file == name);
            const std::pair<std::string, Status> damages[] = {{"", Status::kIncomplete},
                                                              {own.substr(0, own.size() - 1), Status::kReadFailed},
                                                              {own.substr(0, 40), Status::kReadFailed},
                                                              {unknown.substr(0, unknown.size() - 1), Status::kReadFailed},
                                                              {std::string(own.size(), '\0'), Status::kReadFailed}};
            for (const auto& [contents, status] : damages) {
                Write(source / name, contents);
                const InstallResult result = Unchanged(port, source, kUpdate, status);
                CHECK(result.file == name);
                CHECK(Says(result, name + (status == Status::kReadFailed ? " is damaged" : " is missing")));
            }
            Write(source / name, own);
        }
        CHECK(!port.Installed(update));
        Remove(source);
    }

    // A whole module no table names proves nothing wrong: it is accepted, and the log names it.
    const std::string name = ModuleFile(1);
    const Files game = Overlay(CompleteGame(update), {{name, unknown}});
    CHECK(Expect(port.Install(port.Source("unknown module", game), kBase), Status::kInstalled));
    CHECK(port.Holds(update, game));
    CHECK(Has(CheckGameFiles(port.Paths(update), All()).detail, name + " is not the known one of CUSA19610 1.02 USA: SHA-256 " + Sha256(unknown)));
    Write(port.Paths(update).app0 / name, unknown.substr(0, unknown.size() - 1));
    const GameCheck cut = CheckGameFiles(port.Paths(update), All());
    CHECK(cut.state == GameFileState::kReadError && cut.file == name);
}

void MixedPackages() {
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const Files old = Marked(CompleteGame(base), "old"), alone = UpdateAlone(update);
    Files bare = alone;
    for (const auto& [name, contents] : ModulesOf(update)) {
        bare.erase(name);
    }
    const Port port;
    Install(port, base, old);
    const fs::path package = port.temp() / "player" / "game.pkg";
    const struct {
        Files files;
        PackageKind kind;
        Status status;
    } cases[] = {{Overlay(alone, ModulesOf(base)), kUpdate, Status::kMixedFiles},
                 {bare, kUpdate, Status::kMixedFiles},
                 {Overlay(CompleteGame(base), ModulesOf(update)), kBase, Status::kMixedFiles},
                 {Overlay(alone, {{ModuleFile(2), "cut"}}), kUpdate, Status::kReadFailed}};
    for (const auto& mix : cases) {
        Write(package, FakePackage(mix.files));
        const InstallResult result = port.InstallPackage(package, mix.kind, Replacing());
        CHECK(Expect(result, mix.status));
        CHECK(Has(result.detail, mix.status == Status::kMixedFiles ? ModuleFile(0) + " is the one of " : ModuleFile(2) + " is damaged"));
        CHECK(mix.status != Status::kMixedFiles || Says(result, "The package mixes files of different versions of the game."));
        CHECK(!port.Installed(update));
        CHECK(port.Holds(base, old));
        CHECK(port.UserFilesIntact());
        CHECK(port.Clean());
    }
    Write(package, FakePackage(alone));
    CHECK(Expect(port.InstallPackage(package, kUpdate), Status::kInstalled));
    CHECK(port.Holds(update, Overlay(old, alone)));
}

void MixedInstallation() {
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const Port port;
    Install(port, base, CompleteGame(base));
    Install(port, update, CompleteGame(update));
    WriteTree(port.Paths(update).app0, ModulesOf(base));
    const GameCheck check = CheckGameFiles(port.Paths(update), All());
    CHECK(check.state == GameFileState::kDifferentVersion && check.build == &update && check.foreign == &base);
    CHECK(MixedFilesText(check) == "sce_module/libc.prx is from CUSA19610 1.00 USA, but param.sfo names CUSA19610 1.02 USA.");
    CHECK(!port.Ready(update));
    CHECK(!ActivateInstalledBuild(port.roots(), update, All()));
    CHECK(port.Ready(base));

    // It does not count as already installed, so the same update repairs it.
    const fs::path source = port.Source("update", UpdateAlone(update));
    CHECK(Expect(port.Install(source, kUpdate), Status::kInstalled));
    CHECK(port.Holds(update, CompleteGame(update)));

    WriteTree(port.Paths(base).app0, ModulesOf(update));
    CHECK(!port.Ready(base));
    const InstallResult refused = Unchanged(port, source, kUpdate, Status::kUpdateNeedsBase, Replacing());
    CHECK(Has(refused.detail, "sce_module/libc.prx is the one of CUSA19610 1.02 USA"));
}

// Which modules the other packaging of the European update ships is not known, so none is called foreign to it.
void AlternatePackaging() {
    const GameBuild& update = Build("CUSA19620-1.01");
    const Files other = ModulesOf(Build("CUSA19610-1.02"));
    const Files game = Overlay(CompleteGame(update), {{"eboot.bin", ExecutableFor(RealBuild(update).alternate_eboots[0])}});
    const Port port;
    const fs::path source = port.Source("game", Overlay(game, other));
    CHECK(Expect(port.Install(source, kBase), Status::kInstalled));
    CHECK(port.Holds(update, Overlay(game, other)));
    CHECK(Has(CheckGameFiles(port.Paths(update), All()).detail, "sce_module/libc.prx is not the known one of CUSA19620 1.01 Europe"));
    Write(source / ModuleFile(0), "cut");
    CHECK(Unchanged(port, source, kBase, Status::kReadFailed, Replacing()).file == ModuleFile(0));

    WriteTree(source, Overlay(CompleteGame(update), other));
    Unchanged(port, source, kBase, Status::kMixedFiles, Replacing());
}

// The module fingerprints alone tell these folders apart: without them the same mix installs.
void WithoutModuleTable() {
    const GameBuild& update = Build("CUSA19610-1.02");
    const Files mixed = Overlay(CompleteGame(update), ModulesOf(Build("CUSA19610-1.00")));
    const Port port;
    const fs::path source = port.Source("mixed", mixed);
    Unchanged(port, source, kBase, Status::kMixedFiles);
    std::vector<GameBuild> unaware(All().begin(), All().end());
    for (GameBuild& build : unaware) {
        build.modules = {};
    }
    InstallHooks hooks;
    hooks.build_image = MakeImage;
    CHECK(Expect(InstallFromFolder(source, port.roots(), hooks, unaware), Status::kInstalled));
    CHECK(ReadTree(port.Paths(update).app0).at(ModuleFile(0)) == mixed.at(ModuleFile(0)));
    CHECK(!port.Ready(update));
}

// ---------------------------------------------------------------- long paths ---

constexpr size_t kPathLengths[] = {259, 260, 261, 320};

fs::path Beside(const fs::path& folder, const char* suffix) { return folder.parent_path() / (Utf8(folder.filename()) + suffix); }

// The rule the installer uses against what this program can really open.
void PathsTheGameCanOpen() {
    const TempFolder temp;
    for (const size_t length : kPathLengths) {
        const fs::path file = OfLength(temp.path(), length, "folder");
        Write(file, "x");
        CHECK(file.native().size() == length);
        const std::ifstream opened(file);
        CHECK(installfs::OpensWithoutPrefix(file) == opened.is_open());
        CHECK(installfs::OpensWithoutPrefix(file) || length > 259);
        CHECK(installfs::FullName(file) == file);
        CHECK(Read(file) == "x");
    }
}

void SourceLengths() {
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files game = CompleteGame(build);
    for (const fs::path& word : {fs::path("game"), fs::path("My  Game (dump)"), PathFromUtf8("十三機兵 防衛圏 édition")}) {
        const Port port;
        Install(port, build, Marked(game, "old"));
        for (const size_t length : kPathLengths) {
            const fs::path source = OfLength(port.temp() / "player", length, word);
            WriteTree(source, game);
            CHECK(source.native().size() == length);
            const Snapshot before = Take(source);
            const InstallResult result = port.Install(PathFromUtf8(Utf8(source)), kBase, Replacing());
            CHECK(Expect(result, Status::kInstalled));
            CHECK(result.files == game.size());
            CHECK(port.Holds(build, game));
            CHECK(Take(source) == before);
            CHECK(port.Clean());
            std::string marker = Read(port.Paths(build).app0 / kPreparedMarker);
            for (size_t at = 0; (at = marker.find("\\\\", at)) != std::string::npos; ++at) {
                marker.erase(at, 1);
            }
            CHECK(Has(marker, "\"" + Utf8(source) + "\""));

            Write(source / "sce_module" / "libc.prx", "cut");
            CHECK(Unchanged(port, source, kBase, Status::kReadFailed, Replacing()).file == "sce_module/libc.prx");
            Remove(port.temp() / "player");
        }
    }
}

void DestinationLengths() {
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.01");
    for (const size_t length : kPathLengths) {
        const Port port(LongestPath{length});
        const fs::path source = port.Source("game", CompleteGame(base)), package = port.temp() / "packages" / "game.pkg";
        Write(package, FakePackage(CompleteGame(base)));
        const fs::path longest = LongestGameFile(port.Paths(base).app0);
        CHECK(longest.native().size() == length);
        if (!installfs::OpensWithoutPrefix(longest)) {
            CHECK(length > 259);
            const InstallResult refused = Unchanged(port, source, kBase, Status::kPathTooLong);
            CHECK(Says(refused, "The port's folder path is too long"));
            CHECK(Says(refused, "shorter path"));
            CHECK(Expect(port.InstallPackage(package, kBase), Status::kPathTooLong));
            CHECK(!port.Installed(base));
            CHECK(port.UserFilesIntact());
            CHECK(port.Clean());
            continue;
        }
        CHECK(Expect(port.InstallPackage(package, kBase), Status::kInstalled));
        CHECK(port.Holds(base, CompleteGame(base)));
        CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kInstalled));
        CHECK(port.Holds(base, CompleteGame(base)));
        CHECK(Expect(port.Install(port.Source("update", UpdateAlone(update)), kUpdate), Status::kInstalled));
        CHECK(port.Holds(update, CompleteGame(update)));
        CHECK(port.UserFilesIntact());
        CHECK(port.Clean());
    }
}

// The installed files fit in 259 characters; the staging and backup folders beside them do not.
void LongTemporaryNames() {
    const Port port(LongestPath{259});
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const Files old = Marked(CompleteGame(base), "old"), fresh = Marked(CompleteGame(base), "new");
    const GamePaths paths = port.Paths(base);
    const fs::path stage = Beside(paths.app0, ".install-temp"), backup = Beside(paths.app0, ".install-backup");
    CHECK(LongestGameFile(stage).native().size() > 259);
    Install(port, base, old);
    const fs::path source = port.Source("game", fresh), newer = port.Source("update", UpdateAlone(update));

    for (const char* phase : {"Copying game files...", "Verifying game files..."}) {
        Unchanged(port, source, kBase, Status::kCancelled, CancelIn(phase));
        CHECK(port.Holds(base, old));
    }
    {
        const Faults faults(FailOn("write", kBundledModules[2], std::errc::io_error));
        Unchanged(port, source, kBase, Status::kWriteFailed, Replacing());
    }
    for (const fs::path& from : {stage, Beside(paths.image_dir, ".install-temp")}) {
        bool failed = false;
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            if (operation != "rename" || path != from || failed) {
                return std::error_code();
            }
            failed = true;
            return Error(std::errc::no_space_on_device);
        });
        Unchanged(port, source, kBase, Status::kWriteFailed, Replacing());
        CHECK(failed);
        CHECK(port.Holds(base, old));
    }

    fs::rename(Long(paths.app0), Long(backup));
    WriteTree(stage, {{"eboot.bin", "half"}, {ModuleFile(2), "half"}});
    CHECK(FinishInterruptedInstalls(port.roots(), All()));
    CHECK(port.Holds(base, old));
    CHECK(port.Clean());

    CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kInstalled));
    CHECK(port.Holds(base, fresh));
    CHECK(Expect(port.Install(newer, kUpdate), Status::kInstalled));
    CHECK(port.Holds(update, Overlay(fresh, UpdateAlone(update))));
    CHECK(RemoveInstalledUpdate(port.roots(), update, All()).ok());
    CHECK(!port.Installed(update));
    CHECK(port.Holds(base, fresh));
    CHECK(port.UserFilesIntact());
    CHECK(port.Clean());
}

// -------------------------------------------------------- after a failure ---

void UnexpectedErrors() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files old = Marked(CompleteGame(build), "old");
    Install(port, build, old);
    const fs::path source = port.Source("game", CompleteGame(build)), package = port.temp() / "packages" / "game.pkg";
    Write(package, FakePackage(CompleteGame(build)));
    for (size_t stop = 0; stop + 1 < kFolderPhases.size(); ++stop) {
        size_t phase = 0;
        InstallHooks hooks = Replacing();
        hooks.phase = [&](const char*) {
            if (phase++ == stop) {
                throw std::runtime_error("made-up error");
            }
        };
        const InstallResult result = Unchanged(port, source, kBase, Status::kUnexpected, hooks);
        CHECK(!result.ok());
        CHECK(Has(result.detail, "made-up error"));
        CHECK(Says(result, "Could not install the game"));
        CHECK(port.Holds(build, old));
    }
    InstallHooks broken = Replacing();
    broken.build_image = [](const fs::path&, const fs::path&) -> std::string { throw std::bad_alloc(); };
    CHECK(Expect(port.InstallPackage(package, kBase, broken), Status::kUnexpected));
    CHECK(port.Holds(build, old));
    CHECK(port.Clean());

    for (const auto& [from, path] : {std::pair(InstallSource::kFolder, source), std::pair(InstallSource::kPackage, package)}) {
        trg::Task task;
        const auto outcome = std::make_shared<InstallResult>();
        CHECK(StartInstallTask(task, {from, kBase}, path, port.roots(), broken, outcome, All()));
        CHECK(WaitFor([&] { return !task.running(); }));
        std::string error;
        CHECK(task.Finish(&error) == trg::Task::State::kFailed);
        CHECK(error == "Could not install the game");
        CHECK(Expect(*outcome, Status::kUnexpected));
        CHECK(outcome->source == from);
        CHECK(port.Holds(build, old));
        CHECK(port.Clean());
    }
    CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kInstalled));
    CHECK(port.Holds(build, CompleteGame(build)));
}

void LockReleased() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const fs::path lock_file = port.folder() / "game" / kInstallLockFile;
    const auto released = [&] {
        if (Exists(lock_file)) {
            return false;
        }
        const bool held = FileLock(lock_file).held();
        return held && !Exists(lock_file);
    };
    CHECK(released());
    Install(port, base, CompleteGame(base));
    const fs::path source = port.Source("game", CompleteGame(base)), package = port.temp() / "packages" / "game.pkg";
    const fs::path mixed = port.Source("mixed", Overlay(CompleteGame(update), ModulesOf(base)));
    Write(package, FakePackage(CompleteGame(base)));
    InstallHooks unprepared = Replacing(), broken = Replacing();
    unprepared.build_image = [](const fs::path&, const fs::path&) { return std::string("made-up failure"); };
    broken.build_image = [](const fs::path&, const fs::path&) -> std::string { throw std::runtime_error("made-up error"); };
    const struct {
        fs::path path;
        InstallHooks hooks;
        Status status;
        Status packaged = Status::kNotPackage;
    } runs[] = {{port.temp() / "nowhere", Replacing(), Status::kNotGameFolder, Status::kReadFailed},
                {mixed, Replacing(), Status::kMixedFiles},
                {source, CancelIn("Copying game files..."), Status::kCancelled},
                {source, unprepared, Status::kPrepareFailed},
                {source, broken, Status::kUnexpected},
                {source, {}, Status::kUpToDate},
                {source, Replacing(), Status::kInstalled}};
    for (const auto& run : runs) {
        CHECK(Expect(port.Install(run.path, kBase, run.hooks), run.status));
        CHECK(released());
        CHECK(Expect(port.InstallPackage(run.path, kBase, run.hooks), run.packaged));
        CHECK(released());
    }
    for (const auto& [hooks, status] : {std::pair(unprepared, Status::kPrepareFailed), std::pair(broken, Status::kUnexpected),
                                        std::pair(CancelIn("Unpacking the game files..."), Status::kCancelled)}) {
        CHECK(Expect(port.InstallPackage(package, kBase, hooks), status));
        CHECK(released());
    }
    {
        const Faults faults(FailOn("write", "eboot.bin", std::errc::io_error));
        CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kWriteFailed));
        CHECK(released());
    }
    {
        const FileLock lock(lock_file);
        CHECK(lock.held());
        CHECK(!released());
        CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kBusy));
    }
    CHECK(released());
    // Left by a program that ended without deleting it.
    Write(lock_file, "");
    CHECK(Expect(port.Install(source, kBase, Replacing()), Status::kInstalled));
    CHECK(released());
    CHECK(port.Clean());
}

// The swap was interrupted and the new game turns out to mix versions: the one that was moved aside comes back.
void RecoveryFromMixedGame() {
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const Files old = Marked(CompleteGame(update), "old"), fresh = Marked(CompleteGame(update), "new");
    for (const bool mixed : {true, false}) {
        for (const bool by_installer : {false, true}) {
            const Port port, donor;
            Install(port, update, old);
            Install(donor, update, fresh);
            const GamePaths paths = port.Paths(update), made = donor.Paths(update);
            if (mixed) {
                WriteTree(made.app0, ModulesOf(base));
            }
            fs::rename(paths.app0, Beside(paths.app0, ".install-backup"));
            fs::rename(made.app0, paths.app0);
            fs::rename(made.image_dir, Beside(paths.image_dir, ".install-temp"));
            const Files& expected = mixed ? old : fresh;
            if (by_installer) {
                CHECK(Expect(port.Install(port.Source("again", expected), kBase), Status::kUpToDate));
            } else {
                CHECK(FinishInterruptedInstalls(port.roots(), All()));
            }
            CHECK(port.Holds(update, expected));
            CHECK(port.UserFilesIntact());
            CHECK(port.Clean());
        }
    }
}

// -------------------------------------------------------------- regressions ---

void PackageFlow() {
    const std::vector<std::string> base_phases = {"Checking the package...", "Unpacking the game files...", "Checking the game files...",
                                                  "Preparing the game...",   "Verifying the installation...", "Finishing..."};
    std::vector<std::string> update_phases = base_phases;
    update_phases[1] = "Unpacking the update...";
    update_phases.insert(update_phases.begin() + 2, "Copying the game files...");
    for (const GameBuild& build : All()) {
        const GameBuild* base = BaseBuildOf(build, All());
        const Port port;
        const fs::path package = port.temp() / "package" / "game.pkg";
        Write(package, FakePackage(base ? UpdateAlone(build) : CompleteGame(build)));
        const Snapshot original = Take(package.parent_path());
        const InstallResult wrong = port.InstallPackage(package, base ? kBase : kUpdate);
        CHECK(Expect(wrong, base ? Status::kExpectedBasePackage : Status::kExpectedUpdatePackage));
        CHECK(Says(wrong, base ? "This is an update package" : "This is the base game package"));
        if (base) {
            CHECK(Expect(port.InstallPackage(package, kUpdate), Status::kUpdateNeedsBase));
            Install(port, *base, CompleteGame(*base));
        }
        std::vector<std::string> phases;
        uint64_t last = 0, size = 0;
        InstallHooks hooks;
        hooks.phase = [&](const char* text) { phases.push_back(text); };
        hooks.progress = [&](uint64_t done, uint64_t total) {
            last = done;
            size = total;
            return true;
        };
        const InstallResult result = port.InstallPackage(package, base ? kUpdate : kBase, hooks);
        CHECK(Expect(result, Status::kInstalled));
        CHECK(result.source == InstallSource::kPackage);
        CHECK(result.build == &build);
        CHECK(phases == (base ? update_phases : base_phases));
        CHECK(size > 0 && last == size);
        CHECK(port.Holds(build, CompleteGame(build)));
        CHECK(!base || port.Holds(*base, CompleteGame(*base)));
        CHECK(Expect(port.InstallPackage(package, base ? kUpdate : kBase), Status::kUpToDate));
        CHECK(Take(package.parent_path()) == original);
        CHECK(port.UserFilesIntact());
        CHECK(port.Clean());
    }
}

void PackageRefusals() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02"), &european = Build("CUSA19620-1.01");
    const Files old = Marked(CompleteGame(base), "old");
    Install(port, base, old);
    const std::string whole = FakePackage(CompleteGame(base));
    const auto refused = [&](const std::string& contents, PackageKind kind, Status status, const InstallHooks& hooks) {
        const fs::path package = port.temp() / "player" / "game.pkg";
        Write(package, contents);
        const InstallResult result = port.InstallPackage(package, kind, hooks);
        CHECK(Expect(result, status));
        CHECK(port.Holds(base, old));
        CHECK(port.Clean());
        CHECK(port.UserFilesIntact());
        return result;
    };
    refused("not a package", kBase, Status::kNotPackage, Replacing());
    CHECK(Says(refused(whole.substr(0, whole.size() - 1), kBase, Status::kIncomplete, Replacing()), "The package is incomplete"));
    refused(FakePackage(UpdateAlone(european)), kUpdate, Status::kUpdateForOtherTitle, {});
    const InstallResult unknown =
        refused(FakePackage(Overlay(CompleteGame(base), {{"eboot.bin", "another executable"}})), kBase, Status::kUnsupportedBuild, Replacing());
    CHECK(Has(Joined(unknown.diagnostics), "source: package"));
    refused(whole, kBase, Status::kCancelled, CancelIn("Unpacking the game files..."));
    refused(FakePackage(UpdateAlone(update)), kUpdate, Status::kCancelled, CancelIn("Copying the game files..."));
    CHECK(!port.Installed(update));
    CHECK(Expect(port.InstallPackage(port.temp() / "player"), Status::kNotPackage));
    {
        const FileLock lock(port.folder() / "game" / kInstallLockFile);
        CHECK(Expect(port.InstallPackage(port.temp() / "player" / "game.pkg", kUpdate), Status::kBusy));
    }

    // Either source goes over what the other one installed.
    const fs::path package = port.temp() / "player" / "game.pkg";
    Write(package, FakePackage(UpdateAlone(update)));
    CHECK(Expect(port.InstallPackage(package, kUpdate), Status::kInstalled));
    CHECK(port.Holds(update, Overlay(old, UpdateAlone(update))));
    Write(package, whole);
    CHECK(Expect(port.InstallPackage(package, kBase, Replacing()), Status::kInstalled));
    CHECK(port.Holds(base, CompleteGame(base)));
    CHECK(Expect(port.Install(port.Source("update", UpdateAlone(update)), kUpdate, Replacing()), Status::kInstalled));
    CHECK(port.Holds(update, CompleteGame(update)));
}

const char* StatusName(Status status) {
    switch (status) {
    case Status::kInstalled: return "installed";
    case Status::kExpectedBasePackage: return "wants-base";
    case Status::kExpectedUpdatePackage: return "wants-update";
    case Status::kUpdateNeedsBase: return "needs-base";
    case Status::kIncomplete: return "incomplete";
    case Status::kUnknownExecutable: return "unknown";
    case Status::kReadFailed: return "damaged";
    default: return "other";
    }
}

// The same table has to come out of the Windows and the Linux build of this program.
void SameOnBothPlatforms() {
    constexpr char kExpected[] =
        "CUSA19610-1.00: installed wants-update incomplete unknown damaged\n"
        "CUSA19610-1.01: installed installed incomplete unknown damaged; alone wants-base needs-base\n"
        "CUSA19610-1.02: installed installed incomplete unknown damaged; alone wants-base needs-base\n"
        "CUSA19620-1.00: installed wants-update incomplete unknown damaged\n"
        "CUSA19620-1.01: installed installed incomplete unknown damaged; alone wants-base needs-base\n"
        "CUSA10602-1.00: installed wants-update incomplete unknown damaged\n"
        "CUSA10602-1.03: installed installed incomplete unknown damaged; alone wants-base needs-base\n"
        "CUSA10602-1.04: installed installed incomplete unknown damaged; alone wants-base needs-base\n"
        "CUSA18093-1.00: installed wants-update incomplete unknown damaged\n";
    std::string table;
    for (const GameBuild& build : All()) {
        const Files game = CompleteGame(build);
        const auto outcome = [](const Files& files, PackageKind kind) {
            const Port port;
            return std::string(" ") + StatusName(port.Install(port.Source("game", files), kind).status);
        };
        const std::string archive = build.regional_archive;
        table += BuildKey(build) + ":" + outcome(game, kBase) + outcome(game, kUpdate) + outcome(Without(game, "sce_discmap.plt"), kBase) +
                 outcome(Overlay(game, {{"eboot.bin", "x"}}), kBase) + outcome(Overlay(game, {{archive, "x"}}), kBase);
        if (IsUpdateBuild(build)) {
            table += "; alone" + outcome(UpdateAlone(build), kBase) + outcome(UpdateAlone(build), kUpdate);
        }
        table += "\n";
    }
    CHECK(table == kExpected);
    if (table != kExpected) {
        std::printf("%s", table.c_str());
    }
}

void Simultaneous() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const fs::path source = port.Source("game", CompleteGame(build));
    {
        const FileLock lock(port.folder() / "game" / kInstallLockFile);
        CHECK(lock.held());
        const InstallResult result = port.Install(source, kBase);
        CHECK(Expect(result, Status::kBusy));
        CHECK(Says(result, "Another installation is running"));
        CHECK(!port.Installed(build));
    }
    std::atomic<bool> building{false}, go_on{false};
    InstallHooks slow;
    slow.build_image = [&](const fs::path& app0, const fs::path& image) {
        building = true;
        WaitFor([&] { return go_on.load(); });
        return MakeImage(app0, image);
    };
    InstallResult first;
    std::thread worker([&] { first = port.Install(source, kBase, slow); });
    CHECK(WaitFor([&] { return building.load(); }));
    CHECK(Expect(port.Install(source, kBase), Status::kBusy));
    CHECK(!FinishInterruptedInstalls(port.roots(), All()));
    go_on = true;
    worker.join();
    CHECK(Expect(first, Status::kInstalled));
    CHECK(port.Holds(build, CompleteGame(build)));
    CHECK(port.Clean());
}

void BackgroundTask() {
    const Port port;
    const GameBuild& build = Build("CUSA19620-1.00");
    const Files game = CompleteGame(build);
    const fs::path source = port.Source("game", game);
    const InstallRequest request{InstallSource::kFolder, kBase};
    trg::Task task;
    std::atomic<bool> building{false}, go_on{false};
    InstallHooks slow = Replacing();
    slow.build_image = [&](const fs::path& app0, const fs::path& image) {
        building = true;
        WaitFor([&] { return go_on.load(); });
        return MakeImage(app0, image);
    };
    std::string copying;
    float copied = -1.0f;
    const Faults watch([&](std::string_view operation, const fs::path& path) {
        if (operation == "read" && path.filename() == "param.sfo") {
            copying = task.label();
            copied = task.fraction();
        }
        return std::error_code();
    });
    const auto outcome = std::make_shared<InstallResult>(), second = std::make_shared<InstallResult>();
    CHECK(StartInstallTask(task, request, source, port.roots(), slow, outcome, All()));
    CHECK(WaitFor([&] { return building.load(); }));
    CHECK(task.running());
    CHECK(task.label() == "Preparing game...");
    CHECK(task.fraction() < 0.0f);
    CHECK(!StartInstallTask(task, request, source, port.roots(), {}, second, All()));
    CHECK(task.Finish() == trg::Task::State::kIdle);
    go_on = true;
    CHECK(WaitFor([&] { return !task.running(); }));
    std::string error;
    CHECK(task.Finish(&error) == trg::Task::State::kDone);
    CHECK(error.empty());
    CHECK(Expect(*outcome, Status::kInstalled));
    CHECK(outcome->source == InstallSource::kFolder);
    CHECK(copying == "Copying game files...");
    CHECK(copied > 0.0f && copied < 1.0f);
    CHECK(port.Holds(build, game));

    building = go_on = false;
    CHECK(StartInstallTask(task, request, source, port.roots(), slow, outcome, All()));
    CHECK(WaitFor([&] { return building.load(); }));
    task.Cancel();
    go_on = true;
    CHECK(WaitFor([&] { return !task.running(); }));
    CHECK(task.Finish() == trg::Task::State::kCancelled);
    CHECK(Expect(*outcome, Status::kCancelled));
    CHECK(port.Holds(build, game));
    CHECK(port.Clean());

    CHECK(StartInstallTask(task, request, port.temp() / "nowhere", port.roots(), {}, outcome, All()));
    CHECK(WaitFor([&] { return !task.running(); }));
    CHECK(task.Finish(&error) == trg::Task::State::kFailed);
    CHECK(error == "Not a game folder");
}

void Messages() {
    std::set<std::string> texts;
    for (int status = 0; status <= static_cast<int>(Status::kUnexpected); ++status) {
        InstallResult result;
        result.status = static_cast<Status>(status);
        const InstallMessage package = DescribeInstall(result);
        CHECK(!package.title.empty() && !package.text.empty());
        if (result.status == Status::kNotPackage || result.status == Status::kUnsupportedPackage) {
            continue;
        }
        result.source = InstallSource::kFolder;
        const InstallMessage folder = DescribeInstall(result);
        const std::string text = folder.title + "\n" + folder.text;
        CHECK(!folder.title.empty() && !folder.text.empty());
        CHECK(!Has(text, "package") && !Has(text, "PKG") && !Has(text, "pkg"));
        CHECK(texts.insert(text).second);
    }
    CHECK(texts.size() == static_cast<size_t>(Status::kUnexpected) - 1);
}

void CounterProofs() {
    const Port port;
    const GameBuild& build = Build("CUSA19610-1.00");
    const Files game = CompleteGame(build);
    const auto noticed = [&](const std::function<void(const fs::path&)>& change) {
        const fs::path copy = port.Source("copy", game);
        const Snapshot before = Take(copy);
        const bool stable = Take(copy) == before;
        change(copy);
        const bool found = Take(copy) != before;
        Remove(copy);
        Remove(port.temp() / "linked");
        return stable && found;
    };
    CHECK(noticed([](const fs::path& copy) { Write(copy / "eboot.bin", "x"); }));
    CHECK(noticed([](const fs::path& copy) { Write(copy / "extra", ""); }));
    CHECK(noticed([](const fs::path& copy) { Remove(copy / "ROBO_US.CPK"); }));
    CHECK(noticed([](const fs::path& copy) {
        fs::last_write_time(copy / "ROBO_US.CPK", fs::last_write_time(copy / "ROBO_US.CPK") - std::chrono::hours(1));
    }));
    CHECK(noticed([](const fs::path& copy) { fs::permissions(copy / "eboot.bin", fs::perms::owner_read, fs::perm_options::replace); }));
    CHECK(noticed([&](const fs::path& copy) {
        installfs::FsError error;
        CHECK(installfs::HardLink(copy / "eboot.bin", port.temp() / "linked", error));
        CHECK(LinkedFiles(copy) == 1);
    }));

    CHECK(port.Clean());
    fs::create_directories(port.roots().prepared / "CUSA19610-1.00.install-temp");
    CHECK(!port.Leftover().empty());
    Remove(port.roots().prepared);

    Install(port, build, game);
    Write(port.Paths(build).app0 / "ROBO_US.CPK", "changed");
    CHECK(!port.Holds(build, game));
    Write(port.Paths(build).app0 / "ROBO_US.CPK", game.at("ROBO_US.CPK"));
    CHECK(port.Holds(build, game));
    Write(port.Paths(build).app0 / "stray", "x");
    CHECK(!port.Holds(build, game));
    Write(port.folder() / "user" / "tsr.ini", "changed");
    CHECK(!port.UserFilesIntact());
}

// ---------------------------------------------------------- local game files ---

struct RealSet {
    const GameBuild* build = nullptr;
    Files files; // without the archives
    std::string from;
};

// Each version once, and a second time for another executable of it.
std::vector<RealSet> RealSets() {
    std::vector<RealSet> sets;
    const auto add = [&](RealSet set) {
        const std::string& eboot = set.files["eboot.bin"];
        if (std::ranges::none_of(sets, [&](const RealSet& other) { return other.build == set.build && other.files.at("eboot.bin") == eboot; })) {
            sets.push_back(std::move(set));
        }
    };
    std::vector<std::string> broken;
    std::vector<realfiles::RealPackage> changed;
    for (const realfiles::RealPackage& package : realfiles::Packages(&broken, &changed)) {
        std::optional<realfiles::SmallFiles> files = realfiles::FromPackage(package.path);
        if (files) add({package.build, std::move(*files), Utf8(package.path.filename())});
        else broken.push_back(Utf8(package.path.filename()));
    }
    for (const std::string& package : broken) {
        const About which("a real package that cannot be read: " + package);
        CHECK(package.empty());
    }
    for (const realfiles::RealPackage& package : changed) {
        const About which("no official package: " + Utf8(package.path.filename()));
        const std::optional<realfiles::SmallFiles> files = realfiles::FromPackage(package.path);
        CHECK(files && !IsBuildExecutable(*package.build, Sha256(files->at("eboot.bin"))));
    }
    for (const GameBuild& build : SupportedBuilds()) {
        const fs::path folder = realfiles::PreparedGames() / build.folder;
        if (BaseBuildOf(build, SupportedBuilds()) || !Exists(folder / "eboot.bin")) continue;
        Files files;
        for (const char* name : kSharedGameFiles) files[name] = Read(folder / name);
        add({&build, std::move(files), Utf8(folder)});
    }
    return sets;
}

// With made-up archives in place of gigabytes.
Files WithArchives(const RealSet& set) {
    const GameBuild& made_up = Build(BuildKey(*set.build));
    Files files = set.files;
    for (const auto& [name, contents] : BaseBuildOf(*set.build, SupportedBuilds()) ? UpdateAlone(made_up) : CompleteGame(made_up)) {
        if (name.ends_with(".CPK")) files[name] = contents;
    }
    return files;
}

// A game with the version's own executable has nothing to tell; the other packaging comes with modules of its own, which are named.
bool ToldOfModules(const GameCheck& check, const RealSet& set) {
    size_t told = 0;
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        const std::string name = std::string("sce_module/") + kBundledModules[i];
        const auto own = set.files.find(name);
        if (own == set.files.end() || Sha256(own->second) == set.build->modules[i]) continue;
        const bool registered = i < set.build->alternate_modules.size() && Sha256(own->second) == set.build->alternate_modules[i];
        const size_t at = check.detail.find(name + " is ");
        if (!registered || at == std::string::npos || check.detail.find(Sha256(own->second), at) == std::string::npos) return false;
        ++told;
    }
    const bool other = check.executable.packaging > 0;
    return (told > 0) == other && size_t(std::ranges::count(check.detail, ';')) + 1 == std::max<size_t>(told, 1) && check.detail.empty() == !other;
}

// Real executables, modules and metadata of every version, through the real boot image.
void RealGameFiles() {
    const std::vector<RealSet> sets = RealSets();
    const auto install = [](const Port& port, const fs::path& source, PackageKind kind, const RealSet& set) {
        InstallHooks hooks;
        hooks.expected = kind;
        const InstallResult result = InstallFromFolder(source, port.roots(), hooks);
        CHECK(Expect(result, Status::kInstalled) && result.build == set.build);
        const GamePaths paths = port.Paths(*set.build);
        const GameCheck check = CheckGameFiles(paths);
        CHECK(check.state == GameFileState::kValid && check.build == set.build && ToldOfModules(check, set));
        CHECK(port.Clean());
        const fs::path known = RealImages() / BuildKey(*set.build) / "boot.bin";
        if (Exists(known) && Sha256(set.files.at("eboot.bin")) == set.build->eboot_sha256) {
            CHECK(Read(paths.image_dir / "boot.bin") == Read(known));
        }
    };
    std::map<std::string, size_t> done;
    for (const RealSet& set : sets) {
        const About which(BuildKey(*set.build) + " from " + set.from);
        const GameBuild* const base = BaseBuildOf(*set.build, SupportedBuilds());
        const auto below = std::ranges::find_if(sets, [&](const RealSet& other) { return other.build == base; });
        if (base && below == sets.end()) continue;
        const int before = failures;
        const Port port;
        if (!base) {
            install(port, port.Source("game", WithArchives(set)), kBase, set);
        } else {
            install(port, port.Source("base", WithArchives(*below)), kBase, *below);
            install(port, port.Source("update", WithArchives(set)), kUpdate, set);
            const Port other;
            install(other, other.Source("game", Overlay(WithArchives(*below), WithArchives(set))), kBase, set);
        }
        if (failures == before) ++done[BuildKey(*set.build)];
    }
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build);
        if (done.contains(key)) std::printf("coverage: Real files installed and linked | %s\n", key.c_str());
        else Skip("the real files of " + key + " (TSR_TEST_PACKAGES, game\\prepared)");
    }
    if (done["CUSA19620-1.01"] < 2) Skip("the second eboot.bin of CUSA19620 1.01 (its package for older firmware, in TSR_TEST_PACKAGES)");

    size_t found = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const fs::path image = RealImages() / BuildKey(build);
        if (Exists(image / "image.json")) {
            ++found;
            CHECK(BuildOfImageDir(Utf8(image).c_str()) == &build);
        }
    }
    if (found != SupportedBuilds().size()) {
        Skip("the real boot images of " + std::to_string(SupportedBuilds().size() - found) + " builds (TSR_TEST_IMAGES)");
    }
}

// Every archive that is here, by its table of contents alone.
void RealArchives() {
    size_t archives = 0;
    const auto sound = [&](CpkArchive& archive, uint64_t size) {
        ++archives;
        CHECK(!archive.entries().empty() && std::ranges::all_of(archive.entries(), [&](const CpkEntry& entry) {
            return entry.offset <= size && entry.size <= size - entry.offset;
        }));
    };
    for (const realfiles::RealPackage& real : realfiles::Packages()) {
        Package package;
        REQUIRE(package.Open(real.path).ok() && package.LoadFiles().ok());
        for (const PackageFile& file : package.Files()) {
            if (!file.path.ends_with(".CPK")) continue;
            const About which(Utf8(real.path.filename()) + ": " + file.path);
            const std::unique_ptr<GameSource> source = OpenPackageSource(package);
            SourceStreamBuffer buffer(*source, file.path, file.size);
            std::istream in(&buffer);
            CpkArchive archive;
            CHECK(archive.OpenStream(in));
            sound(archive, file.size);
        }
    }
    for (const GameBuild& build : SupportedBuilds()) {
        for (const std::string& name : ArchivesOf(build)) {
            const fs::path file = realfiles::PreparedGames() / build.folder / name;
            if (!name.ends_with(".CPK") || !Exists(file)) continue;
            const About which(BuildKey(build) + ": " + name);
            CpkArchive archive;
            CHECK(archive.Open(file));
            sound(archive, fs::file_size(file));
        }
    }
    if (!archives) Skip("no real archive (TSR_TEST_PACKAGES, game\\prepared)");
}

constexpr Scenario kScenarios[] = {
    {9, "simultaneous installations", Simultaneous},
    {13, "all nine builds, complete and as updates", AllBuilds},
    {14, "CUSA19620 1.00", EuropeanBase},
    {15, "CUSA19620 1.01 and its known variant", EuropeanUpdate},
    {16, "metadata missing, not a game folder", MetadataMissing},
    {17, "metadata invalid", MetadataInvalid},
    {18, "executable missing", ExecutableMissing},
    {19, "executable of another version", ExecutableIncompatible},
    {20, "another game, unknown versions", AnotherGame},
    {21, "another region", AnotherRegion},
    {22, "base chosen as update", BaseChosenAsUpdate},
    {23, "update chosen as base", UpdateChosenAsBase},
    {24, "update without its base", UpdateWithoutBase},
    {25, "update of another region", UpdateOfAnotherRegion},
    {26, "complete folder with the update applied", ConsolidatedFolder},
    {27, "partial update folder", PartialUpdate},
    {28, "unknown fingerprint", UnknownFingerprint},
    {29, "Unicode paths", UnicodePaths},
    {30, "paths with spaces", PathsWithSpaces},
    {31, "long paths", LongPaths},
    {32, "read-only source", ReadOnlySource},
    {33, "source on the same volume", SameVolume},
    {34, "different volumes", OtherVolumes},
    {35, "source is the destination", SourceIsDestination},
    {36, "overlapping folders", OverlappingFolders},
    {37, "symbolic links", SymbolicLinks},
    {38, "junctions and folder links", Junctions},
    {39, "reparse points and special files", SpecialFiles},
    {40, "folder cycles", FolderCycles},
    {41, "inaccessible files", InaccessibleFiles},
    {42, "not enough space", NotEnoughSpace},
    {43, "empty and truncated files", EmptyAndTruncatedFiles},
    {44, "complete installation, phases and progress", CompleteInstall},
    {45, "reinstallation and repair", Reinstall},
    {46, "applying updates", ApplyUpdate},
    {47, "removing updates", RemoveUpdate},
    {48, "base preserved", BasePreserved},
    {49, "saves preserved", SavesPreserved},
    {50, "trophies preserved", TrophiesPreserved},
    {51, "settings preserved", SettingsPreserved},
    {52, "original files preserved", OriginalsPreserved},
    {53, "Xbox icons without touching the source", XboxIcons},
    {54, "source deleted after installing", SourceDeleted},
    {55, "validation independent of the source", IndependentValidation},
    {56, "installation markers", Markers},
    {57, "automatic choice of the build", ActiveBuild},
    {58, "cancelled", Cancelled},
    {59, "read failure", ReadFailure},
    {60, "write failure", WriteFailure},
    {61, "failure during staging", StagingFailure},
    {62, "failure during the replacement", ReplacementFailure},
    {63, "boot image failure", BootImageFailure},
    {64, "recovery of an interrupted installation", Recovery},
    {65, "cleanup of leftovers", Cleanup},
    {66, "folders with other files", ForeignFolders},
    {67, "PKG installation of every build", PackageFlow},
    {67, "PKG refusals, cancellation and mixed sources", PackageRefusals},
    {69, "the same outcomes on Windows and Linux", SameOnBothPlatforms},
    {70, "unknown European executable", EuropeanVariant},
    {71, "messages of a folder installation", Messages},
    {72, "background task: phases, progress, cancel", BackgroundTask},
    {73, "every required file", EveryRequiredFile},
    {74, "counter-proofs of these checks", CounterProofs},
    {75, "local game files (read only)", RealGameFiles},
    {78, "module fingerprints of the nine builds", ModuleTable},
    {79, "every build with every other build's modules", ModuleCombinations},
    {80, "base games and updates with their own modules", CorrectModules},
    {81, "modules shared by updates and regions", SharedModules},
    {82, "complete folders with another version's modules", MixedModules},
    {83, "old and new executables with the other one's files", MixedExecutables},
    {84, "update folders with another version's modules", MixedUpdateFolders},
    {85, "updates copied over the base except for one file", PartlyConsolidated},
    {86, "missing, truncated and unknown modules", DamagedModules},
    {87, "packages with another version's modules", MixedPackages},
    {88, "an installation that mixes versions is not ready", MixedInstallation},
    {89, "the other packaging of CUSA19620 1.01", AlternatePackaging},
    {90, "counter-proof: the same mix without the module table", WithoutModuleTable},
    {91, "which long paths the game can open", PathsTheGameCanOpen},
    {92, "source folders of 259, 260, 261 and 320 characters", SourceLengths},
    {93, "port folders of 259, 260, 261 and 320 characters", DestinationLengths},
    {94, "rollback and recovery where only temporary names are long", LongTemporaryNames},
    {95, "unexpected errors", UnexpectedErrors},
    {96, "the lock after every outcome", LockReleased},
    {97, "recovery of an interrupted installation that mixes versions", RecoveryFromMixedGame},
    {1321, "every archive of the real packages and prepared games", RealArchives},
};

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);
    return RunScenarios("folder install", kScenarios);
}
