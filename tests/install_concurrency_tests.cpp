// Two launchers and a running game on one set of game files: installing, updating, removing, recovering and the Xbox icons.
// Everything that has to happen at the same time is made to happen at a known step, in made-up games in temporary folders.
#include "install_fixture.h"

#include <atomic>
#include <thread>

#ifndef _WIN32
#include <sys/wait.h>
#endif

#include "announced.h"
#include "controller_prompts.h"
#include "icons_patch.h"
#include "install_concurrency/defects.h"
#include "report_history.h"
#include "settings.h"
#include "tsr_launcher.h"

using namespace fixture;
using namespace tsr;

int install_defect = INSTALL_SOUND;

namespace {

using Status = InstallStatus;
constexpr PackageKind kBase = PackageKind::kBase, kUpdate = PackageKind::kUpdate;

std::error_code Error(std::errc code) { return std::make_error_code(code); }
fs::path Beside(const fs::path& folder, const char* suffix) { return folder.parent_path() / (Utf8(folder.filename()) + suffix); }

InstallHooks Replacing() {
    InstallHooks hooks;
    hooks.replace_active = true;
    return hooks;
}

// The base game with one update over it, installed one after the other as a player would.
struct Pair {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    const fs::path base_source = port.Source("base", CompleteGame(base)), update_source = port.Source("update", UpdateAlone(update));

    Pair() {
        REQUIRE(Expect(port.Install(base_source, kBase), Status::kInstalled));
        REQUIRE(Expect(port.Install(update_source, kUpdate), Status::kInstalled));
        REQUIRE(port.Ready(base) && port.Ready(update));
    }
    RemoveAllResult RemoveUpdates() const { return RemoveInstalledUpdatesOf(port.roots(), "CUSA19610", All()); }
    bool OnlyBase() const { return port.Holds(base, CompleteGame(base)) && !port.Installed(update); }
    bool Both() const { return port.Holds(base, CompleteGame(base)) && port.Holds(update, CompleteGame(update)); }
};

template <typename Act> void Elsewhere(Act act) { std::thread(act).join(); }

// Runs `act` in another thread the first time the installer does this to a file or folder of that name.
struct At {
    At(std::string operation, std::string name, std::function<void()> act)
        : faults_([this, operation = std::move(operation), name = std::move(name), act = std::move(act)](std::string_view running, const fs::path& path) {
              if (running == operation && Utf8(path.filename()) == name && !reached.exchange(true)) Elsewhere(act);
              return std::error_code();
          }) {}
    std::atomic<bool> reached = false;

private:
    Faults faults_;
};

// ------------------------------------------------------------------- the rules ---

using Rule = const char* (*)(); // what is wrong, or nullptr

const char* RemovalDuringInstallation() {
    const Pair pair;
    RemoveAllResult removed, single;
    bool tried = false;
    InstallHooks hooks = Replacing();
    hooks.build_image = [&](const fs::path& app0, const fs::path& image) {
        tried = true;
        Elsewhere([&] {
            removed = pair.RemoveUpdates();
            single.refused = RemoveInstalledUpdate(pair.port.roots(), pair.update, All()).status;
        });
        return MakeImage(app0, image);
    };
    const InstallResult installed = pair.port.Install(pair.update_source, kUpdate, hooks);
    CHECK(tried);
    if (removed.refused != RemoveStatus::kBusy || single.refused != RemoveStatus::kBusy) return "removes beside an installation";
    CHECK(Expect(installed, Status::kInstalled) && removed.removed == 0 && !removed.ok());
    CHECK(pair.Both() && pair.port.Clean());
    return nullptr;
}

const char* InstallationDuringRemoval() {
    const Pair pair;
    InstallResult other;
    bool finished = true, recovered = true;
    {
        const At step("rename", pair.update.folder, [&] {
            other = pair.port.Install(pair.update_source, kUpdate);
            finished = FinishInterruptedRemovals(pair.port.roots(), All());
            recovered = FinishInterruptedInstalls(pair.port.roots(), All());
        });
        CHECK(pair.RemoveUpdates().ok());
        CHECK(step.reached);
    }
    CHECK(Expect(other, Status::kBusy) && finished && !recovered); // nothing was aside yet
    CHECK(pair.OnlyBase() && pair.port.Clean());
    CHECK(Expect(pair.port.Install(pair.update_source, kUpdate), Status::kInstalled) && pair.Both());
    return nullptr;
}

const char* StartDuringRemoval() {
    const Pair pair;
    const GamePaths paths = pair.port.Paths(pair.update);
    bool finished = true;
    std::string aside;
    {
        // Between the two renames: the game is aside, the image is not.
        const FileLock other(InstallLockPath(pair.port.roots()));
        REQUIRE(other.held());
        fs::rename(paths.app0, Beside(paths.app0, ".removing"));
        Elsewhere([&] { finished = FinishInterruptedRemovals(pair.port.roots(), All()); });
        aside = Exists(Beside(paths.app0, ".removing") / "eboot.bin") && Exists(paths.image_dir / "boot.bin") ? "" : "gone";
    }
    if (!aside.empty() || finished) return "a second launcher deletes what the first one is moving";
    CHECK(FinishInterruptedRemovals(pair.port.roots(), All()));
    CHECK(pair.OnlyBase() && pair.port.Clean());
    return nullptr;
}

const char* InterruptedRemoval() {
    enum Step { kGameAside, kBothAside, kHalfDeleted, kImageLeft };
    for (const Step step : {kGameAside, kBothAside, kHalfDeleted, kImageLeft}) {
        const About about("interrupted at step " + std::to_string(step));
        const Pair pair;
        const GamePaths paths = pair.port.Paths(pair.update);
        const fs::path app0 = Beside(paths.app0, ".removing"), image = Beside(paths.image_dir, ".removing");
        fs::rename(paths.app0, app0);
        if (step != kGameAside) fs::rename(paths.image_dir, image);
        if (step == kHalfDeleted) CHECK(Remove(app0 / "eboot.bin") && Remove(app0 / "ROBO_US.CPK"));
        if (step == kImageLeft) CHECK(Remove(app0));
        CHECK(FinishInterruptedRemovals(pair.port.roots(), All()));
        if (Exists(paths.image_dir)) return "the image of the removed update stays";
        CHECK(pair.OnlyBase() && pair.port.Clean() && pair.port.Active() == "CUSA19610-1.00");
        CHECK(Expect(pair.port.Install(pair.update_source, kUpdate), Status::kInstalled) && pair.Both());
    }
    return nullptr;
}

const char* BackupOfAnInterruptedInstallation() {
    const Pair pair;
    const GamePaths paths = pair.port.Paths(pair.update);
    const fs::path backup = Beside(paths.app0, ".install-backup"), image_backup = Beside(paths.image_dir, ".install-backup");
    WriteTree(backup, ReadTree(paths.app0));
    WriteTree(image_backup, ReadTree(paths.image_dir));
    const RemoveAllResult removed = pair.RemoveUpdates();
    FinishInterruptedInstalls(pair.port.roots(), All()); // the next start
    if (pair.port.Installed(pair.update)) return "the removed update comes back";
    CHECK(removed.ok() && removed.removed == 1 && pair.OnlyBase() && pair.port.Clean());

    // One that cannot be cleared stops the removal before anything moves.
    CHECK(Expect(pair.port.Install(pair.update_source, kUpdate), Status::kInstalled));
    WriteTree(backup, ReadTree(paths.app0));
    {
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            return (operation == "remove" || operation == "rename") && path == backup ? Error(std::errc::permission_denied) : std::error_code();
        });
        const RemoveAllResult refused = pair.RemoveUpdates();
        CHECK(!refused.ok() && refused.failed == 1 && refused.removed == 0);
        CHECK(pair.Both());
    }
    CHECK(pair.RemoveUpdates().ok());
    CHECK(pair.OnlyBase() && pair.port.Clean());
    return nullptr;
}

const char* RemovalThatCannotMove() {
    for (const char* which : {"game", "image"}) {
        const About about(which);
        const Pair pair;
        const GamePaths paths = pair.port.Paths(pair.update);
        const fs::path& stuck = *which == 'g' ? paths.app0 : paths.image_dir;
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            return operation == "rename" && path == stuck ? Error(std::errc::permission_denied) : std::error_code();
        });
        const RemoveAllResult removed = pair.RemoveUpdates();
        CHECK(removed.failed == 1 && removed.removed == 0 && !removed.ok());
        CHECK(pair.Both() && pair.port.Clean() && pair.port.Active() == "CUSA19610-1.02");
    }
    return nullptr;
}

const char* FilesOfThePlayer() {
    const Pair pair;
    const fs::path app0 = pair.port.Paths(pair.update).app0;
    Write(app0 / "my notes.txt", "notes");
    const RemoveAllResult removed = pair.RemoveUpdates();
    CHECK(removed.ok() && pair.OnlyBase());
    const Files kept = ReadTree(Beside(app0, ".kept-files"));
    if (!kept.contains("my notes.txt")) return "files of the player are deleted";
    CHECK(kept.size() == 1 && kept.at("my notes.txt") == "notes" && removed.detail.find(".kept-files") != std::string::npos);
    return nullptr;
}

const char* RunningGame() {
    const Pair pair;
    const GameRoots& roots = pair.port.roots();
    const fs::path base = pair.port.Paths(pair.base).app0, update = pair.port.Paths(pair.update).app0;
    const std::vector<uint8_t> patch = IconsPatch(pair.base);
    {
        const std::unique_ptr<FileLock> game = HoldGameFolder(update), second = HoldGameFolder(update);
        REQUIRE(game && second); // two games may run at once
        const RemoveAllResult removed = pair.RemoveUpdates();
        const InstallResult replaced = pair.port.Install(pair.update_source, kUpdate, Replacing());
        if (removed.refused != RemoveStatus::kGameRunning || replaced.status != Status::kGameRunning) return "changes the files of a running game";
        CHECK(DescribeInstall(replaced).title == "The game is running");
        CHECK(pair.Both() && pair.port.Clean());
        // The base shares its archives with the update that runs; another region has nothing to do with it.
        const PromptsResult icons = SetInstalledPromptStyle(roots, pair.base, PromptStyle::kXbox, patch, {}, All());
        CHECK(icons.busy && !icons.ok && pair.Both());
        CHECK(!GameFolderFree(update) && GameFolderPlayable(update) && GameFolderFree(base));
    }
    CHECK(GameFolderFree(update));
    // The game that starts during the swap is refused; one that starts while the files are copied is not.
    std::unique_ptr<FileLock> late;
    bool early = false;
    InstallHooks hooks = Replacing();
    hooks.phase = [&](const char* text) { early = early || (std::string_view(text) == "Installing update..." && HoldGameFolder(update) != nullptr); };
    {
        const At step("rename", pair.update.folder, [&] { late = HoldGameFolder(update); });
        CHECK(Expect(pair.port.Install(pair.update_source, kUpdate, hooks), Status::kInstalled));
        CHECK(step.reached && early && !late);
    }
    CHECK(HoldGameFolder(update) != nullptr);
    // A game that is still running when the files are ready: nothing is swapped.
    hooks.phase = {};
    hooks.build_image = [&](const fs::path& app0, const fs::path& image) {
        late = HoldGameFolder(update);
        return MakeImage(app0, image);
    };
    CHECK(Expect(pair.port.Install(pair.update_source, kUpdate, hooks), Status::kGameRunning));
    CHECK(pair.Both() && pair.port.Clean());
    // Another region has nothing to do with the game that runs.
    const GameBuild& europe = Build("CUSA19620-1.00");
    CHECK(Expect(pair.port.Install(pair.port.Source("europe", CompleteGame(europe)), kBase), Status::kInstalled) && pair.port.Ready(europe));
    return nullptr;
}

const char* IconsDuringInstallation() {
    const Pair pair;
    const std::vector<uint8_t> patch = IconsPatch(pair.base);
    PromptsResult icons;
    InstallHooks hooks = Replacing();
    hooks.build_image = [&](const fs::path& app0, const fs::path& image) {
        Elsewhere([&] { icons = SetInstalledPromptStyle(pair.port.roots(), pair.base, PromptStyle::kXbox, patch, {}, All()); });
        return MakeImage(app0, image);
    };
    const InstallResult installed = pair.port.Install(pair.update_source, kUpdate, hooks);
    if (!icons.busy || icons.ok) return "the icons change beside an installation";
    CHECK(Expect(installed, Status::kInstalled) && pair.Both());
    CHECK(SetInstalledPromptStyle(pair.port.roots(), pair.base, PromptStyle::kXbox, patch, {}, All()).ok);
    CHECK(SetInstalledPromptStyle(pair.port.roots(), pair.base, PromptStyle::kPlayStation, patch, {}, All()).ok);
    CHECK(pair.Both() && pair.port.Clean());
    return nullptr;
}

const char* RecordOfASharedArchive() {
    const Pair pair;
    const std::vector<uint8_t> patch = IconsPatch(pair.base);
    const fs::path base = pair.port.Paths(pair.base).app0, update = pair.port.Paths(pair.update).app0;
    REQUIRE(fs::equivalent(base / "ROBO_US.CPK", update / "ROBO_US.CPK"));
    bool everywhere = true, seen = false;
    PatchHooks hooks;
    hooks.progress = [&](uint64_t, uint64_t) {
        for (const char* name : pair.base.prompt_archives) {
            if (!Exists(UndoPath(base / name))) continue; // its turn has not come
            seen = true;
            std::error_code ec;
            const bool shared = fs::equivalent(base / name, update / name, ec);
            everywhere = everywhere && (!shared || Exists(UndoPath(update / name)));
        }
        return true;
    };
    CHECK(SetInstalledPromptStyle(pair.port.roots(), pair.base, PromptStyle::kXbox, patch, hooks, All()).ok && seen);
    if (!everywhere) return "a shared archive changes before every folder can undo it";
    CHECK(SetInstalledPromptStyle(pair.port.roots(), pair.base, PromptStyle::kPlayStation, patch, {}, All()).ok);
    CHECK(pair.Both());
    return nullptr;
}

const char* LargeFileReachesTheDrive() {
    const TempFolder temp;
    const fs::path from = temp.path() / "archive", to = temp.path() / "copy", small = temp.path() / "small";
    Write(from, std::string(size_t(installfs::kSyncBytes) + 1, 'x'));
    Write(small, "x");
    int synced = 0;
    installfs::FsError error;
    {
        const Faults faults([&](std::string_view operation, const fs::path&) {
            synced += operation == "sync";
            return operation == "sync" ? Error(std::errc::io_error) : std::error_code();
        });
        CHECK(installfs::CopyFileTo(small, temp.path() / "small copy", 1, {}, error) == installfs::CopyOutcome::kCopied && synced == 0);
        if (installfs::CopyFileTo(from, to, installfs::kSyncBytes + 1, {}, error) != installfs::CopyOutcome::kWriteFailed) return "a late write error is lost";
    }
    CHECK(synced == 1 && error.failed() && Remove(to));
    CHECK(installfs::CopyFileTo(from, to, installfs::kSyncBytes + 1, {}, error) == installfs::CopyOutcome::kCopied && Read(to).size() == installfs::kSyncBytes + 1);
    return nullptr;
}

const char* DamagedBase() {
    const Pair pair;
    CHECK(RemovalProblem(pair.port.roots(), "CUSA19610", All()).empty());
    CHECK(Remove(pair.port.Paths(pair.base).app0 / "ROBO_US.CPK"));
    CHECK(!RemovalProblem(pair.port.roots(), "CUSA19610", All()).empty());
    CHECK(!RemovalProblem(pair.port.roots(), "CUSA18093", All()).empty()); // not installed
    CHECK(pair.port.Ready(pair.update));
    return nullptr;
}

const char* Locks() {
    const TempFolder temp;
    const fs::path file = temp.path() / "some.lock";
    {
        const FileLock alone(file);
        CHECK(alone.held() && !FileLock(file).held() && !FileLock(file, LockKind::kShared).held());
    }
    CHECK(!Exists(file));
    auto first = std::make_unique<FileLock>(file, LockKind::kShared), second = std::make_unique<FileLock>(file, LockKind::kShared);
    CHECK(first->held() && second->held() && !FileLock(file).held());
    first.reset();
    CHECK(!FileLock(file).held() && FileLock(file, LockKind::kShared).held()); // the other one still has it
    second.reset();
    CHECK(!Exists(file) && FileLock(file).held());
    Write(file, ""); // left by a program that was ended
    CHECK(FileLock(file, LockKind::kShared).held());
    CHECK(FileLock(file).held());
    CHECK(!Exists(file));
    // However often two take turns, never both.
    std::atomic<int> inside = 0, together = 0, turns = 0;
    const auto take_turns = [&] {
        for (int i = 0; i < 300; ++i) {
            const FileLock lock(file);
            if (!lock.held()) continue;
            together += inside.fetch_add(1) != 0;
            ++turns;
            --inside;
        }
    };
    std::thread one(take_turns), two(take_turns);
    one.join();
    two.join();
    CHECK(together == 0 && turns > 0);
    return nullptr;
}

fs::path self;
constexpr char kHoldArgument[] = "--hold", kGameArgument[] = "--game"; // the lock alone, or as src/loader.c takes it
constexpr int kRefused = 7;

// This program again, holding `folder` until its input ends.
FILE* Holding(const char* how, const fs::path& folder) {
#ifdef _WIN32
    const std::wstring command = L"\"\"" + self.wstring() + L"\" " + fs::path(how).wstring() + L" \"" + folder.wstring() + L"\"\"";
    return _wpopen(command.c_str(), L"w");
#else
    return popen(("'" + self.string() + "' " + how + " '" + folder.string() + "'").c_str(), "w");
#endif
}
int EndOf(FILE* pipe) {
#ifdef _WIN32
    return _pclose(pipe);
#else
    const int status = pclose(pipe);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

const char* AnotherProcess(const char* how) {
    const Pair pair;
    const fs::path update = pair.port.Paths(pair.update).app0;
    FILE* const game = Holding(how, update);
    REQUIRE(game != nullptr);
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (GameFolderFree(update) && std::chrono::steady_clock::now() < limit) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const RemoveAllResult removed = pair.RemoveUpdates();
    const bool intact = pair.Both();
    CHECK(EndOf(game) == 0); // the end of its input ends it
    CHECK(removed.refused == RemoveStatus::kGameRunning && intact);
    CHECK(pair.RemoveUpdates().ok() && pair.OnlyBase());
    return nullptr;
}
const char* AnotherProcessHolds() { return AnotherProcess(kHoldArgument); }
const char* TheGameHolds() { return AnotherProcess(kGameArgument); }

const char* GameDuringAChange() {
    const Pair pair;
    const fs::path update = pair.port.Paths(pair.update).app0;
    {
        const std::unique_ptr<FileLock> change = ChangeGameFolder(update);
        REQUIRE(change != nullptr);
        FILE* const game = Holding(kGameArgument, update);
        REQUIRE(game != nullptr);
        CHECK(EndOf(game) == kRefused);
        CHECK(!GameFolderPlayable(update));
    }
    CHECK(GameFolderPlayable(update));
    FILE* const game = Holding(kGameArgument, update);
    REQUIRE(game != nullptr);
    CHECK(EndOf(game) == 0);
    return nullptr;
}

int HoldUntilTold(const char* folder) {
    const std::unique_ptr<FileLock> game = HoldGameFolder(PathFromUtf8(folder));
    while (std::getchar() != EOF) {}
    return game ? 0 : 1;
}

int HoldAsTheGame(const char* folder) {
    TsrPathRequest request{};
    request.app0 = folder;
    static TsrPaths paths;
    if (!tsr_hold_game(&request, &paths)) return std::string_view(paths.error).starts_with("Another launcher window") ? kRefused : 1;
    while (std::getchar() != EOF) {}
    return std::string_view(paths.app0) == folder ? 0 : 2;
}

const char* TwoLaunchersOneSettingsFile() {
    const TempFolder temp;
    const fs::path file = temp.path() / "tsr.ini";
    LauncherSettings first(file);
    CHECK(first.SaveNow({{"vsync", "0"}}));
    LauncherSettings second(file);
    const auto enable = [](LauncherSettings& launcher, const std::string& id) {
        return launcher.UpdateNow("enabled_mods", [&](const std::string& stored) { return stored.empty() ? id : stored + "," + id; });
    };
    CHECK(enable(first, "a") && enable(second, "b"));
    CHECK(LauncherSettings(file).Get("enabled_mods") == "a,b" && LauncherSettings(file).Get("vsync") == "0");
    // Both at once: each change is there and the file is whole.
    std::atomic<int> saved = 0;
    const auto many = [&](LauncherSettings& launcher, const char* key) {
        for (int i = 1; i <= 40; ++i) saved += launcher.SaveNow({{key, std::to_string(i + 60)}});
    };
    std::thread one([&] { many(first, "overlay_scale"); });
    std::thread two([&] { many(second, "window_width"); });
    one.join();
    two.join();
    CHECK(saved == 80);
    const std::string text = Read(file);
    CHECK(text.find("overlay_scale = 100") != std::string::npos && text.find("window_width = 100") != std::string::npos);
    CHECK(text.find("enabled_mods = a,b") != std::string::npos && !Exists(temp.path() / "tsr.ini.lock") && !Exists(temp.path() / "tsr.ini.tmp"));
    // A file that cannot be read is not replaced by one with this change only.
    {
        const Faults faults([](std::string_view operation, const fs::path& path) {
            return operation == "read" && path.filename() == "tsr.ini" ? Error(std::errc::io_error) : std::error_code();
        });
        CHECK(!first.SaveNow({{"vsync", "1"}}) && !enable(first, "c"));
    }
    CHECK(Read(file) == text);
    return nullptr;
}

const char* TwoLaunchersOneReportHistory() {
    const TempFolder temp;
    const fs::path file = temp.path() / kReportHistoryFile;
    const auto report = [](const char* ticket, int64_t at) {
        TrackedReport made;
        made.ticket = ticket;
        made.receipt = std::string(64, 'a');
        made.submitted_at = at;
        return made;
    };
    ReportHistory first(file), second(file);
    first.Load();
    CHECK(first.Add(report("13S-AAAAAA", 1)));
    second.Load();
    CHECK(second.Add(report("13S-BBBBBB", 2)) && first.Add(report("13S-CCCCCC", 3)));
    ReportHistory stored(file);
    stored.Load();
    CHECK(stored.reports().size() == 3);
    // A newer status and a removal of the other launcher stay as well.
    CHECK(second.Save() && second.Apply({{"13S-AAAAAA", "fixed", 50, "0.2.0", ""}}) && second.Remove("13S-BBBBBB") && second.Save());
    CHECK(first.MarkSeen("13S-AAAAAA") == false && first.Save());
    stored.Load();
    CHECK(stored.reports().size() == 2);
    for (const TrackedReport& kept : stored.reports()) CHECK(kept.ticket != "13S-BBBBBB" && (kept.ticket != "13S-AAAAAA" || kept.status == "fixed"));
    return nullptr;
}

template <Rule rule> void Holds() {
    const char* const wrong = rule();
    const About about(wrong ? wrong : "sound");
    CHECK(!wrong);
}
template <InstallDefect defect, Rule rule> void Detects() {
    install_defect = defect;
    const int before = failures;
    const char* const wrong = rule();
    install_defect = INSTALL_SOUND;
    const About about(wrong ? wrong : "nothing found");
    CHECK(wrong && failures == before);
}

constexpr Scenario kScenarios[] = {
    {1261, "locks: shared, alone, left behind, many turns", Holds<Locks>},
    {1262, "an update is removed while it is installed", Holds<RemovalDuringInstallation>},
    {1263, "an update is installed while it is removed", Holds<InstallationDuringRemoval>},
    {1264, "a second launcher starts during a removal", Holds<StartDuringRemoval>},
    {1265, "a removal interrupted at each step", Holds<InterruptedRemoval>},
    {1266, "the backup of an interrupted installation", Holds<BackupOfAnInterruptedInstallation>},
    {1267, "a folder that cannot be moved: nothing changes", Holds<RemovalThatCannotMove>},
    {1268, "files of the player in a removed update", Holds<FilesOfThePlayer>},
    {1269, "a running game", Holds<RunningGame>},
    {1270, "a running game in another process", Holds<AnotherProcessHolds>},
    {1271, "the Xbox icons during an installation", Holds<IconsDuringInstallation>},
    {1272, "the undo record of a shared archive", Holds<RecordOfASharedArchive>},
    {1273, "a large file is written to the drive", Holds<LargeFileReachesTheDrive>},
    {1274, "updates over a damaged base game", Holds<DamagedBase>},
    {1275, "two launchers save settings", Holds<TwoLaunchersOneSettingsFile>},
    {1276, "two launchers keep reports", Holds<TwoLaunchersOneReportHistory>},
    {1277, "the game itself holds the version it starts", Holds<TheGameHolds>},
    {1278, "the game started while its version is changed", Holds<GameDuringAChange>},
    {1281, "defect: a removal without the lock", Detects<INSTALL_REMOVES_UNLOCKED, RemovalDuringInstallation>},
    {1282, "defect: the backup is forgotten", Detects<INSTALL_FORGETS_BACKUP, BackupOfAnInterruptedInstallation>},
    {1283, "defect: the start of a launcher without the lock", Detects<INSTALL_FINISHES_UNLOCKED, StartDuringRemoval>},
    {1284, "defect: the image is left", Detects<INSTALL_LEAVES_IMAGE, InterruptedRemoval>},
    {1285, "defect: the player's files are deleted", Detects<INSTALL_DELETES_OTHERS, FilesOfThePlayer>},
    {1286, "defect: the running game is ignored", Detects<INSTALL_IGNORES_GAME, RunningGame>},
    {1287, "defect: the icons without the lock", Detects<INSTALL_ICONS_UNLOCKED, IconsDuringInstallation>},
    {1288, "defect: only in the system's memory", Detects<INSTALL_NOT_ON_DRIVE, LargeFileReachesTheDrive>},
    {1289, "defect: the shared archive changes first", Detects<INSTALL_LATE_RECORD, RecordOfASharedArchive>},
};

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == kHoldArgument) return HoldUntilTold(argv[2]);
    if (argc == 3 && std::string_view(argv[1]) == kGameArgument) return HoldAsTheGame(argv[2]);
    self = fs::absolute(argv[0]);
    return RunAnnounced<kScenarios>("two launchers and a running game", argc, argv);
}
