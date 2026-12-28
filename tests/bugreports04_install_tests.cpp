// Reports 13S-2HFTUB, 13S-YGD8FB and 13S-FHA699: the Asian versions, incomplete and interrupted installations, what the
// player is told, and the nine builds. Made-up games in temporary folders; the notice is drawn without a window.
#include "bugreports04_lab.h"

#include "announced.h"

#include <atomic>
#include <memory>
#include <thread>

#include "build_diagnostics.h"
#include "game_install_ui.h"
#include "headless_ui.h"
#include "install_lock.h"
#include "install_report.h"
#include "log_scrubber.h"

using namespace repair;

namespace {

constexpr char kLogName[] = "13_sentinels_aegis_rim_012.log";
constexpr char kReportedAsianEboot[] = "3cf17364284714c4dceb711f30bf8d4e6f1d619dca670eaf13067b203fa88297";
const std::string kGameFolder = "game/prepared/CUSA19610-1.00", kImageFolder = "game/image/CUSA19610-1.00";

const Files& UsaGame() {
    static const Files game = LabGame(Usa());
    return game;
}
// The same game in another packaging, to tell the new installation from the old one.
const Files& NewGame() {
    static const Files game = WithEboot(LabGame(Usa()), LabEboot(Usa(), kSameSizeComment));
    return game;
}
const Files kOthers{{"photos/cat.jpg", "a cat"}, {"notes.txt", "mine"}};

// ---------------------------------------------------------------- the Asian versions ---

void Asia0100() {
    const RecognizedEdition* edition = EditionOfSfo(AsiaSfo("01.00"));
    REQUIRE(edition);
    CHECK(std::string_view(edition->eboot_sha256) == kReportedAsianEboot && edition->eboot.size == 15'999'845);
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(!IsBuildExecutable(build, kReportedAsianEboot) && !IsBuildCanonical(build, kReportedAsianEboot));
    }
    for (const InstallSource from : kSources) {
        const InstallResult result = RefuseGame(Asia("01.00"), Status::kUnsupportedBuild, kBase, from);
        CHECK(result.diagnosed.edition == edition && result.diagnosed.sfo_version == "01.00" && result.diagnosed.app_ver == "01.00");
        CHECK(Says(result, "Known edition, not supported yet: CUSA18093 Asia, VERSION 01.00"));
    }
}
void Asia0101() {
    CHECK(!EditionOfSfo(AsiaSfo("01.01")));
    for (const InstallSource from : kSources) {
        const Site port(Of(kAsia100));
        CHECK(Expect(Install(port, from, Put(port, from, "game", Asia("01.01")), kBase), Status::kInstalled) && Ready(port, Of(kAsia100)));
    }
}
void Asia0102() {
    const InstallResult result = RefuseGame(Asia("01.02"), Status::kUnsupportedBuild);
    CHECK(result.diagnosed.edition && std::string_view(result.diagnosed.edition->label) == "CUSA18093 Asia, VERSION 01.02");
}
void SameAppVer() {
    std::set<const RecognizedEdition*> editions;
    for (const char* version : {"01.00", "01.01", "01.02", "01.03"}) {
        const GameCheck package = CheckPackageIdentity(AsiaSfo(version), Known()), folder = CheckSfoIdentity(AsiaSfo(version), Known());
        const bool supported = version == std::string_view("01.01");
        CHECK((package.state == GameFileState::kValid) == supported && (folder.state == GameFileState::kValid) == supported);
        CHECK(supported || Has(package.detail, std::string("VERSION ") + version));
        editions.insert(EditionOfSfo(AsiaSfo(version)));
    }
    CHECK(editions.size() == 3); // 01.00, 01.02 and none
}

constexpr char kReportedName[] = "CUSA10602-\xE6\x9C\xAC\xE4\xBD\x93" "1.00\xE4\xB8\xAD\xE6\x96\x87.pkg";
InstallResult InstallNamed(const Port& port, const std::string& name, const Files& game) {
    return Install(port, kPackage, PutNamed(port, PathFromUtf8(name), game), kBase);
}
void JapaneseNameAsianContent() {
    const Site refused(Of(kAsia100)), installed(Of(kAsia100));
    const InstallResult result = InstallNamed(refused, kReportedName, Asia("01.00"));
    CHECK(Expect(result, Status::kUnsupportedBuild) && result.diagnosed.title_id == "CUSA18093");
    CHECK(Says(result, "The selected game is the Asia release (CUSA18093), whatever its file name says"));
    CHECK(Expect(InstallNamed(installed, "CUSA10602.pkg", Asia("01.01")), Status::kInstalled) && Ready(installed, Of(kAsia100)));
}
void AsianNameJapaneseContent() {
    const Site port(Of(kJapan100));
    CHECK(Expect(InstallNamed(port, "CUSA18093 Asia 01.01.pkg", LabGame(Of(kJapan100))), Status::kInstalled) && Ready(port, Of(kJapan100)));
}
void OtherNames(const std::vector<std::string>& names) {
    const Site port(Of(kAsia100));
    const InstallResult first = InstallNamed(port, "game.pkg", Asia("01.00"));
    for (const std::string& name : names) {
        const InstallResult result = InstallNamed(port, name, Asia("01.00"));
        CHECK(result.status == first.status && result.diagnostics == first.diagnostics);
    }
}
void Renamed() { OtherNames({"CUSA10602.pkg", "CUSA19610 USA.pkg", "update 1.02.PKG", "no extension"}); }
void ChineseName() { OtherNames({kReportedName, "\xE5\x8D\x81\xE4\xB8\x89\xE6\x9C\xBA\xE5\x85\xB5\xE9\x98\xB2\xE5\x8D\xAB\xE5\x9C\x88.pkg"}); }
void JapaneseName() { OtherNames({"\xE5\x8D\x81\xE4\xB8\x89\xE6\xA9\x9F\xE5\x85\xB5\xE9\x98\xB2\xE8\xA1\x9B\xE5\x9C\x8F.pkg", "\xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0.pkg"}); }
void UnicodePath() {
    const std::string folder = "\xE6\xB8\xB8\xE6\x88\x8F \xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0 \xC3\xA9";
    const Site port(Usa(), PathFromUtf8(folder));
    const fs::path package = PutNamed(port, PathFromUtf8(folder) / PathFromUtf8(kReportedName), UsaGame());
    CHECK(Expect(Install(port, kPackage, package, kBase), Status::kInstalled) && Holds(port, Usa(), UsaGame()));
    CHECK(Expect(Install(port, kFolder, port.Source(PathFromUtf8(folder + " 2"), NewGame()), kBase, Replacing()), Status::kInstalled));
    CHECK(Holds(port, Usa(), NewGame()) && port.Clean());
}

const GameBuild& AsiaBuild() { return Of(kAsia100); }
void UnknownExecutableRefused() {
    const InstallResult result = RefuseGame(WithEboot(Asia("01.01"), Pack(MakeSpec("nobody's program", kSdk, false)).file), Status::kUnsupportedBuild);
    CHECK(result.file == "eboot.bin" && Says(result, "Executable not recognized") && !result.diagnosed.edition);
}
void EquivalentExecutable() {
    const Site port(AsiaBuild());
    const Files game = WithEboot(Asia("01.01"), LabEboot(AsiaBuild(), kSameSizeComment));
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "game", game), kBase), Status::kInstalled) && Holds(port, AsiaBuild(), game));
}
void OtherLoadedCode() {
    for (const char* change : {kCodeByte, kConstantsByte, kDataByte}) {
        RefuseGame(WithEboot(Asia("01.01"), LabEboot(AsiaBuild(), change)), Status::kUnsupportedBuild);
    }
}
void UnknownModule() {
    const std::string libc = Changed(MakeSpec(RealBuild(AsiaBuild()).modules[0], kSdk, true), kDataByte);
    // In a supported version it proves nothing wrong: it is accepted as before, and the check names it.
    const Site port(AsiaBuild());
    const Files game = Overlay(Asia("01.01"), {{kLibc, libc}});
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "game", game), kBase), Status::kInstalled) && Holds(port, AsiaBuild(), game));
    const std::string named = std::string(kLibc) + " is not the known one of " + AsiaBuild().label + ": SHA-256 " + Sha256(libc);
    CHECK(Has(CheckGameFiles(port.Paths(AsiaBuild()), Known()).detail, named));
    const InstallResult refused = RefuseGame(Overlay(Asia("01.00"), {{kLibc, libc}}), Status::kUnsupportedBuild);
    CHECK(Has(Joined(refused.diagnostics), Sha256(libc)) && Has(Joined(refused.diagnostics), "matches no supported build"));
}
void ModulesOfAnotherRegion() {
    const Files mixed = Overlay(Asia("01.01"), {{kLibc, LabGame(Usa()).at(kLibc)}});
    CHECK(!RefuseGame(mixed, Status::kMixedFiles).mixed.empty());
}
void ThreeModules() {
    const InstallResult result = RefuseGame(Asia("01.00"), Status::kUnsupportedBuild);
    const std::string text = Joined(result.diagnostics);
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        const std::string file = ModuleFile(i), contents = Asia("01.00").at(file);
        CHECK(Has(text, file + ": " + std::to_string(contents.size()) + " bytes, SHA-256 " + Sha256(contents) + "\n  the one of " + Of(kJapan100).label));
    }
    const RecognizedEdition* edition = EditionOfSfo(AsiaSfo("01.00"));
    CHECK(edition && std::ranges::equal(edition->modules, Find(SupportedBuilds(), kJapan100).modules, {}, [](const char* hash) { return std::string_view(hash); },
                                        [](const char* hash) { return std::string_view(hash); }));
}

AttemptReport AttemptOf(const InstallResult& result) {
    const std::shared_ptr<const AttemptReport> attempt = ReportOfAttempt(result, kLogName);
    REQUIRE(attempt != nullptr);
    return *attempt;
}
// Nothing of this computer in what the player can share.
bool Shareable(const Port& port, const InstallResult& result) {
    const std::string text = AttemptOf(result).text;
    return !Has(text, Utf8(port.temp())) && !Has(text, Utf8(port.temp().filename())) && !Has(text, "ana.silva") && !Has(text, "made-up code");
}
void SanitizedDiagnosis() {
    const Site port(AsiaBuild());
    const InstallResult result = InstallNamed(port, std::string("ana.silva/") + kReportedName, Asia("01.00"));
    CHECK(Expect(result, Status::kUnsupportedBuild) && Shareable(port, result));
    CHECK(!Has(AttemptOf(result).text, "CUSA10602-\xE6\x9C\xAC"));
}
// The updater's HTTP 403 of the same report has no part in this: the installer has no connection to ask with.
void NoConnection() {
    const InstallResult online = RefuseGame(Asia("01.00"), Status::kUnsupportedBuild);
    const Environment proxy("https_proxy", "http://127.0.0.1:1"), other("HTTPS_PROXY", "http://127.0.0.1:1");
    const InstallResult offline = RefuseGame(Asia("01.00"), Status::kUnsupportedBuild);
    CHECK(online.diagnostics == offline.diagnostics && !Has(AttemptOf(offline).text, "HTTP"));
    for (const char* source : {"game_install.cpp", "game_files.cpp", "pkg_extract.cpp", "build_diagnostics.cpp"}) {
        const std::string text = Read(SourceFolder() / "launcher" / source);
        CHECK(!text.empty() && !Has(text, "http_post.h") && !Has(text, "updater/") && !Has(text, "download.h"));
    }
}
void NothingInstalledAfterRefusal() {
    const Site port(AsiaBuild());
    SetUp(port, AsiaBuild());
    for (const InstallSource from : kSources) {
        Refuse(port, from, Put(port, from, "game", Asia("01.00")), kBase, Status::kUnsupportedBuild, Replacing());
        CHECK(Ready(port, AsiaBuild()));
    }
}
void SupportedAsBefore() {
    CHECK(SupportedBuilds().size() == 9);
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(!EditionOfSfo(GameSfo(build)) && CheckSfoIdentity(GameSfo(build), SupportedBuilds()).build == &build);
        CHECK(IsBuildExecutable(build, build.eboot_sha256));
    }
    CHECK(std::string_view(Find(SupportedBuilds(), kAsia100).eboot_sha256) == "dd6d54e99b1246dbecd1fa9556bf90e58fe6ff5cfdf01f010bfd9a4c6c572bcf");
}

// ---------------------------------------------------------------- incomplete installations ---

struct Repaired {
    InstallResult result;
    Files kept_game, kept_image;
};
// The new game goes over what `change` made of the old one, as the launcher installs it: nothing asks for a replacement.
Repaired Repair(const std::function<void(const Port& port, const GamePaths& paths)>& change, const Files& old = UsaGame()) {
    const Site port;
    SetUp(port, Usa(), old);
    change(port, port.Paths(Usa()));
    REQUIRE(!Ready(port, Usa()));
    const Repaired done{Install(port, kPackage, Put(port, kPackage, "game", NewGame()), kBase), ReadTree(KeptGame(port, Usa())), ReadTree(KeptImage(port, Usa()))};
    CHECK(Expect(done.result, Status::kInstalled) && Holds(port, Usa(), NewGame()));
    CHECK(done.result.repaired && port.Clean() && port.UserFilesIntact());
    CHECK(done.result.kept.empty() == (done.kept_game.empty() && done.kept_image.empty()));
    return done;
}
void RepairsWithoutRest(const std::function<void(const Port& port, const GamePaths& paths)>& change) {
    CHECK(Repair(change).result.kept.empty());
}

void FirstInstallation() {
    const Site port;
    const InstallResult result = Install(port, kPackage, Put(port, kPackage, "game", UsaGame()), kBase);
    CHECK(Expect(result, Status::kInstalled) && Holds(port, Usa(), UsaGame()) && !result.repaired && result.kept.empty());
}
void ValidReinstallation() {
    const Site port;
    SetUp(port);
    const InstallResult result = Install(port, kPackage, Put(port, kPackage, "game", NewGame()), kBase, Replacing());
    CHECK(Expect(result, Status::kInstalled) && Holds(port, Usa(), NewGame()) && !result.repaired && result.kept.empty() && port.Clean());
}
void EmptyGameFolder() {
    RepairsWithoutRest([](const Port&, const GamePaths& paths) {
        Remove(paths.app0);
        fs::create_directories(Long(paths.app0));
    });
}
void EmptyImageFolder() {
    RepairsWithoutRest([](const Port&, const GamePaths& paths) {
        Remove(paths.image_dir);
        fs::create_directories(Long(paths.image_dir));
    });
}
void OnlyGameFolder() {
    RepairsWithoutRest([](const Port&, const GamePaths& paths) { Remove(paths.image_dir); });
}
void OnlyImageFolder() {
    RepairsWithoutRest([](const Port&, const GamePaths& paths) { Remove(paths.app0); });
}
// The state report 13S-YGD8FB shows: a complete marker without ROBO_US.CPK, and an image folder that 0.1.0 took for
// somebody else's because it has files and no boot.bin.
void WithoutArchive() {
    RepairsWithoutRest([](const Port&, const GamePaths& paths) { Remove(paths.app0 / kArchive); });
    RepairsWithoutRest([](const Port&, const GamePaths& paths) {
        Remove(paths.app0 / kArchive);
        Remove(paths.image_dir / "boot.bin");
    });
}
void WithoutBootImage() {
    RepairsWithoutRest([](const Port&, const GamePaths& paths) { Remove(paths.image_dir / "boot.bin"); });
}
void WithoutMarker() {
    RepairsWithoutRest([](const Port&, const GamePaths& paths) { Remove(paths.app0 / kPreparedMarker); });
}
void WithMarker(const std::string& marker) {
    // Its files have the sizes of the new ones, so they are known without the marker; the cut one is not.
    const Repaired done = Repair([&](const Port&, const GamePaths& paths) {
        Write(paths.app0 / kPreparedMarker, marker);
        Write(paths.app0 / kArchive, "cut");
    });
    CHECK((done.kept_game == Files{{kArchive, "cut"}}) && done.kept_image.empty());
}
void OldMarker() { WithMarker("{\"layers\": [\"game\"], \"link\": 3, \"copy\": 12}"); }
void InvalidMarker() {
    WithMarker("\x01\x02 no marker at all");
    WithMarker("{\"version\": \"1.00\", \"scope\": \"nothing\"}");
}
void FalseMarker() {
    const Files others = Overlay(kOthers, {{kArchive, "a file of the player's with this name"}});
    const Repaired done = Repair([&](const Port&, const GamePaths& paths) {
        Remove(paths.app0);
        WriteTree(paths.app0, others);
        Write(paths.app0 / kPreparedMarker, "{\"version\": \"1.00\", \"scope\": \"full\"}");
    });
    CHECK(done.kept_game == others);
}

// ---------------------------------------------------------------- interrupted installations ---

// The folders of a finished installation of `game`, moved to where an installation stages them.
void Stage(const Port& port, const Files& game, const char* game_suffix, const char* image_suffix) {
    const Port other;
    SetUp(other, Usa(), game);
    const GamePaths from = other.Paths(Usa()), to = port.Paths(Usa());
    fs::rename(Long(from.app0), Long(Beside(to.app0, game_suffix)));
    fs::rename(Long(from.image_dir), Long(Beside(to.image_dir, image_suffix)));
}
// The launcher starts again: afterwards `game` is installed and nothing of the interruption is left.
void Restarts(const Port& port, const Files& game) {
    CHECK(FinishInterruptedInstalls(port.roots(), Known()));
    CHECK(Holds(port, Usa(), game) && port.Clean() && port.UserFilesIntact());
    CHECK(!FinishInterruptedInstalls(port.roots(), Known()));
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "game", NewGame()), kBase, Replacing()), Status::kInstalled) && Holds(port, Usa(), NewGame()));
}
void InterruptedUnpacking() {
    const Site port;
    SetUp(port);
    WriteTree(Beside(port.Paths(Usa()).app0, ".install-temp"), {{"ROBO_FR.CPK", "half of"}, {"sce_sys/param.sfo", GameSfo(Usa())}});
    Restarts(port, UsaGame());
}
void InterruptedPreparation() {
    const Site port;
    SetUp(port);
    Stage(port, NewGame(), ".install-temp", ".install-temp");
    Remove(Beside(port.Paths(Usa()).image_dir, ".install-temp") / "image.json");
    Restarts(port, UsaGame());
}
void InterruptedPublication() {
    const auto aside = [](const fs::path& folder) { fs::rename(Long(folder), Long(Beside(folder, ".install-backup"))); };
    {
        const Site port; // the old game folder is aside, the new one not in place
        SetUp(port);
        Stage(port, NewGame(), ".install-temp", ".install-temp");
        aside(port.Paths(Usa()).app0);
        Restarts(port, UsaGame());
    }
    for (const bool image_aside : {false, true}) { // the new game folder is in place, its image not
        const Site port;
        SetUp(port);
        aside(port.Paths(Usa()).app0);
        if (image_aside) {
            aside(port.Paths(Usa()).image_dir);
        }
        Stage(port, NewGame(), "", ".install-temp");
        Restarts(port, NewGame());
    }
}
void RecoveredWithoutLoss() {
    const Site port; // what others put into the old folder survives the recovery too
    SetUp(port);
    WriteTree(port.Paths(Usa()).app0, kOthers);
    fs::rename(Long(port.Paths(Usa()).app0), Long(Beside(port.Paths(Usa()).app0, ".install-backup")));
    fs::rename(Long(port.Paths(Usa()).image_dir), Long(Beside(port.Paths(Usa()).image_dir, ".install-backup")));
    Stage(port, NewGame(), "", "");
    CHECK(FinishInterruptedInstalls(port.roots(), Known()) && Holds(port, Usa(), NewGame()));
    CHECK(ReadTree(KeptGame(port, Usa())) == kOthers && port.Clean());
    CHECK(LastPreparedBuild(port.roots(), Known()) == &Usa());
}
void RefusedFiveTimes() {
    const Site port;
    SetUp(port);
    Remove(port.Paths(Usa()).app0 / kArchive);
    const fs::path update = Put(port, kPackage, "update", LabUpdate(Of("CUSA19610-1.02")));
    for (int i = 0; i < 5; ++i) {
        Refuse(port, kPackage, update, kBase, Status::kExpectedBasePackage);
    }
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "game", UsaGame()), kBase), Status::kInstalled) && Holds(port, Usa(), UsaGame()));
}

// ---------------------------------------------------------------- files of others ---

void OthersInGameFolder() {
    const Repaired done = Repair([](const Port&, const GamePaths& paths) {
        WriteTree(paths.app0, kOthers);
        Remove(paths.app0 / kArchive);
    });
    CHECK(done.kept_game == kOthers && done.result.kept == std::vector<std::string>{kGameFolder + ".kept-files"});
}
void OthersInImageFolder() {
    const Repaired done = Repair([](const Port&, const GamePaths& paths) {
        WriteTree(paths.image_dir, kOthers);
        Remove(paths.image_dir / "boot.bin");
    });
    CHECK(done.kept_image == kOthers && done.result.kept == std::vector<std::string>{kImageFolder + ".kept-files"});
}
void OthersInSubfolders() {
    const Files deep{{"sce_module/notes.txt", "mine"}, {"sce_sys/a/b/c.txt", "deep"}};
    const Site port;
    SetUp(port);
    for (const char* suffix : {".kept-files", ".kept-files-2"}) { // what was kept before stays as it is
        WriteTree(port.Paths(Usa()).app0, deep);
        const InstallResult result = Install(port, kPackage, Put(port, kPackage, "game", UsaGame()), kBase, Replacing());
        CHECK(Expect(result, Status::kInstalled) && result.kept == std::vector<std::string>{kGameFolder + suffix});
        CHECK(ReadTree(Beside(port.Paths(Usa()).app0, suffix)) == deep && Holds(port, Usa(), UsaGame()));
    }
    CHECK(ReadTree(KeptGame(port, Usa())) == deep);
}

// The old installation stays, whichever of the two folders the system refuses to move.
void RefusedByTheSystem(std::errc error, std::string_view told) {
    const Site port;
    SetUp(port);
    const fs::path package = Put(port, kPackage, "game", NewGame());
    for (const auto& [path, name] : {std::pair(port.Paths(Usa()).app0, kGameFolder), std::pair(port.Paths(Usa()).image_dir, kImageFolder)}) {
        const Faults faults([&, wanted = path](std::string_view operation, const fs::path& at) {
            const bool moved_aside = operation == "rename" && at.filename() == wanted.filename() && at.parent_path().filename() == wanted.parent_path().filename();
            return moved_aside ? std::make_error_code(error) : std::error_code();
        });
        const InstallResult result = Refuse(port, kPackage, package, kBase, Status::kWriteFailed, Replacing());
        CHECK(result.folder == name && result.cause.code == error && Says(result, "the port's folder " + name) && Says(result, told));
        CHECK(Says(result, "What was installed before was not changed") && Holds(port, Usa(), UsaGame()));
    }
}
void WithoutPermission() { RefusedByTheSystem(std::errc::permission_denied, "the system gives no access to it"); }
void FileInUse() {
    RefusedByTheSystem(std::errc::device_or_resource_busy, "another program is using it");
#ifdef _WIN32
    const Site port;
    SetUp(port);
    const fs::path package = Put(port, kPackage, "game", NewGame());
    InstallResult result;
    {
        const Held held(port.Paths(Usa()).app0 / kArchive);
        result = Install(port, kPackage, package, kBase, Replacing());
    }
    CHECK(Expect(result, Status::kWriteFailed) && result.folder == kGameFolder && Holds(port, Usa(), UsaGame()) && port.Clean());
#endif
}
void FileInPlaceOfAFolder() {
    const Site port;
    Write(port.Paths(Usa()).app0, "a file with this name");
    Write(port.Paths(Usa()).image_dir, "another one");
    const InstallResult result = Install(port, kPackage, Put(port, kPackage, "game", UsaGame()), kBase);
    CHECK(Expect(result, Status::kInstalled) && Holds(port, Usa(), UsaGame()) && result.kept.size() == 2);
    CHECK(Read(KeptGame(port, Usa())) == "a file with this name" && Read(KeptImage(port, Usa())) == "another one");

    const Site blocked;
    Write(blocked.roots().prepared, "a file");
    const InstallResult refused = Install(blocked, kPackage, Put(blocked, kPackage, "game", UsaGame()), kBase);
    CHECK(!refused.ok() && Read(blocked.roots().prepared) == "a file");
}
void LinkInPlaceOfAFolder() {
    const Site port;
    const fs::path outside = port.temp() / "outside", other = port.temp() / "outside image";
    WriteTree(outside, Overlay(UsaGame(), kOthers));
    WriteTree(other, {{"boot.bin", "not the port's"}, {"mine.txt", "mine"}});
    const Snapshot before = Take(outside), before_image = Take(other);
    LinkFolder(outside, port.Paths(Usa()).app0);
    LinkFolder(other, port.Paths(Usa()).image_dir);
    const InstallResult result = Install(port, kPackage, Put(port, kPackage, "game", NewGame()), kBase);
    CHECK(Expect(result, Status::kInstalled) && Holds(port, Usa(), NewGame()) && port.Clean());
    CHECK(!installfs::IsLink(port.Paths(Usa()).app0) && installfs::IsLink(KeptGame(port, Usa())) && installfs::IsLink(KeptImage(port, Usa())));
    CHECK(Take(outside) == before && Take(other) == before_image);
}
void LinkInsideAFolder() {
    const Site port;
    SetUp(port);
    const fs::path outside = port.temp() / "outside", app0 = port.Paths(Usa()).app0;
    WriteTree(outside, {{"libc.prx", UsaGame().at(kLibc)}, {"param.sfo", GameSfo(Usa())}, {"mine.txt", "mine"}});
    const Snapshot before = Take(outside);
    Remove(app0 / "sce_module");
    LinkFolder(outside, app0 / "sce_module");
    LinkFolder(outside, app0 / "linked");
    const InstallResult result = Install(port, kPackage, Put(port, kPackage, "game", NewGame()), kBase, Replacing());
    CHECK(Expect(result, Status::kInstalled) && Holds(port, Usa(), NewGame()));
    CHECK(Take(outside) == before && installfs::IsLink(KeptGame(port, Usa()) / "linked"));
}
void HardLinkToAnotherFile() {
    const Site port;
    SetUp(port);
    const fs::path outside = port.temp() / "outside" / kArchive, staged = Beside(port.Paths(Usa()).app0, ".install-temp");
    Write(outside, UsaGame().at(kArchive));
    fs::create_directories(Long(staged));
    installfs::FsError error;
    for (const fs::path& link : {port.Paths(Usa()).app0 / kArchive, staged / kArchive}) {
        Remove(link);
        REQUIRE(installfs::HardLink(outside, link, error));
    }
    const auto modified = fs::last_write_time(Long(outside));
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "game", NewGame()), kBase, Replacing()), Status::kInstalled));
    CHECK(Read(outside) == UsaGame().at(kArchive) && fs::last_write_time(Long(outside)) == modified && fs::hard_link_count(Long(outside)) == 1);
}
void SourceInsideDestination() {
    const Site port;
    SetUp(port);
    const fs::path inside = port.Paths(Usa()).app0 / "game.pkg";
    Write(inside, FakePackage(NewGame()));
    Refuse(port, kPackage, inside, kBase, Status::kOverlapping, Replacing());
    Refuse(port, kFolder, port.Paths(Usa()).app0, kBase, Status::kOverlapping, Replacing());
    CHECK(Exists(inside));
}

// A package that says it holds more than the drive has free, with nothing written for it.
void NoSpace() {
    const Site port;
    SetUp(port);
    uint64_t available = 0;
    installfs::FsError error;
    REQUIRE(installfs::SpaceAvailable(port.temp(), available, error));
    constexpr uint64_t kBlocks = 1u << 20, kEach = kBlocks * kPfsBlock;
    const uint64_t count = available / kEach + 2;
    if (count > 200) {
        Skip("a package larger than the free space (this drive has too much of it)");
    } else {
        Files game = UsaGame();
        for (uint64_t i = 0; i < count; ++i) {
            game["zz/" + std::to_string(100 + i)] = {};
        }
        Shape shape{.long_file = "zz/" + std::to_string(99 + count), .long_block = "x", .long_blocks = kBlocks};
        shape.inner = [&](std::string& inner, const InnerLayout& layout) {
            for (uint64_t i = 0; i < count; ++i) { // all of them are the same blocks
                const size_t inode = InodeAt(layout, "zz/" + std::to_string(100 + i));
                SetValue(inner, inode + kInodeSizeAt, kEach);
                SetValue(inner, inode + kInodeBlocksAt, uint32_t(kBlocks));
                SetValue(inner, inode + kInodeFirstAt, uint32_t(layout.first.at(shape.long_file)));
            }
        };
        const InstallResult result = Refuse(port, kPackage, Crafted(game, shape).In(port), kBase, Status::kNoSpace, Replacing());
        CHECK(result.space_needed > available && result.space_available < result.space_needed && Says(result, "The installation needs "));
    }
    const fs::path package = Put(port, kPackage, "small", NewGame());
    const Faults faults(FailOn("write", kArchive, std::errc::no_space_on_device));
    Refuse(port, kPackage, package, kBase, Status::kNoSpace, Replacing());
    CHECK(Holds(port, Usa(), UsaGame()));
}
void Cancelled() {
    for (const InstallSource from : kSources) {
        const Site port;
        SetUp(port);
        Remove(port.Paths(Usa()).app0 / kArchive);
        const fs::path source = Put(port, from, "game", NewGame());
        for (const uint64_t share : {0, 50, 100}) {
            InstallHooks hooks;
            hooks.progress = [&](uint64_t done, uint64_t total) { return 100 * done < share * total; };
            const InstallResult result = Refuse(port, from, source, kBase, Status::kCancelled, hooks);
            CHECK(result.stage.empty() && !ReportOfAttempt(result, kLogName));
        }
    }
}
void TwoAtOnce() {
    const Site port;
    const fs::path package = Put(port, kPackage, "game", UsaGame());
    std::atomic<bool> inside = false, tried = false;
    InstallHooks waiting;
    waiting.expected = kBase;
    waiting.progress = [&](uint64_t, uint64_t) {
        inside = true;
        for (int i = 0; i < 6000 && !tried; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return true;
    };
    InstallResult first;
    std::thread other([&] { first = InstallGame(kPackage, package, port.roots(), waiting, Known()); });
    for (int i = 0; i < 6000 && !inside; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const InstallResult second = InstallGame(kPackage, package, port.roots(), {}, Known());
    const bool interrupted = FinishInterruptedInstalls(port.roots(), Known());
    tried = true;
    other.join();
    CHECK(Expect(second, Status::kBusy) && !interrupted);
    CHECK(Expect(first, Status::kInstalled) && Holds(port, Usa(), UsaGame()) && port.Clean());
}

// ---------------------------------------------------------------- the wrong action ---

void UpdateAsBase() {
    const InstallResult result = RefuseGame(LabUpdate(Of("CUSA19610-1.02")), Status::kExpectedBasePackage, kBase);
    CHECK(RefusedPackageKind(result.status) && Says(result, "Use Install update for an update package"));
}
void BaseAsUpdate() {
    const Site port;
    SetUp(port);
    const InstallResult result = Refuse(port, kPackage, Put(port, kPackage, "game", UsaGame()), kUpdate, Status::kExpectedUpdatePackage);
    CHECK(Says(result, "Use Install game for the base game"));
}
void UpdateWithoutBase() {
    for (const InstallSource from : kSources) {
        const Site port;
        const GameBuild& update = Of("CUSA19610-1.02");
        const fs::path source = Put(port, from, "update", LabUpdate(update));
        CHECK(Refuse(port, from, source, kUpdate, Status::kUpdateNeedsBase).folder.empty());
        SetUp(port);
        Remove(port.Paths(Usa()).app0 / kArchive);
        const InstallResult result = Refuse(port, from, source, kUpdate, Status::kUpdateNeedsBase);
        CHECK(Says(result, "The base game in the port's folder " + kGameFolder + " is incomplete. Use Install game"));
        CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "game", UsaGame()), kBase), Status::kInstalled));
        CHECK(Expect(Install(port, from, source, kUpdate), Status::kInstalled) && Ready(port, update));
    }
}

struct Fault {
    const char* operation;
    const char* name;
    std::errc error;
    Status status;
};
constexpr Fault kFaults[] = {
    {"read file", "game.pkg", std::errc::io_error, Status::kReadFailed},
    {"create file", kArchive, std::errc::permission_denied, Status::kWriteFailed},
    {"write", kArchive, std::errc::io_error, Status::kWriteFailed},
    {"flush", kArchive, std::errc::io_error, Status::kWriteFailed},
    {"rename", "CUSA19610-1.00.install-temp", std::errc::io_error, Status::kWriteFailed},
};
// Reading fails while the files are unpacked, the other operations at their first time.
InstallResult InstallsWith(const Port& port, const Fault& fault, const fs::path& package) {
    InstallHooks hooks = Replacing();
    if (fault.operation == std::string_view("read file")) {
        const FailsAt fails(1, fault.error);
        hooks.progress = fails.hooks.progress;
        return Install(port, kPackage, package, kBase, std::move(hooks));
    }
    const Faults faults(FailOn(fault.operation, fault.name, fault.error));
    return Install(port, kPackage, package, kBase, std::move(hooks));
}
void OldInstallationKept() {
    for (const bool complete : {true, false}) {
        const Site port;
        SetUp(port);
        if (!complete) {
            Remove(port.Paths(Usa()).app0 / kArchive);
        }
        const fs::path package = Put(port, kPackage, "game", NewGame());
        for (const Fault& fault : kFaults) {
            const About about(fault.operation);
            const Untouched before(port);
            const InstallResult result = InstallsWith(port, fault, package);
            CHECK(Expect(result, fault.status));
            before.Check();
            CHECK(Line(result, "installation before this one") == (complete ? "complete" : "incomplete"));
            CHECK(Line(result, "rollback") == "nothing is left to put back" && Line(result, "temporary files") == "removed");
        }
    }
}
void PlayersFiles() {
    const Site port;
    SetUp(port);
    const fs::path user = port.folder() / "user";
    WriteTree(user / "mods", {{"a mod/manifest.json", "{}"}, {"a mod/ROBO_US.CPK", "changed"}});
    WriteTree(user / "translations", {{"text.fms", "texts"}});
    const Snapshot before = Take(user);
    Remove(port.Paths(Usa()).app0 / kArchive);
    Remove(port.Paths(Usa()).image_dir / "boot.bin");
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "game", UsaGame()), kBase), Status::kInstalled));
    CHECK(Take(user) == before);
}

// ---------------------------------------------------------------- what the player is told ---

// One failed installation over a complete one.
InstallResult Failed(const Port& port, const Fault& fault) {
    SetUp(port);
    return InstallsWith(port, fault, Put(port, kPackage, "game", NewGame()));
}
void OriginFails() {
    const Site port;
    const InstallResult result = Failed(port, kFaults[0]);
    CHECK(result.access.failed() && !result.cause.failed() && result.folder.empty());
    CHECK(Line(result, "where") == "the selected package" && !Says(result, "the port's folder"));
}
void DestinationFails() {
    const Site port;
    const InstallResult result = Failed(port, kFaults[2]);
    CHECK(!result.access.failed() && result.cause.failed() && result.folder == kGameFolder);
    CHECK(Line(result, "where") == "the port's folder " + kGameFolder && Says(result, "written to the port's folder " + kGameFolder));
}
void RightFolder() {
    for (const auto& [part, name] : {std::pair("prepared", kGameFolder), std::pair("image", kImageFolder)}) {
        const Site port;
        SetUp(port);
        const fs::path package = Put(port, kPackage, "game", NewGame());
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            const bool staged = Utf8(path.filename()) == "CUSA19610-1.00.install-temp" && path.parent_path().filename() == part;
            return operation == "rename" && staged ? std::make_error_code(std::errc::io_error) : std::error_code();
        });
        const InstallResult result = Install(port, kPackage, package, kBase, Replacing());
        CHECK(Expect(result, Status::kWriteFailed) && result.folder == name && Holds(port, Usa(), UsaGame()));
    }
}
void IncompleteTold() {
    const Site port;
    SetUp(port);
    Remove(port.Paths(Usa()).app0 / kArchive);
    const InstallResult result = Install(port, kPackage, Put(port, kPackage, "update", LabUpdate(Of("CUSA19610-1.01"))), kUpdate);
    CHECK(Says(result, "Base game required") && Says(result, "is incomplete") && Says(result, "to repair it"));
}
void RepairTold() {
    const Repaired plain = Repair([](const Port&, const GamePaths& paths) { Remove(paths.app0 / kArchive); });
    CHECK(Says(plain.result, "It replaced an incomplete installation.") && !Says(plain.result, "were kept"));
    const Repaired kept = Repair([](const Port&, const GamePaths& paths) {
        WriteTree(paths.app0, kOthers);
        WriteTree(paths.image_dir, kOthers);
        Remove(paths.app0 / kArchive);
    });
    CHECK(Says(kept.result, "Files that are not part of the game were kept in " + kGameFolder + ".kept-files and " + kImageFolder + ".kept-files."));
}
void WrongUpdateTold() {
    for (const InstallSource from : kSources) {
        const InstallMessage message = DescribeInstall(RefuseGame(LabUpdate(Of("CUSA19610-1.02")), Status::kExpectedBasePackage, kBase, from));
        CHECK(Has(message.title, "update") && Has(message.text, "Install game needs the base game") && Has(message.text, "Install update"));
    }
}
void AsiaTold() {
    const InstallMessage message = DescribeInstall(RefuseGame(Asia("01.00"), Status::kUnsupportedBuild));
    CHECK(Has(message.title, "not supported yet") && Has(message.text, "Asia release (CUSA18093)") && Has(message.text, "nothing was installed"));
    CHECK(!Has(message.text, "damaged") && !Has(message.text, "try again"));
}
void TruncatedTold() {
    const Site port;
    const fs::path package = port.temp() / "player" / "game.pkg";
    const std::string whole = FakePackage(UsaGame());
    Write(package, whole.substr(0, whole.size() / 2));
    const InstallResult result = Install(port, kPackage, package, kBase);
    CHECK(Says(result, "Incomplete package") && Says(result, "Copy the whole package again"));
    CHECK(Line(result, "package size") == std::to_string(whole.size() / 2) + " of " + std::to_string(whole.size()) + " bytes");
}
void ReadErrorTold() {
    const Site port;
    const InstallMessage message = DescribeInstall(Failed(port, kFaults[0]));
    CHECK(message.title == "Could not read the game files" && Has(message.text, "The system reported an error"));
    for (const char* claim : {"damaged", "corrupt", "not valid", "ncomplete", "space"}) {
        CHECK(!Has(message.text, claim));
    }
}
void NoSpaceTold() {
    const Site port;
    const InstallResult result = Failed(port, {"write", kArchive, std::errc::no_space_on_device, Status::kNoSpace});
    CHECK(Expect(result, Status::kNoSpace) && Says(result, "Not enough free space") && Says(result, "Free up disk space") && Line(result, "category") == "no free space");
}

// ---------------------------------------------------------------- the diagnostics ---

void SystemCode() {
    for (const std::errc error : {std::errc::io_error, std::errc::permission_denied, std::errc::no_such_device}) {
        for (Fault fault : {kFaults[0], kFaults[2], kFaults[4]}) {
            fault.error = error;
            const Site port;
            const InstallResult result = Failed(port, fault);
            const installfs::FsError& told = result.access.failed() ? result.access : result.cause;
            CHECK(told.code == error && told.operation == fault.operation);
            CHECK(Line(result, "system").starts_with("error " + std::to_string(static_cast<int>(error)) + ": ") && Line(result, "operation") == fault.operation);
        }
    }
}
// Writing fails, and then so does deleting the temporary files.
InstallResult FailsTwice(const Port& port) {
    SetUp(port);
    const fs::path package = Put(port, kPackage, "game", NewGame());
    const Faults faults([](std::string_view operation, const fs::path& path) {
        if (operation == "write" && path.filename() == kArchive) {
            return std::make_error_code(std::errc::io_error);
        }
        const bool cleaning = operation == "remove" && Has(Utf8(path), ".install-temp") && Exists(path / kArchive);
        return cleaning ? std::make_error_code(std::errc::device_or_resource_busy) : std::error_code();
    });
    return Install(port, kPackage, package, kBase, Replacing());
}
void FirstErrorKept() {
    const Site port;
    const InstallResult result = FailsTwice(port);
    CHECK(Expect(result, Status::kWriteFailed) && result.cause.operation == "write" && result.cause.code == std::errc::io_error);
    CHECK(Line(result, "operation") == "write" && Holds(port, Usa(), UsaGame()));
}
void CleaningErrorApart() {
    const Site port;
    const InstallResult result = FailsTwice(port);
    CHECK(Line(result, "temporary files").starts_with("some could not be removed: error "));
    CHECK(FinishInterruptedInstalls(port.roots(), Known()) && port.Clean() && Holds(port, Usa(), UsaGame()));
}
void Percent() {
    InstallResult result;
    CHECK(PercentDone(result).empty());
    const std::tuple<uint64_t, uint64_t, const char*> cases[] = {{0, 10, "0%"}, {3, 10, "30%"}, {299, 1000, "29%"}, {10, 10, "100%"}, {3ull << 61, 7ull << 61, "42%"}};
    for (const auto& [done, total, text] : cases) {
        result.bytes_done = done;
        result.bytes_total = total;
        CHECK(PercentDone(result) == text);
    }
}
void Position() {
    const Site port;
    const Crafted package(NewGame());
    const fs::path file = package.In(port);
    uint64_t before = 0;
    size_t written = 0; // each small file is read and written at once
    const Faults faults([&](std::string_view operation, const fs::path&) {
        return operation == "read file" && written == 3 ? std::make_error_code(std::errc::io_error) : std::error_code();
    });
    InstallHooks hooks;
    hooks.progress = [&](uint64_t done, uint64_t) {
        ++written;
        before = done;
        return true;
    };
    const InstallResult result = InstallGame(kPackage, file, port.roots(), hooks, Known());
    REQUIRE(Expect(result, Status::kReadFailed) && !result.file.empty() && package.layout.first.contains(result.file));
    CHECK(result.fault.offset == package.At(result.file) && result.bytes_done == before);
    CHECK(Line(result, "position").starts_with("offset " + std::to_string(package.At(result.file)) + ", expected "));
    CHECK(Line(result, "blocks") == "first " + std::to_string(package.layout.first.at(result.file)) + ", count " + std::to_string(result.fault.block_count) +
                                        ", at " + std::to_string(result.fault.block));
}
void NothingPrivate() {
    for (const Fault& fault : kFaults) {
        const Site port(Usa(), "ana.silva");
        const InstallResult result = Failed(port, fault);
        CHECK(Expect(result, fault.status) && Shareable(port, result));
        CHECK(Has(AttemptOf(result).text, "The installation failed during: "));
    }
    const Site port(Usa(), "ana.silva");
    InstallHooks failing;
    failing.build_image = [](const fs::path&, const fs::path&) -> std::string { throw std::runtime_error("no memory"); };
    const InstallResult unexpected = Install(port, kPackage, Put(port, kPackage, "game", UsaGame()), kBase, failing);
    CHECK(Expect(unexpected, Status::kUnexpected) && Shareable(port, unexpected) && port.GameFiles().empty() && port.Clean());
}

// ---------------------------------------------------------------- the notice ---

class NoticePage {
public:
    NoticePage(float scale, const InstallResult& result) : ui_({1280, 720}, scale) {
        fonts_ = trg::LoadSystemFonts(trg::layout::kTextBody);
        std::shared_ptr<const IncidentPackage> package;
        if (const auto attempt = ReportOfAttempt(result, kLogName)) {
            const ReportFacts facts{"0.1.0", "Not identified", "", "", "", "Windows 11"};
            package = std::make_shared<const IncidentPackage>(BuildAttemptPackage(AttemptDescription(*attempt), *attempt, facts, {}).value());
        }
        notice_.Show(DescribeInstall(result), package, folder_.path());
        trg::LauncherConfig config;
        config.settings = &settings_;
        config.theme = trg::Theme::Midnight();
        config.fonts = fonts_;
        trg::Page page;
        page.name = "Play";
        page.draw = [this](trg::Ui& ui) { Draw(ui); };
        config.pages.push_back(std::move(page));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(4);
    }
    // The first button, "View diagnostics".
    void Open(ImGuiKey key) {
        focus_ = true;
        Frames(3);
        ImGui::GetIO().AddKeyEvent(key, true);
        Frames(3);
        ImGui::GetIO().AddKeyEvent(key, false);
        Frames(3);
    }
    float height() const { return height_; }
    bool fits() const { return fits_; }

private:
    void Draw(trg::Ui& ui) {
        if (focus_) {
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
            focus_ = false;
        }
        const float top = ImGui::GetCursorPosY();
        notice_.Draw(ui);
        height_ = ImGui::GetCursorPosY() - top;
        const ImGuiWindow* window = ImGui::GetCurrentWindow();
        fits_ = window->DC.CursorMaxPos.x <= window->WorkRect.Max.x + 1;
    }
    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            ui_.Frame([this] { launcher_->Frame(); });
        }
    }

    TempFolder folder_;
    HeadlessUi ui_;
    trg::MemorySettings settings_;
    trg::Fonts fonts_;
    InstallFailureNotice notice_;
    std::unique_ptr<trg::Launcher> launcher_;
    float height_ = 0;
    bool focus_ = false, fits_ = false;
};
void NoticeAt(float scale) {
    const Site port, other;
    const InstallResult results[] = {RefuseGame(Asia("01.00"), Status::kUnsupportedBuild), Failed(port, kFaults[1]), Failed(other, kFaults[0])};
    for (const InstallResult& result : results) {
        for (const ImGuiKey key : {ImGuiKey_Enter, ImGuiKey_GamepadFaceDown}) {
            NoticePage page(scale, result);
            const float closed = page.height();
            CHECK(closed > 0 && page.fits());
            page.Open(key);
            CHECK(page.height() > closed + 50 * scale && page.fits());
        }
    }
}
void NoticeAt100() { NoticeAt(1.0f); }
void NoticeAt150() { NoticeAt(1.5f); }
void NoticeAt225() { NoticeAt(2.25f); }
void NoticeAt300() { NoticeAt(3.0f); }

// ---------------------------------------------------------------- the nine builds ---

// From both kinds of package and from a folder; then with a file missing, repaired from the same source.
void InstallsAndRepairs(std::string_view key) {
    const GameBuild& build = Of(key);
    const GameBuild* base = BaseBuildOf(build, Known());
    const Files own = base ? LabUpdate(build) : LabGame(build), whole = base ? Overlay(LabGame(*base), own) : own;
    for (const bool compressed : {false, true}) {
        const Site port(build);
        if (base) {
            SetUp(port, *base);
        }
        const auto source = [&](InstallSource from) {
            return from == kFolder ? port.Source("game", own) : Crafted(own, {.compressed = compressed}).In(port);
        };
        const InstallSource from = compressed ? kPackage : kFolder;
        const PackageKind kind = base ? kUpdate : kBase;
        CHECK(Expect(Install(port, kPackage, source(kPackage), kind), Status::kInstalled) && Holds(port, build, whole));
        Remove(port.Paths(build).app0 / build.regional_archive);
        Remove(port.Paths(build).image_dir / "boot.bin");
        CHECK(!Ready(port, build));
        const InstallResult repaired = Install(port, from, source(from), kind);
        CHECK(Expect(repaired, Status::kInstalled) && repaired.repaired && repaired.kept.empty() && Holds(port, build, whole));
        CHECK(LastPreparedBuild(port.roots(), Known()) == &build && (!base || Holds(port, *base, LabGame(*base))));
    }
}
void Usa100() { InstallsAndRepairs(kUsa100); }
void Usa101() { InstallsAndRepairs("CUSA19610-1.01"); }
void Usa102() { InstallsAndRepairs("CUSA19610-1.02"); }
void Europe100() { InstallsAndRepairs(kEurope100); }
void Europe101() { InstallsAndRepairs(kEurope101); }
void Japan100() { InstallsAndRepairs(kJapan100); }
void Japan103() { InstallsAndRepairs("CUSA10602-1.03"); }
void Japan104() { InstallsAndRepairs("CUSA10602-1.04"); }
void Asia100() { InstallsAndRepairs(kAsia100); }

void CanonicalVariants() {
    for (const GameBuild& build : Known()) {
        CHECK(Identified(LabEboot(build, kSameSizeComment), build).kind == FileKind::kEquivalent);
        CHECK(!Identified(LabEboot(build, kCodeByte), build).accepted());
    }
}
void OtherPackagings() {
    const Site port(Update());
    SetUp(port, Base());
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "update", OlderUpdate()), kUpdate), Status::kInstalled));
    CHECK(Holds(port, Update(), Overlay(LabGame(Base()), OlderUpdate())));
}
void FromBoth(InstallSource from) {
    const Site port;
    const fs::path source = Put(port, from, "game", UsaGame());
    const Snapshot before = Take(port.temp() / "player");
    CHECK(Expect(Install(port, from, source, kBase), Status::kInstalled) && Holds(port, Usa(), UsaGame()) && Take(port.temp() / "player") == before);
    CHECK(Expect(Install(port, from, source, kBase), Status::kUpToDate));
}
void FromFolder() { FromBoth(kFolder); }
void FromPackage() { FromBoth(kPackage); }
void JointInstallation() {
    InstallsPair(Reported(), OlderUpdate());
    const Site port(Update()); // over an incomplete one, with a file of somebody's in it
    const Pair pair(port, Reported(), OlderUpdate());
    REQUIRE(Join(port, pair.base, pair.update).ok());
    Remove(port.Paths(Update()).app0 / kArchive);
    WriteTree(port.Paths(Update()).app0, kOthers);
    const InstallResult result = Join(port, pair.base, pair.update);
    CHECK(Expect(result, Status::kInstalled) && result.repaired && Holds(port, Update(), Overlay(Reported(), OlderUpdate())));
    CHECK(ReadTree(KeptGame(port, Update())) == kOthers);
}
// Problem A of report 13S-FHA699 is the European executable of reports 03.
void EuropeanVariant() {
    const ReportedVariant* variant = ReportedVariantOf(Find(SupportedBuilds(), kEurope100), kReportedEboot);
    CHECK(variant && std::string_view(variant->modules[0]).starts_with("563d2245"));
    const InstallResult result = RefuseGame(Reported(), Status::kUnsupportedBuild);
    CHECK(result.completing_update == &Update() && Says(result, "with your own update 1.01"));
}
void UnknownExecutables() {
    for (const GameBuild& build : Known()) {
        const Site port(build);
        SetUp(port, build);
        Refuse(port, kFolder, port.Source("game", WithEboot(LabGame(build), LabEboot(build, kCodeByte))), PackageKind::kAny, Status::kUnknownExecutable, Replacing());
    }
}
void UpdatesApart() {
    const Site port;
    const GameBuild &first = Of("CUSA19610-1.01"), &second = Of("CUSA19610-1.02");
    SetUp(port);
    for (const GameBuild* update : {&first, &second}) {
        REQUIRE(Install(port, kPackage, Put(port, kPackage, "update", LabUpdate(*update)), kUpdate).ok());
    }
    const Files base = ReadTree(port.Paths(Usa()).app0), other = ReadTree(port.Paths(second).app0);
    Remove(port.Paths(first).app0 / "ROBO_PATCH_US.CPK");
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "update", LabUpdate(first)), kUpdate), Status::kInstalled) && Ready(port, first));
    CHECK(ReadTree(port.Paths(Usa()).app0) == base && ReadTree(port.Paths(second).app0) == other);
    Remove(port.Paths(Usa()).app0 / kArchive); // a hard link less: the updates keep theirs
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "game", UsaGame()), kBase), Status::kInstalled) && Ready(port, first) && Ready(port, second));
}
void OtherRegions() {
    const Site port;
    SetUp(port);
    for (const char* key : {kEurope100, kJapan100, kAsia100}) {
        SetUp(port, Of(key));
    }
    Remove(port.Paths(Usa()).app0 / kArchive);
    const fs::path package = Put(port, kPackage, "game", UsaGame());
    const auto others = [&] {
        return std::ranges::all_of(std::initializer_list<const char*>{kEurope100, kJapan100, kAsia100}, [&](const char* key) { return Holds(port, Of(key), LabGame(Of(key))); });
    };
    {
        const Faults faults(FailOn("write", kArchive, std::errc::io_error));
        CHECK(!Install(port, kPackage, package, kBase).ok() && others());
    }
    CHECK(Expect(Install(port, kPackage, package, kBase), Status::kInstalled) && Ready(port, Usa()) && others());
}
// 0.1.0 wrote the same marker and folders: a whole installation of it goes on, an interrupted one is put in order.
void Installed010() {
    const Site port;
    SetUp(port);
    const std::string marker = "{\n  \"layers\": [\n    \"D:/game.pkg\"\n  ],\n  \"description\": \"CUSA19610 1.00\",\n  \"link\": 0,\n  \"copy\": 25,\n"
                               "  \"replaced\": 0,\n  \"version\": \"1.00\",\n  \"scope\": \"full\"\n}";
    Write(port.Paths(Usa()).app0 / kPreparedMarker, marker);
    CHECK(Ready(port, Usa()) && Expect(Install(port, kPackage, Put(port, kPackage, "game", UsaGame()), kBase), Status::kUpToDate));
    CHECK(Read(port.Paths(Usa()).app0 / kPreparedMarker) == marker);
    WriteTree(Beside(port.Paths(Usa()).app0, ".install-temp"), {{kArchive, "half"}});
    CHECK(FinishInterruptedInstalls(port.roots(), Known()) && port.Clean() && Holds(port, Usa(), UsaGame()));
}
// The same decisions have to come out of the Windows and the Linux build of this program.
void SameDecisions() {
    const Site port;
    std::string table;
    const auto add = [&](const InstallResult& result) { table += std::to_string(static_cast<int>(result.status)) + (result.repaired ? "r" : "") + (result.kept.empty() ? " " : "k "); };
    const fs::path game = Put(port, kPackage, "game", UsaGame()), update = Put(port, kPackage, "update", LabUpdate(Of("CUSA19610-1.02")));
    add(Install(port, kPackage, update, kBase));
    add(Install(port, kPackage, update, kUpdate));
    add(Install(port, kPackage, game, kBase));
    add(Install(port, kPackage, game, kBase));
    Remove(port.Paths(Usa()).app0 / kArchive);
    WriteTree(port.Paths(Usa()).image_dir, kOthers);
    add(Install(port, kPackage, update, kUpdate));
    add(Install(port, kPackage, game, kBase));
    add(Install(port, kPackage, update, kUpdate));
    add(Install(port, kPackage, Put(port, kPackage, "asia", Asia("01.00")), kBase));
    const auto code = [](Status status, const char* rest = "") { return std::to_string(static_cast<int>(status)) + rest + " "; };
    CHECK(table == code(Status::kExpectedBasePackage) + code(Status::kUpdateNeedsBase) + code(Status::kInstalled) + code(Status::kUpToDate) +
                       code(Status::kUpdateNeedsBase) + code(Status::kInstalled, "rk") + code(Status::kInstalled) + code(Status::kUnsupportedBuild));
}

constexpr Scenario kScenarios[] = {
    {1, "CUSA18093 VERSION 01.00, report 13S-2HFTUB", Asia0100},
    {2, "CUSA18093 VERSION 01.01, supported", Asia0101},
    {3, "CUSA18093 VERSION 01.02, known", Asia0102},
    {4, "one APP_VER, other VERSIONs", SameAppVer},
    {5, "a Japanese name on the Asian game", JapaneseNameAsianContent},
    {6, "an Asian name on the Japanese game", AsianNameJapaneseContent},
    {7, "the package under other names", Renamed},
    {8, "Chinese names", ChineseName},
    {9, "Japanese names", JapaneseName},
    {10, "Unicode in every folder", UnicodePath},
    {11, "an unknown executable", UnknownExecutableRefused},
    {12, "an equivalent executable", EquivalentExecutable},
    {13, "a difference in what is loaded", OtherLoadedCode},
    {14, "an unknown module", UnknownModule},
    {15, "a module of another region", ModulesOfAnotherRegion},
    {16, "the three modules in the diagnosis", ThreeModules},
    {17, "a diagnosis without names and paths", SanitizedDiagnosis},
    {18, "no part of it needs a connection", NoConnection},
    {19, "nothing is installed after a refusal", NothingInstalledAfterRefusal},
    {20, "the supported builds as they were", SupportedAsBefore},
    {21, "a first installation", FirstInstallation},
    {22, "over a valid installation", ValidReinstallation},
    {23, "over an empty game folder", EmptyGameFolder},
    {24, "over an empty image folder", EmptyImageFolder},
    {25, "over a game folder alone", OnlyGameFolder},
    {26, "over an image folder alone", OnlyImageFolder},
    {27, "without ROBO_US.CPK, report 13S-YGD8FB", WithoutArchive},
    {28, "without boot.bin", WithoutBootImage},
    {29, "without the marker", WithoutMarker},
    {30, "with an old marker", OldMarker},
    {31, "with an invalid marker", InvalidMarker},
    {32, "a false marker among other files", FalseMarker},
    {33, "interrupted while unpacking", InterruptedUnpacking},
    {34, "interrupted while preparing", InterruptedPreparation},
    {35, "interrupted while publishing", InterruptedPublication},
    {36, "the recovery at the next start loses nothing", RecoveredWithoutLoss},
    {37, "refused five times, then installed", RefusedFiveTimes},
    {38, "other files in the game folder", OthersInGameFolder},
    {39, "other files in the image folder", OthersInImageFolder},
    {40, "other files in subfolders, twice", OthersInSubfolders},
    {41, "a folder without permission", WithoutPermission},
    {42, "a file in use", FileInUse},
    {43, "a file in place of a folder", FileInPlaceOfAFolder},
    {44, "a link in place of a folder", LinkInPlaceOfAFolder},
    {45, "links or junctions inside a folder", LinkInsideAFolder},
    {46, "a hard link to a file elsewhere", HardLinkToAnotherFile},
    {47, "the source inside the destination", SourceInsideDestination},
    {48, "no space", NoSpace},
    {49, "cancelled", Cancelled},
    {50, "two installations at once", TwoAtOnce},
    {51, "an update chosen as the base game", UpdateAsBase},
    {52, "the base game chosen as an update", BaseAsUpdate},
    {53, "an update without a valid base game", UpdateWithoutBase},
    {54, "the old installation after every failure", OldInstallationKept},
    {55, "saves, mods and settings after a repair", PlayersFiles},
    {96, "an error of the selected package", OriginFails},
    {97, "an error of the port's folder", DestinationFails},
    {98, "the folder that is named", RightFolder},
    {99, "told: the installation is incomplete", IncompleteTold},
    {100, "told: it was repaired", RepairTold},
    {101, "told: this is an update", WrongUpdateTold},
    {102, "told: this is the Asian version", AsiaTold},
    {103, "told: the package is cut", TruncatedTold},
    {104, "told: the system could not read", ReadErrorTold},
    {105, "told: there is no space", NoSpaceTold},
    {106, "the system's code", SystemCode},
    {107, "the first error stays", FirstErrorKept},
    {108, "an error of the cleaning has its own line", CleaningErrorApart},
    {109, "the percentage", Percent},
    {110, "the position in the package", Position},
    {111, "nothing private in a report", NothingPrivate},
    {112, "the notice at 100%", NoticeAt100},
    {113, "the notice at 150%", NoticeAt150},
    {114, "the notice at 225%", NoticeAt225},
    {115, "the notice at 300%", NoticeAt300},
    {116, "USA 1.00", Usa100},
    {117, "USA 1.01", Usa101},
    {118, "USA 1.02", Usa102},
    {119, "Europe 1.00", Europe100},
    {120, "Europe 1.01", Europe101},
    {121, "Japan 1.00", Japan100},
    {122, "Japan 1.03", Japan103},
    {123, "Japan 1.04", Japan104},
    {124, "Asia, VERSION 01.01", Asia100},
    {125, "the canonical identities", CanonicalVariants},
    {126, "the update for older firmware", OtherPackagings},
    {127, "from a folder", FromFolder},
    {128, "from a package", FromPackage},
    {129, "a base game with its update", JointInstallation},
    {130, "the European variant, also in report 13S-FHA699", EuropeanVariant},
    {131, "unknown executables of the nine builds", UnknownExecutables},
    {132, "the updates apart from each other", UpdatesApart},
    {133, "the other regions stay", OtherRegions},
    {134, "an installation of 0.1.0", Installed010},
    {135, "the same decisions on every system", SameDecisions},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, installations", argc, argv); }
