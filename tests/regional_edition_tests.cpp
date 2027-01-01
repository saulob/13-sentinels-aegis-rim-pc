// Issues 3 and 5: the two Asian editions of CUSA18093. The one with VERSION 01.02 is recognized and never installed; as
// if it had been validated, a made-up tenth build shows that both can be installed without disturbing each other.
#include "edition_real.h"
#include "real_files.h"

#include <chrono>

#ifndef _WIN32
#include <sys/wait.h>
#endif

using namespace edition;

namespace {

using Status = InstallStatus;

constexpr InstallSource kSources[] = {kFolder, kPackage};

const GameBuild& Old() { return Find(WithEdition(), kAsia100); }
const GameBuild& New() { return Find(WithEdition(), kAsia102); }
Files OldGame() { return LabGame(LabBuild(kAsia100)); }

InstallResult InstallAny(const Port& port, InstallSource from, const fs::path& path, std::span<const GameBuild> builds = WithEdition(),
                         InstallHooks hooks = {}, PackageKind kind = kBase) {
    hooks.expected = kind;
    return FollowedInstall(port, from, path, std::move(hooks), builds);
}
bool Ready(const Port& port, const GameBuild& build, std::span<const GameBuild> builds = WithEdition()) {
    const GameCheck check = CheckGameFiles(port.Paths(build), builds);
    return check.state == GameFileState::kValid && check.build == &build;
}
bool Holds(const Port& port, const GameBuild& build, const Files& files) {
    Files installed = ReadTree(port.Paths(build).app0);
    return Ready(port, build) && installed.erase(kPreparedMarker) == 1 && installed == files;
}
std::string ActiveOf(const Port& port, std::span<const GameBuild> builds = WithEdition()) {
    const GameBuild* build = LastPreparedBuild(port.roots(), builds);
    return build ? BuildKey(*build) : std::string();
}
void InstallBoth(const Port& port) {
    const About preparing("installing both editions");
    REQUIRE(Expect(InstallAny(port, kFolder, Put(port, kFolder, "old edition", OldGame())), Status::kInstalled));
    REQUIRE(Expect(InstallAny(port, kFolder, Put(port, kFolder, "new edition", TheEdition())), Status::kInstalled));
    REQUIRE(Holds(port, Old(), OldGame()));
    REQUIRE(Holds(port, New(), TheEdition()));
}

void RefusedEverywhere(const Files& game, const std::function<void(const InstallResult& result, InstallSource from)>& look) {
    const Port port;
    for (const InstallSource from : kSources) {
        const About source(By(from));
        const fs::path path = Put(port, from, "game", game);
        for (const PackageKind kind : {kBase, kUpdate}) {
            look(Refused(port, from, path, kind, Status::kUnsupportedBuild), from);
        }
        CHECK(!port.Installed(LabBuild(kAsia100)));
    }
}

size_t Count(std::string_view text, std::string_view part) {
    size_t count = 0;
    for (size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + part.size())) {
        ++count;
    }
    return count;
}

// ---------------------------------------------------------------- the identity ---

void OldEdition() {
    CHECK(OldSfo() == GameSfo(LabBuild(kAsia100)));
    for (const std::span<const GameBuild> builds : {SupportedBuilds(), Labs(), WithEdition()}) {
        const GameCheck folder = CheckSfoIdentity(OldSfo(), builds), package = CheckPackageIdentity(OldSfo(), builds);
        CHECK(folder.state == GameFileState::kValid && folder.build == &Find(builds, kAsia100));
        CHECK(package.state == GameFileState::kValid && package.build == folder.build && package.layer == 0);
    }
    CHECK(EditionOfSfo(OldSfo()) == nullptr);
}

void NewEdition() {
    const RecognizedEdition* edition = EditionOfSfo(AsiaSfo());
    CHECK(RecognizedEditions().size() == 2);
    CHECK(edition == &RecognizedEditions().front());
    CHECK(edition && std::string_view(edition->label) == kEditionLabel && std::string_view(edition->region) == "Asia");
    for (const std::span<const GameBuild> builds : {SupportedBuilds(), Labs()}) {
        const GameCheck folder = CheckSfoIdentity(AsiaSfo(), builds), package = CheckPackageIdentity(AsiaSfo(), builds);
        CHECK(folder.state == GameFileState::kDifferentVersion && folder.detail == "param.sfo VERSION is 01.02");
        CHECK(package.state == GameFileState::kDifferentVersion &&
              package.detail == "param.sfo APP_VER 01.00 / VERSION 01.02 is not part of a supported build");
    }
    CHECK(CheckSfoIdentity(AsiaSfo(), WithEdition()).build == &New());
    CHECK(CheckPackageIdentity(AsiaSfo(), WithEdition()).state == GameFileState::kValid);
    CHECK(CheckPackageIdentity(AsiaSfo(), WithEdition()).build == &New());
}

void ToldApart() {
    const std::string old = OldSfo(), fresh = AsiaSfo();
    for (const char* key : {"TITLE", "TITLE_ID", "CONTENT_ID", "APP_VER", "CATEGORY"}) {
        CHECK(!SfoString(old, key).empty() && SfoString(old, key) == SfoString(fresh, key));
    }
    CHECK(SfoString(old, "VERSION") == "01.01" && SfoString(fresh, "VERSION") == "01.02");
    CHECK(BuildKey(Old()) == kAsia100 && BuildKey(New()) == kAsia102);
    CHECK(CodeBuildKey(Old()) == kAsia100 && CodeBuildKey(New()) == kAsia102);
    CHECK(!SameEdition(Old(), New()) && SameEdition(Old(), Old()) && SameEdition(New(), New()));
    for (const GameBuild* build : {&Old(), &New()}) {
        CHECK(!IsUpdateBuild(*build) && !BaseBuildOf(*build, WithEdition()));
    }
}

void CategoryGd() {
    RefusedEverywhere(TheEdition(), [](const InstallResult& result, InstallSource) {
        CHECK(result.diagnosed.edition == &RecognizedEditions().front());
        CHECK(HasLine(result.diagnostics, "  CATEGORY: gd"));
        CHECK(HasLine(result.diagnostics, "  this is a base game package or folder (CATEGORY gd)"));
        CHECK(HasLine(result.diagnostics, "  update layer: none; VERSION tells editions of the base game apart, an update has CATEGORY gp"));
        const InstallMessage message = DescribeInstall(result);
        CHECK(message.title == std::string("Known edition, not supported yet: ") + kEditionLabel);
        CHECK(Has(message.text, "nothing was installed") && Has(message.text, "no game files are"));
        CHECK(!Has(message.title + message.text, "Ready") && !Has(message.text, "update"));
    });
}

void NotAnUpdate() {
    const std::string update = AsiaSfo({.category = "gp"});
    CHECK(EditionOfSfo(update) == nullptr);
    for (const std::span<const GameBuild> builds : {SupportedBuilds(), Labs(), WithEdition()}) {
        CHECK(CheckPackageIdentity(update, builds).state == GameFileState::kDifferentVersion);
    }
    CHECK(CheckPackageIdentity(AsiaSfo({.version = "01.01", .category = "gp"}), Labs()).state == GameFileState::kDifferentVersion);
    RefusedEverywhere(Overlay(TheEdition(), {{"sce_sys/param.sfo", update}}), [](const InstallResult& result, InstallSource) {
        CHECK(!result.diagnosed.edition);
        CHECK(HasLine(result.diagnostics, "  this is an update package or folder (CATEGORY gp)"));
        CHECK(!Has(Joined(result.diagnostics), "Known edition"));
        CHECK(!Has(DescribeInstall(result).title, "Known edition"));
    });
}

void ContentId() {
    CHECK(std::string_view(RecognizedEditions().front().content_id) == kAsiaContentId);
    CHECK(std::string_view(LabBuild(kAsia100).content_id) == kAsiaContentId);
    CHECK(SfoString(AsiaSfo(), "CONTENT_ID") == kAsiaContentId);
    CHECK(HasLine(Diagnose(TheEdition()).lines, std::string("  CONTENT_ID: ") + kAsiaContentId));
}

void OtherContentId() {
    for (const char* content : {"EP0177-CUSA18093_00-13K0000000000000", "HP0177-CUSA18093_01-13K0000000000000",
                                "HP0177-CUSA18093_00-13SENTINELS00000", "hp0177-cusa18093_00-13k0000000000000", ""}) {
        for (const char* version : {"01.01", "01.02"}) {
            const std::string sfo = AsiaSfo({.version = version, .content_id = content});
            CHECK(EditionOfSfo(sfo) == nullptr);
            for (const std::span<const GameBuild> builds : {SupportedBuilds(), WithEdition()}) {
                const GameCheck folder = CheckSfoIdentity(sfo, builds), package = CheckPackageIdentity(sfo, builds);
                CHECK(folder.state == GameFileState::kDifferentVersion && folder.detail.starts_with("param.sfo CONTENT_ID is "));
                CHECK(package.state == GameFileState::kDifferentVersion && package.detail.starts_with("param.sfo CONTENT_ID is "));
            }
        }
    }
    const std::string other = AsiaSfo({.content_id = "EP0177-CUSA18093_00-13K0000000000000"});
    RefusedEverywhere(Overlay(TheEdition(), {{"sce_sys/param.sfo", other}}), [](const InstallResult& result, InstallSource) {
        CHECK(!result.diagnosed.edition);
        CHECK(DescribeInstall(result).title == "13 Sentinels: Aegis Rim version not supported yet");
    });
}

void UnknownAppVer() {
    for (const char* app_ver : {"01.01", "01.02", "02.00", "1.00", ""}) {
        for (const char* version : {"01.01", "01.02"}) {
            const std::string sfo = AsiaSfo({.app_ver = app_ver, .version = version});
            CHECK(EditionOfSfo(sfo) == nullptr);
            for (const std::span<const GameBuild> builds : {SupportedBuilds(), WithEdition()}) {
                const GameCheck folder = CheckSfoIdentity(sfo, builds);
                CHECK(folder.state == GameFileState::kDifferentVersion && folder.detail.starts_with("param.sfo APP_VER is "));
                CHECK(CheckPackageIdentity(sfo, builds).state == GameFileState::kDifferentVersion);
            }
        }
    }
}

void UnknownVersion() {
    for (const char* version : {"01.03", "01.20", "1.00", "1.02", ""}) {
        const std::string sfo = AsiaSfo({.version = version});
        CHECK(EditionOfSfo(sfo) == nullptr);
        for (const std::span<const GameBuild> builds : {SupportedBuilds(), WithEdition()}) {
            const GameCheck folder = CheckSfoIdentity(sfo, builds);
            CHECK(folder.state == GameFileState::kDifferentVersion && folder.detail.starts_with("param.sfo VERSION is "));
            CHECK(CheckPackageIdentity(sfo, builds).state == GameFileState::kDifferentVersion);
        }
        const UnsupportedReport report = Diagnose(Overlay(TheEdition(), {{"sce_sys/param.sfo", sfo}}));
        CHECK(report.recognized && !report.game.edition);
        CHECK(report.game.name == std::string("CUSA18093 APP_VER 01.00 VERSION ") + (*version ? version : "(missing)"));
    }
}

// ------------------------------------------------------------- the reported files ---

void ReportedExecutable() {
    const RecognizedEdition& edition = RecognizedEditions().front();
    CHECK(std::string_view(edition.eboot_sha256) == kReportedEboot.sha256);
    CHECK(SupportedBuilds().size() == 9);
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(!IsBuildExecutable(build, kReportedEboot.sha256));
        CHECK(!IsBuildCanonical(build, kReportedEboot.sha256));
    }
    CHECK(Count(Read(SourceFolder() / "launcher" / "game_profile.cpp"), kReportedEboot.sha256) == 1);
    CHECK(HasLine(Diagnose(TheEdition()).lines, "  eboot.bin: another than the one reported for this edition"));
    OnRealEdition([](const GameSource& source, const std::string& sfo) {
        const GameExecutables files = ReadExecutables(source, sfo, SupportedBuilds());
        CHECK(files.eboot.read && files.eboot.identity.sha256 == kReportedEboot.sha256);
        CHECK(!files.eboot.identity.accepted());
    });
}

void ReportedSize() {
    const RecognizedEdition& edition = RecognizedEditions().front();
    CHECK(edition.eboot.size == kReportedEboot.size && std::string_view(edition.eboot.name) == kReportedEboot.name);
    std::string same_size = TheEdition().at("eboot.bin");
    same_size.resize(kReportedEboot.size);
    CHECK(!Identify(std::string(kReportedEboot.size, '\0'), LabBuild(kAsia100)).accepted());
    CHECK(!Identify(same_size, LabBuild(kAsia100)).accepted());
    const std::vector<std::string> lines = Diagnose(WithEboot(TheEdition(), same_size)).lines;
    CHECK(HasLine(lines, "eboot.bin: 14687079 bytes, SHA-256 " + Sha256(same_size)));
    CHECK(HasLine(lines, "  eboot.bin: another than the one reported for this edition"));
}

void ReportedModules() {
    const RecognizedEdition& edition = RecognizedEditions().front();
    CHECK(edition.modules.size() == std::size(kReportedModules));
    size_t compared = 0;
    for (size_t i = 0; i < std::size(kReportedModules); ++i) {
        const ReportedFile& reported = kReportedModules[i];
        CHECK(std::string_view(kBundledModules[i]) == reported.name && std::string_view(edition.modules[i]) == reported.sha256);
        CHECK(BuildsWithModule(i, reported.sha256).empty());
        for (const GameBuild& build : SupportedBuilds()) {
            const fs::path real = realfiles::PreparedGames() / build.folder / "sce_module" / reported.name;
            if (Exists(real)) {
                ++compared;
                CHECK(Sha256Hex(real) != reported.sha256);
            }
        }
    }
    if (!compared) {
        Skip("no prepared game (game\\prepared) whose modules the reported ones could be compared with");
    }
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    for (const ReportedFile& reported : kReportedModules) {
        CHECK(HasLine(lines, std::string("  ") + reported.name + ": another than the one reported for this edition"));
    }
    OnRealEdition([](const GameSource& source, const std::string& sfo) {
        const GameExecutables files = ReadExecutables(source, sfo, SupportedBuilds());
        for (size_t i = 0; i < files.modules.size(); ++i) {
            CHECK(files.modules[i].read && files.modules[i].identity.sha256 == kReportedModules[i].sha256);
            CHECK(files.modules[i].bytes.size() == kReportedModules[i].size);
        }
    });
}

void RegionalFiles() {
    const std::string required = std::string("Required files of ") + kEditionLabel + ": ";
    CHECK(HasLine(Diagnose(TheEdition()).lines, required + "11 of 11 present"));
    for (const ReportedFile& archive : kReportedArchives) {
        CHECK(HasLine(Diagnose(Without(TheEdition(), archive.name)).lines, required + "10 of 11 present, missing " + archive.name));
    }
    CHECK(HasLine(Diagnose(Without(Without(TheEdition(), "ROBO_PATCH2_TW.CPK"), "ROBO_KO.CPK")).lines,
                  required + "9 of 11 present, missing ROBO_KO.CPK, ROBO_PATCH2_TW.CPK"));
    CHECK(HasLine(Diagnose(Overlay(OldGame(), {{"sce_sys/param.sfo", AsiaSfo()}})).lines,
                  required + "7 of 11 present, missing ROBO_KO.CPK, ROBO_PATCH2_CN.CPK, ROBO_PATCH2_KO.CPK, ROBO_PATCH2_TW.CPK"));
}

void ArchiveInventory() {
    const RecognizedEdition& edition = RecognizedEditions().front();
    CHECK(edition.archives.size() == 6);
    std::map<std::string, uint64_t> sizes;
    for (size_t i = 0; i < std::size(kReportedArchives); ++i) {
        CHECK(std::string_view(edition.archives[i].name) == kReportedArchives[i].name);
        CHECK(edition.archives[i].size == kReportedArchives[i].size);
        sizes[kReportedArchives[i].name] = kReportedArchives[i].size;
    }
    const std::vector<std::string> made_up = Diagnose(TheEdition()).lines;
    const UnsupportedReport reported = DiagnoseUnsupportedBuild(MemorySource(TheEdition(), sizes), AsiaSfo(), Labs());
    for (const auto& [name, size] : sizes) {
        CHECK(HasLine(made_up, "  " + name + ": " + std::to_string(TheEdition().at(name).size()) + " bytes, reported with " + std::to_string(size)));
        CHECK(HasLine(reported.lines, "  " + name + ": " + std::to_string(size) + " bytes, the reported size"));
        CHECK(HasLine(Diagnose(Without(TheEdition(), name)).lines, "  " + name + ": missing"));
    }
    CHECK(Says(reported.lines, "a file that equals a reported one is not thereby validated"));
    CHECK(Says(reported.lines, "awaiting validation and not supported"));
    OnRealEdition([](const GameSource& source, const std::string&) {
        std::map<std::string, uint64_t> found;
        for (const SourceEntry& file : source.Files()) {
            found[file.path] = file.size;
        }
        for (const ReportedFile& archive : kReportedArchives) {
            CHECK(found[archive.name] == archive.size);
        }
    });
}

// ------------------------------------------------------------- mixed executables ---

InstallResult RefusedAsMixed(const Files& game, InstallSource from, std::string_view label) {
    const About source(By(from) + " with the executable of " + std::string(label));
    const Port port;
    InstallBoth(port);
    const Files before = port.GameFiles();
    InstallResult result = InstallAny(port, from, Put(port, from, "mixed", game), WithEdition(), Replacing());
    CHECK(Expect(result, Status::kMixedFiles));
    CHECK(Has(result.mixed, std::string("eboot.bin is from ") + std::string(label)));
    CHECK(port.GameFiles() == before && port.UserFilesIntact() && port.Clean());
    return result;
}

void OtherRegionsExecutable() {
    for (const char* key : {kUsa100, "CUSA19620-1.00", "CUSA10602-1.04"}) {
        const GameBuild& other = LabBuild(key);
        const Files game = WithEboot(TheEdition(), LabEboot(other));
        const std::string line = std::string("  eboot.bin is the executable of ") + other.label +
                                 ", but param.sfo names no supported build: the executable or the update is stale or mismatched";
        RefusedEverywhere(game, [&](const InstallResult& result, InstallSource) {
            CHECK(HasLine(result.diagnostics, line));
            CHECK(HasLine(result.diagnostics, "  compatibility refused: the executable of another build than param.sfo names"));
        });
        for (const InstallSource from : kSources) {
            RefusedAsMixed(game, from, other.label);
        }
    }
}

void OldExecutableNewMetadata() {
    const Files game = WithEboot(TheEdition(), LabEboot(LabBuild(kAsia100)));
    RefusedEverywhere(game, [](const InstallResult& result, InstallSource) {
        CHECK(result.diagnosed.edition != nullptr);
        CHECK(Says(result.diagnostics, "eboot.bin is the executable of CUSA18093 1.00 Asia, but param.sfo names no supported build"));
    });
    for (const InstallSource from : kSources) {
        CHECK(Has(RefusedAsMixed(game, from, Old().label).mixed, New().label));
    }
}

void NewExecutableOldMetadata() {
    const Files game = WithEboot(OldGame(), EditionEboot());
    const Port port;
    Prepare(port, LabBuild(kAsia100));
    for (const InstallSource from : kSources) {
        const About source(By(from));
        const InstallResult result = Refused(port, from, Put(port, from, "game", game), kBase,
                                             from == kFolder ? Status::kUnknownExecutable : Status::kUnsupportedBuild);
        CHECK(!result.diagnosed.edition && result.diagnosed.name == LabBuild(kAsia100).label);
        CHECK(Says(result.diagnostics, "eboot.bin matches no supported executable"));
        CHECK(DescribeInstall(result).title == "Executable not recognized");
        CHECK(LabHolds(port, LabBuild(kAsia100), OldGame()));
        CHECK(Has(RefusedAsMixed(game, from, New().label).mixed, Old().label));
    }
}

// --------------------------------------------------------------- the installation ---

// What two builds of a table would share that each needs for itself.
std::vector<std::string> Collisions(std::span<const GameBuild> builds) {
    const GameRoots roots{"prepared", "image"};
    std::vector<std::string> problems;
    for (size_t i = 0; i < builds.size(); ++i) {
        for (size_t j = i + 1; j < builds.size(); ++j) {
            const GameBuild &a = builds[i], &b = builds[j];
            const GamePaths x = BuildPaths(roots, a), y = BuildPaths(roots, b);
            const PackageLayer &p = FinishedLayer(a), &q = FinishedLayer(b);
            const bool same_title = std::string_view(a.title_id) == b.title_id;
            const std::pair<bool, const char*> shared[] = {
                {BuildKey(a) == BuildKey(b), "key"},
                {x.app0 == y.app0, "game folder"},
                {x.image_dir == y.image_dir, "boot image folder"},
                {same_title && CodeBuildKey(a) == CodeBuildKey(b), "patch table"},
                {same_title && std::string_view(p.app_ver) == q.app_ver && std::string_view(p.sfo_version) == q.sfo_version, "param.sfo"},
                {same_title && (IsBuildExecutable(b, a.eboot_sha256) || IsBuildCanonical(b, a.eboot_canonical_sha256)), "executable"}};
            for (const auto& [found, what] : shared) {
                if (found) {
                    problems.push_back(what);
                }
            }
        }
    }
    return problems;
}

void BothEditions() {
    for (const InstallSource from : kSources) {
        const About source(By(from));
        const Port port;
        const fs::path old = Put(port, from, "old", OldGame()), fresh = Put(port, from, "new", TheEdition());
        CHECK(Expect(LabInstall(port, from, fresh, kBase), Status::kUnsupportedBuild));
        CHECK(port.GameFiles().empty());
        CHECK(Expect(InstallAny(port, from, fresh), Status::kInstalled));
        CHECK(Ready(port, New()) && !Ready(port, Old()));
        CHECK(Expect(InstallAny(port, from, old), Status::kInstalled));
        CHECK(Holds(port, Old(), OldGame()));
        CHECK(Holds(port, New(), TheEdition()));
        CHECK(port.UserFilesIntact() && port.Clean());
    }
}

void OwnFolders() {
    CHECK(Collisions(SupportedBuilds()).empty());
    CHECK(Collisions(WithEdition()).empty());
    const Port port;
    InstallBoth(port);
    const fs::path old = port.Paths(Old()).app0, fresh = port.Paths(New()).app0;
    CHECK(old.filename() == "CUSA18093-1.00" && fresh.filename() == "CUSA18093-1.00-v1.02" && old.parent_path() == fresh.parent_path());
    CHECK(LinkedFiles(old) == 0 && LinkedFiles(fresh) == 0);
    CHECK(Exists(old / kPreparedMarker) && Exists(fresh / kPreparedMarker));
}

void OwnBootImages() {
    const Port port;
    InstallBoth(port);
    const GamePaths old = port.Paths(Old()), fresh = port.Paths(New());
    CHECK(old.image_dir != fresh.image_dir);
    CHECK(Read(old.image_dir / "boot.bin") != Read(fresh.image_dir / "boot.bin"));
    CHECK(JsonString(Read(old.image_dir / "image.json"), "eboot_sha256") == Old().eboot_sha256);
    CHECK(JsonString(Read(fresh.image_dir / "image.json"), "eboot_sha256") == New().eboot_sha256);
}

void NoSharedCache() {
    const Port port;
    InstallBoth(port);
    const fs::path old = port.Paths(Old()).image_dir, fresh = port.Paths(New()).image_dir, aside = old.parent_path() / "aside";
    const auto swap = [&] {
        fs::rename(Long(old), Long(aside));
        fs::rename(Long(fresh), Long(old));
        fs::rename(Long(aside), Long(fresh));
    };
    swap();
    for (const GameBuild* build : {&Old(), &New()}) {
        const GameCheck check = CheckGameFiles(port.Paths(*build), WithEdition());
        CHECK(check.state == GameFileState::kDifferentVersion && check.detail == "the boot image was built from another eboot.bin");
    }
    swap();
    CHECK(Ready(port, Old()) && Ready(port, New()));
}

void SavesKept() {
    const Port port;
    const fs::path user = port.folder() / "user";
    Write(user / "savedata" / "1" / "CUSA18093" / "ROBO13" / "ROBO13.DAT", "a save of the Asian game");
    Write(user / "trophies" / "CUSA18093.dat", "trophies of the Asian game");
    const Snapshot before = Take(user);
    InstallBoth(port);
    CHECK(Expect(InstallAny(port, kFolder, Put(port, kFolder, "again", TheEdition()), WithEdition(), Replacing()), Status::kInstalled));
    CHECK(Take(user) == before);
    // One TITLE_ID, one save identity: neither edition gets folders of its own.
    CHECK(std::string_view(Old().title_id) == New().title_id && std::string_view(Old().content_id) == New().content_id);
}

void SettingsKept() {
    const Port port;
    const fs::path settings = port.folder() / "user" / "tsr.ini";
    Write(settings, "text_language = schinese\nskip_intro = 1\nresolution = 4K\n");
    const Snapshot before = Take(port.folder() / "user");
    InstallBoth(port);
    CHECK(Take(port.folder() / "user") == before);
    const Port refused;
    Prepare(refused, LabBuild(kAsia100));
    Refused(refused, kFolder, Put(refused, kFolder, "new", TheEdition()), kBase, Status::kUnsupportedBuild);
}

void Reinstall() {
    const Port port;
    InstallBoth(port);
    const std::pair<const GameBuild*, Files> editions[] = {{&Old(), OldGame()}, {&New(), TheEdition()}};
    for (const auto& [build, game] : editions) {
        const About edition(build->label);
        for (const InstallSource from : kSources) {
            const fs::path source = Put(port, from, "again", game);
            CHECK(Expect(InstallAny(port, from, source), Status::kUpToDate));
            REQUIRE(Expect(InstallAny(port, from, source, WithEdition(), Replacing()), Status::kInstalled));
        }
        const fs::path damaged = port.Paths(*build).app0 / "eboot.bin";
        REQUIRE(Exists(damaged));
        Write(damaged, "cut off");
        CHECK(!Ready(port, *build));
        CHECK(Expect(InstallAny(port, kFolder, port.temp() / "player" / "again"), Status::kInstalled));
        CHECK(Holds(port, Old(), OldGame()) && Holds(port, New(), TheEdition()));
    }
}

void Rollback() {
    const Port port;
    InstallBoth(port);
    const fs::path source = Put(port, kFolder, "again", TheEdition());
    const auto kept = [&](const InstallResult& result, Status status) {
        CHECK(Expect(result, status));
        CHECK(Holds(port, Old(), OldGame()) && Holds(port, New(), TheEdition()));
        CHECK(port.UserFilesIntact() && port.Clean());
    };
    InstallHooks failing = Replacing();
    failing.build_image = [](const fs::path&, const fs::path&) { return std::string("no boot image"); };
    kept(InstallAny(port, kFolder, source, WithEdition(), failing), Status::kPrepareFailed);

    const GamePaths paths = port.Paths(New());
    for (const fs::path& from : {paths.app0, paths.image_dir}) {
        bool failed = false;
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            if (operation == "rename" && path == from && !failed) {
                failed = true;
                return std::make_error_code(std::errc::no_space_on_device);
            }
            return std::error_code();
        });
        kept(InstallAny(port, kFolder, source, WithEdition(), Replacing()), Status::kWriteFailed);
        CHECK(failed);
    }
}

void Cancelled() {
    InstallHooks cancelling = Replacing();
    cancelling.progress = [](uint64_t, uint64_t) { return false; };
    for (const InstallSource from : kSources) {
        const About source(By(from));
        const Port port;
        const fs::path fresh = Put(port, from, "new", TheEdition());
        CHECK(Expect(InstallAny(port, from, fresh, WithEdition(), cancelling), Status::kCancelled));
        CHECK(port.GameFiles().empty() && port.Clean());
        InstallBoth(port);
        CHECK(Expect(InstallAny(port, from, fresh, WithEdition(), cancelling), Status::kCancelled));
        CHECK(Holds(port, Old(), OldGame()) && Holds(port, New(), TheEdition()));
        CHECK(port.UserFilesIntact() && port.Clean());
    }
}

void InstalledProtected() {
    const Port port;
    const GameBuild& old = LabBuild(kAsia100);
    Prepare(port, old);
    const Snapshot game = Take(port.Paths(old).app0), image = Take(port.Paths(old).image_dir);
    for (const InstallSource from : kSources) {
        const fs::path path = Put(port, from, "new", TheEdition());
        for (const PackageKind kind : {kBase, kUpdate}) {
            Refused(port, from, path, kind, Status::kUnsupportedBuild);
        }
    }
    CHECK(Take(port.Paths(old).app0) == game && Take(port.Paths(old).image_dir) == image);
    CHECK(LabHolds(port, old, OldGame()));
    CHECK(ActiveOf(port, Labs()) == kAsia100);
}

void OldEditionKept() {
    const Port port;
    REQUIRE(Expect(InstallAny(port, kFolder, Put(port, kFolder, "old", OldGame())), Status::kInstalled));
    const Snapshot game = Take(port.Paths(Old()).app0), image = Take(port.Paths(Old()).image_dir);
    const fs::path fresh = Put(port, kFolder, "new", TheEdition());
    CHECK(Expect(InstallAny(port, kFolder, fresh), Status::kInstalled));
    CHECK(Expect(InstallAny(port, kFolder, fresh, WithEdition(), Replacing()), Status::kInstalled));
    CHECK(Take(port.Paths(Old()).app0) == game && Take(port.Paths(Old()).image_dir) == image);
    // Neither is an update of the other: Remove update has nothing to remove.
    CHECK(!CanRemoveUpdatesOf(port.roots(), "CUSA18093", WithEdition()));
    const RemoveAllResult removed = RemoveInstalledUpdatesOf(port.roots(), "CUSA18093", WithEdition());
    CHECK(removed.ok() && removed.removed == 0);
    CHECK(Holds(port, Old(), OldGame()) && Holds(port, New(), TheEdition()));
}

void ActiveEdition() {
    const Port port;
    InstallBoth(port);
    const auto installed_at = [&](const GameBuild& build, int hour) {
        const auto day = fs::file_time_type::clock::now() - std::chrono::hours(48);
        fs::last_write_time(Long(port.Paths(build).app0 / kPreparedMarker), day + std::chrono::hours(hour));
    };
    installed_at(Old(), 1);
    installed_at(New(), 2);
    CHECK(ActiveOf(port) == kAsia102);
    installed_at(Old(), 3);
    CHECK(ActiveOf(port) == kAsia100);
    // Installing the other installed edition again is how the player goes back to it.
    CHECK(Expect(InstallAny(port, kFolder, Put(port, kFolder, "new again", TheEdition())), Status::kUpToDate));
    CHECK(ActiveOf(port) == kAsia102);

    CHECK(PinnedBuildOf(port.roots(), kAsia100, WithEdition()).build == &Old());
    CHECK(PinnedBuildOf(port.roots(), kAsia102, WithEdition()).build == &New());
    const PinnedBuild unknown = PinnedBuildOf(port.roots(), kAsia102);
    CHECK(unknown.set && !unknown.build && Has(unknown.error, "names no supported build"));
}

void OldInstallsKept() {
    const char* const known[] = {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02", "CUSA19620-1.00", "CUSA19620-1.01",
                                 "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"};
    CHECK(SupportedBuilds().size() == std::size(known));
    for (size_t i = 0; i < std::size(known); ++i) {
        const GameBuild& build = SupportedBuilds()[i];
        CHECK(BuildKey(build) == known[i] && std::string_view(build.folder) == known[i] && !*build.edition);
    }
    // What the nine builds installed stays valid and active next to the tenth.
    const Port port;
    for (const char* key : {kUsa100, kAsia100}) {
        Prepare(port, LabBuild(key));
        const Snapshot before = Take(port.folder() / "game");
        CHECK(Ready(port, Find(WithEdition(), key)));
        CHECK(ActiveOf(port) == key && ActiveOf(port, Labs()) == key);
        CHECK(Take(port.folder() / "game") == before);
    }
}

// ----------------------------------------------------------------- the languages ---

const TextLanguage* LanguageOf(const GameBuild& build, std::string_view key) {
    for (const TextLanguage& language : build.text_languages) {
        if (language.key == key) {
            return &language;
        }
    }
    return nullptr;
}
std::vector<std::string> KeysOf(std::span<const TextLanguage> languages) {
    std::vector<std::string> keys;
    for (const TextLanguage& language : languages) {
        keys.emplace_back(language.key);
    }
    return keys;
}
bool OffersKorean(std::span<const GameBuild> builds) {
    return std::any_of(builds.begin(), builds.end(), [](const GameBuild& build) {
        return std::any_of(build.text_languages.begin(), build.text_languages.end(), [](const TextLanguage& language) {
            return Has(language.key, "ko") || Has(language.name, "Korean") || Has(language.archive, "KO");
        });
    });
}

void Chinese(std::string_view key, int ps4_id, std::string_view name, std::string_view archive) {
    for (const GameBuild* build : {&SupportedBuilds().back(), &Old(), &New()}) {
        const TextLanguage* language = LanguageOf(*build, key);
        CHECK(language && language->ps4_id == ps4_id && language->name == name && language->archive == archive);
    }
    const BuildSurvey survey = SurveyOf(TheEdition());
    const FeatureSurvey& languages = FeatureOf(survey, kSurveyLanguages);
    CHECK(Is(languages, SurveyState::kMatched));
    CHECK(Has(languages.reason, "which system language opens which is not proven"));
    CHECK(HasLine(languages.details, std::string(name) + ": " + std::string(archive) + " present, holds texts, opened by ROBO%s.CPK"));
    const FeatureSurvey missing = FeatureOf(SurveyOf(Without(TheEdition(), std::string(archive))), kSurveyLanguages);
    CHECK(Is(missing, SurveyState::kMissing));
    CHECK(Because(missing, "archive missing: " + std::string(name) + " (" + std::string(archive) + ")"));
}
void TraditionalChinese() {
    CHECK(SupportedBuilds().back().text_languages.front().key == "tchinese");
    Chinese("tchinese", 10, "Traditional Chinese", "ROBO_TW.CPK");
}
void SimplifiedChinese() { Chinese("schinese", 11, "Simplified Chinese", "ROBO_CN.CPK"); }

void Korean() {
    CHECK(!OffersKorean(SupportedBuilds()));
    const FeatureSurvey korean = FeatureOf(SurveyOf(TheEdition()), kSurveyKorean);
    CHECK(Is(korean, SurveyState::kAmbiguous));
    CHECK(Has(korean.reason, "not proven, so the launcher offers no Korean"));
    CHECK(HasLine(korean.details, "ROBO_KO.CPK: holds texts, interface, manual, font, opened by ROBO%s.CPK"));
    CHECK(HasLine(korean.details, "ROBO_PATCH2_KO.CPK: holds texts, interface, opened by ROBO_PATCH2%s.CPK"));
    CHECK(HasLine(korean.details, "executables without Korean name the suffix KO too, so the name alone proves nothing"));
    OnRealEdition([](const GameSource& source, const std::string& sfo) {
        const FeatureSurvey real = FeatureOf(SurveyOf(source, sfo, SupportedBuilds()), kSurveyKorean);
        CHECK(Is(real, SurveyState::kAmbiguous));
        std::printf("Korean in the real edition: %s\n%s", real.reason.c_str(), Joined(real.details).c_str());
    });
}

void NoKoreanFiles() {
    for (const Files& game : {Without(Without(TheEdition(), "ROBO_KO.CPK"), "ROBO_PATCH2_KO.CPK"), OldGame()}) {
        const FeatureSurvey korean = FeatureOf(SurveyOf(game), kSurveyKorean);
        CHECK(Is(korean, SurveyState::kMissing));
        CHECK(Because(korean, "no Korean archive; the launcher offers no Korean") && korean.details.empty());
    }
    CHECK(Is(SurveyOf(Without(Without(TheEdition(), "ROBO_KO.CPK"), "ROBO_PATCH2_KO.CPK")), kSurveyLanguages, SurveyState::kMatched));
}

void Patch2Files() {
    const Port port;
    InstallBoth(port);
    for (const ReportedFile& archive : kReportedArchives) {
        const About one(archive.name);
        CHECK(Read(port.Paths(New()).app0 / archive.name) == TheEdition().at(archive.name));
        const InstallResult result = InstallAny(port, kFolder, Put(port, kFolder, std::string("without ") + archive.name,
                                                                   Without(TheEdition(), archive.name)), WithEdition(), Replacing());
        CHECK(Expect(result, Status::kIncomplete) && result.file == archive.name);
    }
    CHECK(Holds(port, New(), TheEdition()));
    // They are files of the base game: a folder with them is no update.
    const fs::path folder = port.Source("whole", TheEdition());
    CHECK(!HoldsUpdateOnly(folder, New(), WithEdition()));
    CHECK(Expect(InstallAny(port, kFolder, folder, WithEdition(), Replacing(), kUpdate), Status::kExpectedUpdatePackage));
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    for (const ReportedFile& archive : kReportedArchives) {
        const bool patch = Has(archive.name, "PATCH2");
        const auto line = std::find_if(lines.begin(), lines.end(), [&](const std::string& text) {
            return text.starts_with(std::string("  ") + archive.name + ": ") && Has(text, " entries, list of names and sizes SHA-256 ");
        });
        CHECK(line != lines.end() && line + 1 != lines.end());
        CHECK(line != lines.end() && (line + 1)->starts_with("    holds: texts, interface") && Has(*(line + 1), "manual") == !patch);
    }
}

void Precedence() {
    const BuildSurvey both = SurveyOf(TheEdition());
    for (const char* name : {kSurveyText, kSurveyInterface}) {
        const FeatureSurvey& feature = FeatureOf(both, name);
        CHECK(Is(feature, SurveyState::kAmbiguous));
        CHECK(Because(feature, "which one the game reads is not proven: ROBO_CN.CPK, ROBO_PATCH2_CN.CPK, ROBO_KO.CPK, ROBO_PATCH2_KO.CPK, "
                               "ROBO_TW.CPK, ROBO_PATCH2_TW.CPK"));
    }
    CHECK(Is(both, kSurveyVoices, SurveyState::kMatched));
    Files alone = TheEdition();
    for (const char* patch : {"ROBO_PATCH2_CN.CPK", "ROBO_PATCH2_KO.CPK", "ROBO_PATCH2_TW.CPK"}) {
        alone.erase(patch);
    }
    const BuildSurvey single = SurveyOf(alone);
    for (const char* name : {kSurveyText, kSurveyInterface}) {
        CHECK(Is(single, name, SurveyState::kMatched));
        CHECK(Because(FeatureOf(single, name), "one archive for each language"));
    }
    OnRealEdition([](const GameSource& source, const std::string& sfo) {
        const BuildSurvey survey = SurveyOf(source, sfo, SupportedBuilds());
        for (const char* name : {kSurveyText, kSurveyInterface, kSurveyVoices}) {
            const FeatureSurvey& feature = FeatureOf(survey, name);
            CHECK(feature.state != SurveyState::kVerified);
            std::printf("%s: %s: %s\n", name, SurveyStateName(feature.state), feature.reason.c_str());
        }
    });
}

void LanguageKept() {
    for (const GameBuild* build : {&Old(), &New()}) {
        for (const char* key : {"tchinese", "schinese"}) {
            CHECK(ResolveTextLanguage(build->text_languages, key).key == key);
        }
    }
    const Port port;
    const fs::path settings = port.folder() / "user" / "tsr.ini";
    Write(settings, "text_language = schinese\n");
    InstallBoth(port);
    CHECK(Read(settings) == "text_language = schinese\n");
    for (const GameBuild* build : {&Old(), &New()}) {
        CHECK(KeysOf(InstalledTextLanguages(port.Paths(*build).app0, build)) == (std::vector<std::string>{"tchinese", "schinese"}));
    }
}

void LanguageFallback() {
    for (const char* key : {"korean", "english", "japanese", ""}) {
        CHECK(ResolveTextLanguage(New().text_languages, key).key == "tchinese");
    }
    const TempFolder folder;
    WriteTree(folder.path(), Without(TheEdition(), "ROBO_TW.CPK"));
    const std::vector<TextLanguage> installed = InstalledTextLanguages(folder.path(), &New());
    CHECK(KeysOf(installed) == std::vector<std::string>{"schinese"});
    CHECK(ResolveTextLanguage(installed, "tchinese").key == "schinese");
}

void OtherRegionsLanguages() {
    using Keys = std::set<std::string>;
    const Keys western{"english", "french", "german", "italian", "spanish"}, asian{"tchinese", "schinese"}, japanese{"japanese"};
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string_view region = build.region;
        const std::vector<std::string> keys = KeysOf(build.text_languages);
        CHECK(!keys.empty() && keys.front() == (region == "Asia" ? "tchinese" : region == "Japan" ? "japanese" : "english"));
        CHECK(Keys(keys.begin(), keys.end()) == (region == "Asia" ? asian : region == "Japan" ? japanese : western));
    }
    CHECK(!OffersKorean(SupportedBuilds()));
}

// -------------------------------------------------------------------- the runner ---

const std::vector<std::string> kPrograms{"tsr-regional-edition-tests", "tsr-build-diagnosis-tests"};

std::string Runner() { return Read(SourceFolder() / "tools" / "test.ps1"); }

std::map<int, std::vector<std::string>> IssuePrograms() {
    const std::string runner = Runner();
    const size_t begin = runner.find("$issues = @("), end = runner.find("\n)", begin);
    if (begin == std::string::npos || end == std::string::npos) {
        throw std::runtime_error("tools\\test.ps1 has no list of issues");
    }
    const std::string issues = runner.substr(begin, end - begin);
    std::map<int, std::vector<std::string>> programs;
    for (size_t at = issues.find("Number = "); at != std::string::npos;) {
        const size_t next = std::min(issues.find("Number = ", at + 1), issues.size());
        std::vector<std::string>& named = programs[std::atoi(issues.c_str() + at + 9)];
        for (size_t name = issues.find("'tsr-", at); name < next; name = issues.find("'tsr-", name + 1)) {
            named.push_back(issues.substr(name + 1, issues.find('\'', name + 1) - name - 1));
        }
        at = next == issues.size() ? std::string::npos : next;
    }
    return programs;
}

std::vector<std::string> Repeated(std::vector<std::string> names) {
    std::sort(names.begin(), names.end());
    std::vector<std::string> repeated;
    for (size_t i = 1; i < names.size(); ++i) {
        if (names[i] == names[i - 1]) {
            repeated.push_back(names[i]);
        }
    }
    return repeated;
}

struct Output {
    std::vector<std::string> lines;
    int code = -1;
};
Output RunCommand(const std::string& command) {
#ifdef _WIN32
    FILE* pipe = _popen(command.c_str(), "r");
#else
    FILE* pipe = popen(command.c_str(), "r");
#endif
    if (!pipe) {
        throw std::runtime_error("cannot run " + command);
    }
    Output output;
    std::string line;
    for (int c; (c = std::fgetc(pipe)) != EOF;) {
        if (c == '\n') {
            output.lines.push_back(std::exchange(line, {}));
        } else if (c != '\r') {
            line += static_cast<char>(c);
        }
    }
    if (!line.empty()) {
        output.lines.push_back(line);
    }
#ifdef _WIN32
    output.code = _pclose(pipe);
#else
    const int status = pclose(pipe);
    output.code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    return output;
}

using Plan = std::map<std::string, std::vector<std::string>>; // platform, its programs in order

#ifdef _WIN32
// What tools\test.ps1 lists; nothing is built or run. Every line has to name `named_as`, unless that is empty.
Plan Listed(const std::string& issues, const std::string& platform, const std::string& named_as, const std::string& total) {
    const Output output = RunCommand("powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" +
                                     Utf8(SourceFolder() / "tools" / "test.ps1") + "\" -Issue " + issues + " -List" + platform);
    CHECK(output.code == 0);
    CHECK(!output.lines.empty() && output.lines.back() == total);
    Plan plan;
    std::string heading;
    for (const std::string& line : output.lines) {
        if (line == "Windows" || line == "Linux") {
            heading = line;
        } else if (const size_t end = line.rfind("] (issue "); end != std::string::npos) {
            CHECK(named_as.empty() || line.substr(end) == "] (issue " + named_as + ")");
            const size_t begin = line.rfind('[', end) + 1;
            plan[heading].push_back(line.substr(begin, end - begin));
        }
    }
    return plan;
}
#endif

void OneIssue(int number) {
    CHECK(IssuePrograms()[number] == kPrograms);
#ifdef _WIN32
    const std::string issue = std::to_string(number);
    CHECK((Listed(issue, "", issue, "1 issue(s), 4 test(s)") == Plan{{"Windows", kPrograms}, {"Linux", kPrograms}}));
#endif
}
void Issue3() { OneIssue(3); }
void Issue5() { OneIssue(5); }

void BothIssues() {
    const std::string runner = Runner();
    CHECK(Has(runner, "$Issue = @($Issue | ForEach-Object { $_ -split ',' }"));
    CHECK(Has(runner, ".\\tools\\test.ps1 -Issue 3,5"));
#ifdef _WIN32
    CHECK((Listed("3,5", "", "3, 5", "2 issue(s), 4 test(s)") == Plan{{"Windows", kPrograms}, {"Linux", kPrograms}}));
    CHECK((Listed("5,3", "", "5, 3", "2 issue(s), 4 test(s)") == Plan{{"Windows", kPrograms}, {"Linux", kPrograms}}));
#endif
}

void NothingTwice() {
    const std::map<int, std::vector<std::string>> programs = IssuePrograms();
    for (const auto& [issue, named] : programs) {
        CHECK(!named.empty() && Repeated(named).empty());
    }
    CHECK(Has(Read(SourceFolder() / "tools" / "_issue_tests.ps1"), "ForEach-Object { $_.Tests } | Select-Object -Unique)"));
#ifdef _WIN32
    for (const auto& [platform, named] : Listed("3,5", "", "3, 5", "2 issue(s), 4 test(s)")) {
        CHECK(Repeated(named).empty());
    }
    CHECK((Listed("3,3", "", "3", "1 issue(s), 4 test(s)") == Plan{{"Windows", kPrograms}, {"Linux", kPrograms}}));
#endif
}

void OnlyTheseIssues() {
    std::map<int, std::vector<std::string>> programs = IssuePrograms();
    for (const auto& [issue, named] : programs) {
        for (const std::string& program : kPrograms) {
            CHECK((std::find(named.begin(), named.end(), program) != named.end()) == (issue == 3 || issue == 5));
        }
    }
    for (const int issue : {4, 7, 12}) {
        CHECK(programs.contains(issue) && !programs[issue].empty());
    }
    const std::string runner = Runner();
    for (const std::string& program : kPrograms) {
        CHECK(Count(runner, "' '" + program + "'),") == 1);
    }
#ifdef _WIN32
    std::set<std::string> named;
    for (const int issue : {4, 7, 12}) {
        named.insert(programs[issue].begin(), programs[issue].end());
    }
    const Plan other = Listed("4,7,12", "", "", "3 issue(s), " + std::to_string(2 * named.size()) + " test(s)");
    for (const auto& [platform, listed] : other) {
        CHECK(std::set<std::string>(listed.begin(), listed.end()) == named);
        for (const std::string& program : kPrograms) {
            CHECK(std::find(listed.begin(), listed.end(), program) == listed.end());
        }
    }
#endif
}

void OneTarget() {
    const std::string cmake = Read(SourceFolder() / "CMakeLists.txt") + Read(SourceFolder() / "launcher" / "CMakeLists.txt");
    CHECK(Count(cmake, "tsr_add_test(tsr-regional-edition-tests tests/regional_edition_tests.cpp") == 1);
    CHECK(Count(cmake, "add_executable(tsr-build-diagnosis-tests EXCLUDE_FROM_ALL ../tests/build_diagnosis_tests.cpp") == 1);
}

void OnWindows() {
    OneTarget();
    CHECK(Has(Runner(), "[ValidateSet('Windows', 'Linux', 'All')][string]$Platform = 'All'"));
#ifdef _WIN32
    CHECK((Listed("3,5", " -Platform Windows", "3, 5", "2 issue(s), 2 test(s)") == Plan{{"Windows", kPrograms}}));
#endif
}

void OnLinux() {
    OneTarget();
    const std::string build = Read(SourceFolder() / "tools" / "build.sh");
    const size_t begin = build.find("linux_tests=("), end = build.find("\n)", begin);
    CHECK(begin != std::string::npos && end != std::string::npos);
    const std::string list = build.substr(begin, end - begin) + "\n";
    for (const std::string& program : kPrograms) {
        CHECK(Count(list, "    " + program + "\n") == 1);
    }
#ifdef _WIN32
    CHECK((Listed("3,5", " -Platform Linux", "3, 5", "2 issue(s), 2 test(s)") == Plan{{"Linux", kPrograms}}));
#else
    CHECK(RunCommand("bash \"" + Utf8(SourceFolder() / "tools" / "build.sh") + "\" --only-tests tsr-no-such-tests 2>&1").code == 2);
#endif
}

void OneLog() {
    const std::string runner = Runner(), issues = Read(SourceFolder() / "tools" / "_issue_tests.ps1"),
                      validation = Read(SourceFolder() / "tools" / "_validation.ps1");
    CHECK(Count(runner, "$code = Invoke-CompactScript $PSCommandPath $forwarded $scope") == 1);
    CHECK(Count(runner, "exit $code") == 1);
    CHECK(Count(runner, "exit (Invoke-IssueTests $plan $TimeoutSeconds ") == 1);
    CHECK(Count(issues, "function Invoke-IssueTests(") == 1);
    CHECK(Count(validation, "[Console]::WriteLine(\"Log: $($v.Path)\")") == 1);
}

// ------------------------------------------------------------------ counterproofs ---

void VersionForAppVer() {
    const std::string swapped = AsiaSfo({.app_ver = "01.02", .version = "01.00"});
    CHECK(EditionOfSfo(swapped) == nullptr);
    CHECK(CheckSfoIdentity(swapped, WithEdition()).state == GameFileState::kDifferentVersion);
    const std::vector<std::string> lines = Diagnose(Overlay(TheEdition(), {{"sce_sys/param.sfo", swapped}})).lines;
    CHECK(HasLine(lines, "  APP_VER: 01.02") && HasLine(lines, "  VERSION: 01.00"));
    size_t different = 0;
    for (const GameBuild& build : WithEdition()) {
        const PackageLayer& layer = FinishedLayer(build);
        if (std::string_view(layer.app_ver) == layer.sfo_version) {
            continue;
        }
        ++different;
        const std::string sfo = Sfo({{"APP_VER", layer.sfo_version}, {"CATEGORY", layer.update ? "gp" : "gd"}, {"CONTENT_ID", build.content_id},
                                     {"TITLE", kGameTitle}, {"TITLE_ID", build.title_id}, {"VERSION", layer.app_ver}});
        CHECK(CheckSfoIdentity(sfo, WithEdition()).build != &build);
        CHECK(CheckPackageIdentity(sfo, WithEdition()).state != GameFileState::kValid || CheckPackageIdentity(sfo, WithEdition()).build != &build);
    }
    CHECK(different > 0);
}

void BaseForUpdate() {
    static constexpr PackageLayer kAsUpdate[] = {{"01.00", "01.01", false}, {"01.00", "01.02", true}};
    std::vector<GameBuild> wrong(WithEdition().begin(), WithEdition().end());
    wrong.back().edition = "";
    wrong.back().layers = kAsUpdate;
    // Declared as an update of the old edition, the base game's own package would not be the build's any more.
    CHECK(IsUpdateBuild(wrong.back()) && BaseBuildOf(wrong.back(), wrong) == &Find(wrong, kAsia100));
    CHECK(CheckPackageIdentity(AsiaSfo(), wrong).state == GameFileState::kDifferentVersion);
    CHECK(CheckPackageIdentity(AsiaSfo(), WithEdition()).state == GameFileState::kValid);
    CHECK(!Collisions(wrong).empty());
}

void UnknownExecutableAccepted() {
    const Files changed = WithEboot(TheEdition(), Changed(EditionSpec(), kCodeByte));
    for (const InstallSource from : kSources) {
        const About source(By(from));
        // The same game with its registered executable is what the table accepts, and the nine builds alone do not.
        const Port own;
        const fs::path whole = Put(own, from, "own", TheEdition());
        CHECK(Expect(LabInstall(own, from, whole, kBase), Status::kUnsupportedBuild));
        REQUIRE(Expect(InstallAny(own, from, whole), Status::kInstalled));

        const Port port;
        const InstallResult result = InstallAny(port, from, Put(port, from, "changed", changed));
        CHECK(Expect(result, from == kFolder ? Status::kUnknownExecutable : Status::kUnsupportedBuild));
        CHECK(Says(result.diagnostics, "eboot.bin: " + std::to_string(changed.at("eboot.bin").size()) + " bytes, SHA-256 " +
                                           Sha256(changed.at("eboot.bin"))));
        CHECK(HasLine(result.diagnostics, "  recognized as: unknown"));
        CHECK(port.GameFiles().empty() && port.Clean());
    }
}

void SharedIdentity() {
    std::vector<GameBuild> shared(WithEdition().begin(), WithEdition().end());
    const auto has = [&](std::string_view what) {
        const std::vector<std::string> problems = Collisions(shared);
        return std::find(problems.begin(), problems.end(), what) != problems.end();
    };
    CHECK(Collisions(shared).empty());
    shared.back().edition = "";
    CHECK(has("key") && has("patch table") && !has("game folder"));
    shared.back().folder = Old().folder;
    CHECK(has("game folder") && has("boot image folder"));
    shared.back() = New();
    shared.back().layers = Old().layers;
    CHECK(has("param.sfo") && !has("executable"));
    shared.back() = New();
    shared.back().eboot_sha256 = Old().eboot_sha256;
    CHECK(has("executable") && !has("key"));
}

void IncompatibleFiles() {
    const Files game = TheEdition();
    const std::string libc = "sce_module/libc.prx", archive = "ROBO_PATCH2_KO.CPK";
    {
        const About control("the whole game");
        const Port port;
        REQUIRE(Expect(InstallAny(port, kFolder, port.Source("game", game)), Status::kInstalled));
        REQUIRE(Ready(port, New()));
    }
    struct Case {
        const char* what;
        Files files;
        Status status;
        std::string file, evidence;
    };
    const Case cases[] = {
        {"another build's executable", WithEboot(game, LabEboot(LabBuild(kUsa100))), Status::kMixedFiles, "eboot.bin", "CUSA19610 1.00 USA"},
        {"a cut executable", WithEboot(game, game.at("eboot.bin").substr(0, 5000)), Status::kReadFailed, "eboot.bin", "eboot.bin is damaged: "},
        {"another build's module", Overlay(game, {{libc, LabModules(LabBuild(kUsa100)).at(libc)}}), Status::kMixedFiles, libc,
         libc + " is the one of CUSA19610 1.00 USA"},
        {"a cut module", Overlay(game, {{libc, game.at(libc).substr(0, 500)}}), Status::kReadFailed, libc, libc + " is damaged: "},
        {"a cut archive", Overlay(game, {{archive, game.at(archive).substr(0, game.at(archive).size() - 1)}}), Status::kReadFailed, archive,
         " reaches past the end of the archive"},
        {"no archive", Without(game, archive), Status::kIncomplete, archive, archive},
        {"another VERSION", Overlay(game, {{"sce_sys/param.sfo", AsiaSfo({.version = "01.03"})}}), Status::kUnsupportedBuild, "",
         "param.sfo VERSION is 01.03"}};
    for (const Case& c : cases) {
        const About change(c.what);
        const Port port;
        const InstallResult result = InstallAny(port, kFolder, port.Source("game", c.files));
        CHECK(Expect(result, c.status));
        const bool own_reason = result.file == c.file && Has(result.detail, c.evidence);
        if (!own_reason) {
            std::printf("  expected: %s: %s\n  received: %s: %s\n", c.file.c_str(), c.evidence.c_str(), result.file.c_str(), result.detail.c_str());
        }
        CHECK(own_reason);
        CHECK(!Ready(port, New()) && port.GameFiles().empty() && port.Clean());
    }
}

void KoreanOffered() {
    static constexpr TextLanguage kWithKorean[] = {{"tchinese", "Traditional Chinese", 10, "ROBO_TW.CPK"}, {"korean", "Korean", 9, "ROBO_KO.CPK"}};
    std::vector<GameBuild> wrong(WithEdition().begin(), WithEdition().end());
    CHECK(!OffersKorean(wrong));
    wrong.back().text_languages = kWithKorean;
    CHECK(OffersKorean(wrong));
    const std::string profile = Read(SourceFolder() / "launcher" / "game_profile.cpp");
    CHECK(!Has(profile, "Korean") && !Has(profile, "korean"));
}

void SharedProgramsTwice() {
    const std::map<int, std::vector<std::string>> programs = IssuePrograms();
    std::vector<std::string> both = programs.at(3);
    CHECK(Repeated(both).empty());
    both.insert(both.end(), programs.at(5).begin(), programs.at(5).end());
    CHECK(Repeated(both).size() == kPrograms.size());
}

// With the \\?\ prefix, which every installed game is opened with, Windows takes '/' for a character of a name.
void BehindLongPrefix() {
    const std::string libc = "sce_module/libc.prx";
    const TempFolder temp;
    const fs::path game = temp.path() / "game", plain = temp.path() / "plain", prefixed = temp.path() / "prefixed";
    WriteTree(game, TheEdition());
#ifdef _WIN32
    CHECK(!std::ifstream(Long(game) / libc, std::ios::binary));
#endif
    CHECK(static_cast<bool>(std::ifstream(Long(game) / "sce_module" / "libc.prx", std::ios::binary)));
    for (const auto& [from, to] : {std::pair(game, plain), std::pair(Long(game), Long(prefixed))}) {
        fs::create_directories(to);
        const std::string error = BuildBootImage(from, to);
        if (!error.empty()) {
            std::printf("  %s\n%s", error.c_str(), StateOfFiles(game).c_str());
        }
        REQUIRE(error.empty());
    }
    const Files image = ReadTree(plain);
    CHECK(image.contains("boot.bin") && image == ReadTree(prefixed));

    fs::create_directories(Long(game / "modules"));
    fs::rename(Long(game / "sce_module" / "libc.prx"), Long(game / "modules" / "libc.prx"));
    for (const fs::path& from : {game, Long(game)}) {
        CHECK(BuildBootImage(from, Long(prefixed)).starts_with("cannot read " + libc + " (system error "));
    }
    const std::string state = StateOfFiles(game);
    CHECK(Has(state, "  " + libc + ": not found, system error ") && Has(state, ", does not open, found as modules/libc.prx\n"));
    CHECK(Has(state, "  sce_module/libSceFios2.prx: " + std::to_string(TheEdition().at("sce_module/libSceFios2.prx").size()) + " bytes, opens\n"));
}

// Lists the files of a game the other way round, as another file system may.
class Reversed final : public GameSource {
public:
    explicit Reversed(const fixture::Files& files) : files_(files) {}
    std::string Kind() const override { return files_.Kind(); }
    std::vector<SourceEntry> Files() const override {
        std::vector<SourceEntry> entries = files_.Files();
        std::reverse(entries.begin(), entries.end());
        return entries;
    }
    bool Read(const std::string& path, uint64_t max_bytes, std::vector<uint8_t>& out) const override { return files_.Read(path, max_bytes, out); }
    bool ReadRange(const std::string& path, uint64_t offset, size_t length, std::vector<uint8_t>& out) const override {
        return files_.ReadRange(path, offset, length, out);
    }

private:
    MemorySource files_;
};

void OrderOfTheFiles() {
    CHECK(Diagnose(TheEdition()).lines == DiagnoseUnsupportedBuild(Reversed(TheEdition()), AsiaSfo(), Labs()).lines);
    CHECK(std::string_view("ROBO_PATCH2_TW.CPK") < "ROBO_TW.CPK" && std::string_view("ROBO_KO.CPK") < "ROBO_PATCH2_KO.CPK");
    const Files more = Overlay(TheEdition(), {{"ROBO_PATCH_TW.CPK", EditionArchive("ROBO_PATCH2_TW.CPK")}});
    const std::pair<const Files*, std::string> games[] = {{&TheEdition(), "ROBO_TW.CPK, ROBO_PATCH2_TW.CPK"},
                                                          {&more, "ROBO_TW.CPK, ROBO_PATCH_TW.CPK, ROBO_PATCH2_TW.CPK"}};
    for (const auto& [game, taiwan] : games) {
        const About archives(taiwan);
        for (const char* name : {kSurveyText, kSurveyInterface}) {
            for (const BuildSurvey& survey : {SurveyOf(*game), SurveyOf(Reversed(*game), AsiaSfo())}) {
                CHECK(Is(survey, name, SurveyState::kAmbiguous));
                CHECK(Because(FeatureOf(survey, name), "which one the game reads is not proven: ROBO_CN.CPK, ROBO_PATCH2_CN.CPK, ROBO_KO.CPK, "
                                                       "ROBO_PATCH2_KO.CPK, " + taiwan));
            }
        }
    }
}

void NothingWasInstalled() {
    const std::string cut = "cut off";
    const Port port;
    const fs::path source = Put(port, kFolder, "new", TheEdition());
    InstallHooks failing;
    failing.build_image = [](const fs::path&, const fs::path&) { return std::string("cannot read sce_module/libc.prx"); };
    const InstallResult failed = InstallAny(port, kFolder, source, WithEdition(), failing);
    CHECK(Expect(failed, Status::kPrepareFailed) && failed.detail == "cannot read sce_module/libc.prx");
    CHECK(last_install.stage == "Preparing game..." && Has(last_install.source, "CUSA18093 APP_VER 01.00 VERSION 01.02"));
    CHECK(Has(last_install.files, "sce_module/libc.prx: ") && !Has(last_install.files, "not found"));
    CHECK(port.GameFiles().empty() && port.Clean());

    // A file nobody knows, where nothing was installed, is kept beside the installed game.
    Write(port.Paths(New()).app0 / "eboot.bin", cut);
    CHECK(Expect(InstallAny(port, kFolder, source), Status::kInstalled));
    CHECK(Read(port.roots().prepared / (std::string(New().folder) + ".kept-files") / "eboot.bin") == cut);
    CHECK(Holds(port, New(), TheEdition()));
}

constexpr Scenario kScenarios[] = {
    {1, "CUSA18093 APP_VER 01.00, VERSION 01.01", OldEdition},
    {2, "CUSA18093 APP_VER 01.00, VERSION 01.02", NewEdition},
    {3, "the two editions told apart", ToldApart},
    {4, "CATEGORY gd", CategoryGd},
    {5, "never taken for an update", NotAnUpdate},
    {6, "its CONTENT_ID", ContentId},
    {7, "another CONTENT_ID", OtherContentId},
    {8, "an unknown APP_VER", UnknownAppVer},
    {9, "an unknown VERSION", UnknownVersion},
    {10, "the executable issue 5 reports", ReportedExecutable},
    {11, "its size identifies nothing", ReportedSize},
    {12, "the modules issue 5 reports", ReportedModules},
    {13, "the regional files it needs", RegionalFiles},
    {14, "the six archives", ArchiveInventory},
    {15, "another region's executable", OtherRegionsExecutable},
    {16, "the old executable with the new metadata", OldExecutableNewMetadata},
    {17, "the new executable with the old metadata", NewExecutableOldMetadata},
    {64, "both editions installed on their own", BothEditions},
    {65, "folders of their own", OwnFolders},
    {66, "boot images of their own", OwnBootImages},
    {67, "no boot image taken from the other", NoSharedCache},
    {68, "the saves stay", SavesKept},
    {69, "the settings stay", SettingsKept},
    {70, "installing again", Reinstall},
    {71, "a failed installation is undone", Rollback},
    {72, "cancelled while installing", Cancelled},
    {73, "the installed game is protected", InstalledProtected},
    {74, "the old edition stays", OldEditionKept},
    {75, "the edition that plays", ActiveEdition},
    {76, "what was installed before", OldInstallsKept},
    {77, "Traditional Chinese", TraditionalChinese},
    {78, "Simplified Chinese", SimplifiedChinese},
    {79, "Korean is found, not offered", Korean},
    {80, "no Korean files", NoKoreanFiles},
    {81, "the PATCH2 archives", Patch2Files},
    {82, "which archive the game reads", Precedence},
    {83, "the chosen language stays", LanguageKept},
    {84, "a language that is not there", LanguageFallback},
    {85, "the other regions' languages", OtherRegionsLanguages},
    {86, "tools\\test.ps1 -Issue 3", Issue3},
    {87, "tools\\test.ps1 -Issue 5", Issue5},
    {88, "tools\\test.ps1 -Issue 3,5", BothIssues},
    {89, "no program twice", NothingTwice},
    {90, "only these issues' programs", OnlyTheseIssues},
    {91, "on Windows", OnWindows},
    {92, "on Linux", OnLinux},
    {93, "one log for the run", OneLog},
    {94, "counterproof: VERSION read as APP_VER", VersionForAppVer},
    {95, "counterproof: the base game declared an update", BaseForUpdate},
    {96, "counterproof: an unknown executable", UnknownExecutableAccepted},
    {97, "counterproof: an identity both share", SharedIdentity},
    {101, "counterproof: incompatible files", IncompatibleFiles},
    {102, "counterproof: Korean offered", KoreanOffered},
    {103, "counterproof: shared programs run twice", SharedProgramsTwice},
    {104, "counterproof: a subfolder behind the long path prefix", BehindLongPrefix},
    {105, "counterproof: the order files are listed in", OrderOfTheFiles},
    {106, "counterproof: a preparation that failed", NothingWasInstalled},
};

} // namespace

int main() { return RunScenarios("regional edition", kScenarios); }
