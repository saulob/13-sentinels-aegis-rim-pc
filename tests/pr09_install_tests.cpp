// The metadata entries through every way to install: base games, updates, both at once and folders, what a failure leaves
// behind, and each of the supported builds.
#include "pr09_lab.h"

#include "announced.h"

using namespace pr09;

namespace {

const GameBuild& Usa101() { return Of("CUSA19610-1.01"); }

InstallResult InstallBase(const Port& port, const Game& game, InstallHooks hooks = {}) {
    return Install(port, kPackage, PutGame(port, "game", game), kBase, std::move(hooks));
}
InstallResult InstallUpdate(const Port& port, const Game& game, InstallHooks hooks = {}) {
    return Install(port, kPackage, PutGame(port, "update", game), kUpdate, std::move(hooks));
}
Files Updated(const Game& base, const Game& update) { return Overlay(base.Installed(), update.Installed()); }
fs::path Beside(const fs::path& folder, const char* suffix) { return folder.parent_path() / (Utf8(folder.filename()) + suffix); }

// Whether npbind.dat is in one of the build's staging folders.
bool IsUnpacked(const Port& port, const GameBuild& build) {
    const fs::path app0 = port.Paths(build).app0;
    return Exists(Beside(app0, ".install-temp") / kBindFile) || Exists(Beside(app0, ".install-update") / kBindFile);
}

// ---------------------------------------------------------------- ways to install ---

void BaseInstall() {
    const Port port;
    const Game game = BaseGame(Usa());
    CHECK(Expect(InstallBase(port, game), Status::kInstalled) && Holds(port, Usa(), game.Installed()));
    CHECK(FooterIsRight(InstalledBind(port, Usa())) && port.UserFilesIntact() && port.Clean());
}
void UpdateInstall() {
    const Port port;
    const Files base = BaseGame(Usa()).Installed();
    SetUp(port, Usa(), base);
    const Game update = UpdateGame(Usa101());
    CHECK(Expect(InstallUpdate(port, update), Status::kInstalled) && Holds(port, Usa101(), Overlay(base, update.Installed())));
    CHECK(FooterIsRight(InstalledBind(port, Usa101())));
}
void BaseThenUpdate() {
    const Port port;
    const Game base = BaseGame(Usa()), update = UpdateGame(Usa101());
    REQUIRE(Expect(InstallBase(port, base), Status::kInstalled));
    CHECK(Expect(InstallUpdate(port, update), Status::kInstalled) && Holds(port, Usa101(), Updated(base, update)));
    CHECK(Holds(port, Usa(), base.Installed()) && InstalledBind(port, Usa()) != InstalledBind(port, Usa101()));
}
void Together() {
    const Game base = WithMetadata(Base(), UnknownExecutable()), update = UpdateGame(Update());
    for (const InstallSource from : kSources) {
        const About about("the base game " + By(from));
        const Port port;
        const fs::path game = from == kPackage ? PutGame(port, "base", base) : port.Source("base", base.Installed());
        CHECK(Expect(Join(port, {from, game}, {kPackage, PutGame(port, "update", update)}), Status::kInstalled));
        CHECK(Holds(port, Update(), Updated(base, update)) && FooterIsRight(InstalledBind(port, Update())));
    }
}
void Again() {
    const Port port;
    const Game game = BaseGame(Usa());
    REQUIRE(Expect(InstallBase(port, game), Status::kInstalled));
    const Files installed = port.GameFiles();
    CHECK(Expect(InstallBase(port, game), Status::kUpToDate) && port.GameFiles() == installed);
    const InstallResult again = InstallBase(port, game, Replacing());
    CHECK(Expect(again, Status::kInstalled) && again.kept.empty() && Holds(port, Usa(), game.Installed()) && port.Clean());
}
void OldInstallation() {
    const Port port;
    const Game game = BaseGame(Usa());
    const Files old = From010(game.Installed());
    SetUp(port, Usa(), old);
    CHECK(Ready(port, Usa()) && !FooterIsRight(InstalledBind(port, Usa())));
    CHECK(!FinishInterruptedInstalls(port.roots(), Known()) && Holds(port, Usa(), old));
    CHECK(Expect(InstallBase(port, game), Status::kUpToDate) && Holds(port, Usa(), old));
    const InstallResult replaced = InstallBase(port, game, Replacing());
    CHECK(Expect(replaced, Status::kInstalled) && replaced.kept.empty() && Holds(port, Usa(), game.Installed()));
    CHECK(port.UserFilesIntact() && port.Clean());
}
void UpdateGoesFirst() {
    const Port port;
    const Game base = BaseGame(Usa());
    Game update = UpdateGame(Usa101());
    std::erase_if(update.metas, [](const Meta& meta) { return meta.id != kNpBind; });
    REQUIRE(Expect(InstallBase(port, base), Status::kInstalled) && Expect(InstallUpdate(port, update), Status::kInstalled));
    const Files installed = ReadTree(port.Paths(Usa101()).app0), of_base = base.Installed();
    CHECK(installed.at(kBindFile) == BindOf(Usa101()));
    CHECK(installed.at(kTitleFile) == of_base.at(kTitleFile) && installed.at(kPackFile) == of_base.at(kPackFile));
}
void FileSystemGoesFirst() {
    const Port port;
    Game game = BaseGame(Usa());
    game.files[kBindFile] = NpBind(48);
    game.files[kPackFile] = TrophyPack("the file system's icon");
    CHECK(Expect(InstallBase(port, game), Status::kInstalled) && Holds(port, Usa(), game.Installed()));
    CHECK(InstalledBind(port, Usa()) == NpBind(48));
}
void FromFolder() {
    for (const bool old : {false, true}) {
        const About about(old ? "unpacked by 0.1.0" : "whole");
        const Port port;
        const Files game = old ? From010(BaseGame(Usa()).Installed()) : BaseGame(Usa()).Installed();
        const fs::path folder = port.Source("game", game);
        const Snapshot before = Take(folder);
        CHECK(Expect(Install(port, kFolder, folder, kBase), Status::kInstalled) && Holds(port, Usa(), game));
        CHECK(Take(folder) == before);
    }
}
void FromMergedFolder() {
    const Port port;
    const Files game = Updated(BaseGame(Usa()), UpdateGame(Usa101()));
    CHECK(Expect(Install(port, kFolder, port.Source("game", game), kBase), Status::kInstalled) && Holds(port, Usa101(), game));
    CHECK(InstalledBind(port, Usa101()) == BindOf(Usa101()));
}

// ---------------------------------------------------------------- failures ---

struct Attempt {
    const Port& port;
    const GameBuild& build;
    std::function<InstallResult(InstallHooks hooks)> run;
};

// A base game, an update and both at once, each over what launcher 0.1.0 had installed of that build. The packages lose
// their last `cut` bytes.
void EachWay(size_t cut, const std::function<void(const Attempt& attempt)>& check) {
    const auto over = [](const Port& port, const GameBuild& base, const GameBuild& build) {
        SetUp(port, base, From010(BaseGame(base).Installed()));
        if (&build != &base) {
            SetUp(port, build, From010(Updated(BaseGame(base), UpdateGame(build))));
        }
    };
    {
        const About about("a base game");
        const Port port;
        over(port, Usa(), Usa());
        const fs::path game = PutGame(port, "game", WithoutTrophies(BaseGame(Usa())), cut);
        check({port, Usa(), [&](InstallHooks hooks) { return Install(port, kPackage, game, kBase, std::move(hooks)); }});
    }
    {
        const About about("an update");
        const Port port;
        over(port, Usa(), Usa101());
        const fs::path update = PutGame(port, "update", UpdateGame(Usa101()), cut);
        check({port, Usa101(), [&](InstallHooks hooks) { return Install(port, kPackage, update, kUpdate, std::move(hooks)); }});
    }
    {
        const About about("both at once");
        const Port port;
        over(port, Base(), Update());
        const InstallPart base{kPackage, PutGame(port, "base", BaseGame(Base()))}, update{kPackage, PutGame(port, "update", UpdateGame(Update()), cut)};
        check({port, Update(), [&](InstallHooks hooks) { return Join(port, base, update, std::move(hooks)); }});
    }
}
void EachWayFails(Status status, size_t cut = 0, const installfs::FaultHook& fault = {}) {
    EachWay(cut, [&](const Attempt& attempt) {
        const Untouched before(attempt.port);
        {
            const Faults faults(fault);
            CHECK(Expect(attempt.run(Replacing()), status));
        }
        before.Check();
        CHECK(Ready(attempt.port, attempt.build));
    });
}

void Cancelled() {
    EachWay(0, [](const Attempt& attempt) {
        const Untouched before(attempt.port);
        bool unpacked = false;
        InstallHooks hooks = Replacing();
        hooks.progress = [&](uint64_t, uint64_t) {
            unpacked |= IsUnpacked(attempt.port, attempt.build);
            return !unpacked;
        };
        CHECK(Expect(attempt.run(std::move(hooks)), Status::kCancelled) && unpacked);
        before.Check();
    });
}
void DiskFull() { EachWayFails(Status::kNoSpace, 0, FailOn("write", "npbind.dat", std::errc::no_space_on_device)); }
void DamagedOverInstalled() { EachWayFails(Status::kReadFailed, 3); }

// The staged game or boot image cannot take its place.
installfs::FaultHook StaysStaged(const char* root) {
    return [root](std::string_view operation, const fs::path& path) {
        const bool staged = path.parent_path().filename() == root && Utf8(path).ends_with(".install-temp");
        return operation == "rename" && staged ? std::make_error_code(std::errc::no_space_on_device) : std::error_code();
    };
}
void NotPromoted() { EachWayFails(Status::kWriteFailed, 0, StaysStaged("prepared")); }
void RolledBack() {
    EachWayFails(Status::kWriteFailed, 0, StaysStaged("image"));
    const Port port;
    const Game game = BaseGame(Usa());
    SetUp(port, Usa(), From010(game.Installed()));
    {
        const Faults faults(StaysStaged("image"));
        CHECK(Expect(InstallBase(port, game, Replacing()), Status::kWriteFailed));
    }
    CHECK(Expect(InstallBase(port, game, Replacing()), Status::kInstalled) && Holds(port, Usa(), game.Installed()));
}
void OthersFiles() {
    const Port port;
    const Game game = BaseGame(Usa());
    const Files others{{"notes.txt", "mine"}, {"sce_sys/npbind.dat.old", BindOf010(NpBind())}};
    SetUp(port, Usa(), From010(game.Installed()));
    const fs::path app0 = port.Paths(Usa()).app0;
    WriteTree(app0, others);
    const InstallResult result = InstallBase(port, game, Replacing());
    CHECK(Expect(result, Status::kInstalled) && result.kept.size() == 1 && ReadTree(Beside(app0, ".kept-files")) == others);
    CHECK(Holds(port, Usa(), game.Installed()) && port.UserFilesIntact());
}

// ---------------------------------------------------------------- the supported builds ---

// From packages, then from a folder with the same files.
void InstallsBuild(const GameBuild& build, const std::string& eboot, const Files& more = {}) {
    const About about(build.label);
    const GameBuild* base = BaseBuildOf(build, Known());
    Game game = base ? UpdateGame(build) : BaseGame(build);
    game.files = Overlay(WithEboot(std::move(game.files), eboot), more);
    const Files finished = base ? Updated(BaseGame(*base), game) : game.Installed();
    {
        const Port port;
        if (base) {
            REQUIRE(Expect(InstallBase(port, BaseGame(*base)), Status::kInstalled));
        }
        CHECK(Expect(base ? InstallUpdate(port, game) : InstallBase(port, game), Status::kInstalled) && Holds(port, build, finished));
        CHECK(InstalledBind(port, build) == BindOf(build) && FooterIsRight(InstalledBind(port, build)));
        CHECK(port.UserFilesIntact() && port.Clean());
    }
    const Port port;
    CHECK(Expect(Install(port, kFolder, port.Source("game", finished)), Status::kInstalled) && Holds(port, build, finished));
}

constexpr char kKeys[][16] = {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02", "CUSA19620-1.00", "CUSA19620-1.01",
                              "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"};
template <size_t i> void Supported() { InstallsBuild(Of(kKeys[i]), LabEboot(Of(kKeys[i]))); }

void OtherPackagings() {
    CHECK(Known().size() == std::size(kKeys));
    for (const GameBuild& build : Known()) {
        InstallsBuild(build, LabEboot(build, kSameSizeComment));
    }
    const Files older = OlderModules();
    CHECK(Update().alternate_eboots.size() == 1);
    InstallsBuild(Update(), LabEboot(Update(), 1), older);
}

constexpr Scenario kScenarios[] = {
    {41, "a base game", BaseInstall},
    {42, "an update over an installed base game", UpdateInstall},
    {43, "a base game, then its update", BaseThenUpdate},
    {44, "a base game together with its update", Together},
    {45, "the same package again", Again},
    {46, "an installation of launcher 0.1.0", OldInstallation},
    {47, "the update's entry goes before the base game's", UpdateGoesFirst},
    {48, "the file system goes before the entry table", FileSystemGoesFirst},
    {49, "a game folder", FromFolder},
    {50, "a folder with the update applied", FromMergedFolder},
    {51, "cancelled after npbind.dat was unpacked", Cancelled},
    {52, "no space left for npbind.dat", DiskFull},
    {53, "the staged game cannot take its place", NotPromoted},
    {54, "the old installation is put back", RolledBack},
    {55, "files of others in the game folder", OthersFiles},
    {71, "USA 1.00", Supported<0>},
    {72, "USA 1.01", Supported<1>},
    {73, "USA 1.02", Supported<2>},
    {74, "Europe 1.00", Supported<3>},
    {75, "Europe 1.01", Supported<4>},
    {76, "Japan 1.00", Supported<5>},
    {77, "Japan 1.03", Supported<6>},
    {78, "Japan 1.04", Supported<7>},
    {79, "Asia, VERSION 01.01", Supported<8>},
    {80, "the builds in other packagings", OtherPackagings},
    {107, "a damaged package over an installed game", DamagedOverInstalled},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("pull request 9, installations", argc, argv); }
