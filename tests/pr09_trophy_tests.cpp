// npbind.dat and the trophy pack from the package to the player's trophies, which no installation may change.
#include "pr09_lab.h"

#include "announced.h"

using namespace pr09;
using trophies::PackStatus;

namespace {

constexpr int64_t kThen = 1'700'000'000, kLater = 1'800'000'000;
constexpr int32_t kAlreadyUnlocked = trophies::err::kTrophyAlreadyUnlocked;

fs::path App0(const Port& port, const GameBuild& build = Usa()) { return port.Paths(build).app0; }
trophies::PackResult PreparePack(const Port& port, const GameBuild& build = Usa()) {
    return trophies::PrepareTrophyPack(App0(port, build), UserOf(port));
}
fs::path TrophiesOf(const Port& port) { return trophies::TrophyDirectory(UserOf(port), kNpId); }

void InstallAgain(const Port& port, const Game& game) {
    REQUIRE(Expect(Install(port, kPackage, PutGame(port, "game", game), kBase, Replacing()), Status::kInstalled));
}
// A game from its package and a user with a trophy key.
void Play(const Port& port, const Game& game = BaseGame(Usa())) {
    InstallAgain(port, game);
    GiveTrophyKey(UserOf(port));
}

std::optional<std::string> IdOf(const std::string& bind) {
    const TempFolder folder;
    Write(folder.path() / "npbind.dat", bind);
    return trophies::ReadNpCommId(folder.path() / "npbind.dat");
}

// ---------------------------------------------------------------- npbind.dat ---

void ValidId() {
    const Port port;
    InstallAgain(port, BaseGame(Usa()));
    CHECK(trophies::ReadNpCommId(App0(port) / kBindFile) == kNpId);
    CHECK(PreparePack(port).np_comm_id == kNpId);
}
void NoId() {
    const Port port;
    Game game = BaseGame(Usa());
    std::erase_if(game.metas, [](const Meta& meta) { return meta.id == kNpBind; });
    InstallAgain(port, game);
    const trophies::PackResult pack = PreparePack(port);
    CHECK(pack.status == PackStatus::kNoNpBind && pack.np_comm_id.empty() && !Exists(UserOf(port) / "trophy"));
}
void InvalidId() {
    for (const char* id : {"NPWR0000A_00", "NPWR00000-00", "ABCD00000_00", "NPWR00000_0\\", "../../../../"}) {
        const About about(id);
        CHECK(!IdOf(NpBind(1, id)));
    }
    std::string other = NpBind();
    other[0] = '\0';
    CHECK(!IdOf(other));
    const Port port;
    Game game = BaseGame(Usa());
    game.metas[1].contents = NpBind(1, "../../../../");
    InstallAgain(port, game);
    CHECK(PreparePack(port).status == PackStatus::kNoNpBind && !Exists(UserOf(port) / "trophy"));
}
void TooSmall() {
    const std::string bind = NpBind();
    for (const size_t size : {0u, 4u, 0x80u, 0x8Fu}) {
        const About about(std::to_string(size) + " bytes");
        CHECK(!IdOf(bind.substr(0, size)));
    }
    CHECK(IdOf(bind.substr(0, 0x90)) == kNpId);
}
void NoKey() {
    const Port port;
    InstallAgain(port, BaseGame(Usa()));
    const trophies::PackResult pack = PreparePack(port);
    CHECK(pack.status == PackStatus::kKeyMissing && pack.np_comm_id == kNpId);
    CHECK(Read(trophies::TrophyIconPath(UserOf(port), kNpId, 1)) == "a made-up icon1");
    Session session(App0(port), UserOf(port), kThen);
    CHECK(session.Unlock(1) == 0 && Unlocks(UserOf(port)) == (std::map<int, int64_t>{{1, kThen}}));
}

// ---------------------------------------------------------------- the trophies ---

void Resources() {
    const Port port;
    Play(port);
    CHECK(PreparePack(port).status == PackStatus::kReady);
    const Files unpacked = ReadTree(TrophiesOf(port));
    for (const char* name : {"Xml/TROPCONF.XML", "Xml/TROP.XML", "Icons/TROP000.PNG", "Icons/TROP001.PNG", "Icons/TROP002.PNG", "pack.stamp"}) {
        CHECK(unpacked.contains(name));
    }
    CHECK(unpacked.at("Icons/TROP002.PNG") == "a made-up icon2" && !Exists(TrophiesOf(port) / ".extract"));
}
void SetLoaded() {
    const Port port;
    Play(port);
    REQUIRE(PreparePack(port).status == PackStatus::kReady);
    const std::optional<trophies::TrophySet> set = trophies::LoadTrophySet(UserOf(port), kNpId);
    REQUIRE(set.has_value());
    CHECK(set->np_comm_id == kNpId && set->title == "Made-up trophies" && set->trophies.size() == 3);
    CHECK(set->Count(trophies::Grade::kPlatinum) == 1 && set->Count(trophies::Grade::kGold) == 1);
    CHECK(set->Find(2) && set->Find(2)->hidden && set->Find(2)->name == "Trophy 2");
}
void ProgressStays() {
    const Port port;
    Play(port);
    CHECK(Session(App0(port), UserOf(port), kThen).Unlock(1) == 0);
    Session next(App0(port), UserOf(port), kLater);
    CHECK(next.Unlocked() == 1 && next.Unlock(2) == 0 && next.platinum == 0);
    CHECK(Session(App0(port), UserOf(port), kLater).Unlocked() == 3);
}
void UnlockedBefore() {
    const Port port;
    Play(port);
    REQUIRE(Session(App0(port), UserOf(port), kThen).Unlock(1) == 0);
    Session next(App0(port), UserOf(port), kLater);
    trophies::UnlockNotice notice;
    CHECK(next.Unlock(1) == kAlreadyUnlocked && !next.service.TakeNotice(notice));
    CHECK(Unlocks(UserOf(port)) == (std::map<int, int64_t>{{1, kThen}}));
}
void Dates() {
    const Port port;
    Play(port);
    REQUIRE(Session(App0(port), UserOf(port), kThen).Unlock(1) == 0);
    REQUIRE(Session(App0(port), UserOf(port), kLater).Unlock(2) == 0);
    CHECK(Unlocks(UserOf(port)) == (std::map<int, int64_t>{{0, kLater}, {1, kThen}, {2, kLater}}));
}

// One trophy earned before `change`, the rest after it.
void KeepsTrophies(const Port& port, const GameBuild& after, const std::function<void()>& change) {
    REQUIRE(Session(App0(port), UserOf(port), kThen).Unlock(1) == 0);
    const Snapshot before = Take(UserOf(port));
    change();
    CHECK(Take(UserOf(port)) == before);
    Session next(App0(port, after), UserOf(port), kLater);
    CHECK(next.Unlocked() == 1 && next.Unlock(2) == 0 && next.platinum == 0);
    CHECK(Unlocks(UserOf(port)) == (std::map<int, int64_t>{{0, kLater}, {1, kThen}, {2, kLater}}));
}
void Reinstalled() {
    const Port port;
    Play(port);
    KeepsTrophies(port, Usa(), [&] { InstallAgain(port, BaseGame(Usa())); });
}
void UpdatedGame() {
    const Port port;
    Play(port);
    const GameBuild& update = Of("CUSA19610-1.01");
    KeepsTrophies(port, update, [&] {
        CHECK(Expect(Install(port, kPackage, PutGame(port, "update", UpdateGame(update)), kUpdate), Status::kInstalled));
    });
}
void OldPack() {
    const Port port;
    InstallAgain(port, BaseGame(Usa()));
    CHECK(PreparePack(port).status == PackStatus::kKeyMissing);
    GiveTrophyKey(UserOf(port));
    CHECK(PreparePack(port).status == PackStatus::kReady);
    const Snapshot prepared = Take(TrophiesOf(port));
    CHECK(PreparePack(port).status == PackStatus::kReady && Take(TrophiesOf(port)) == prepared);
    Game game = BaseGame(Usa());
    game.metas[2].contents = TrophyPack("an icon of another size");
    InstallAgain(port, game);
    CHECK(PreparePack(port).status == PackStatus::kReady);
    CHECK(Read(trophies::TrophyIconPath(UserOf(port), kNpId, 0)) == "an icon of another size0");
}
void Regions() {
    const GameBuild& japan = Of(kJapan100);
    const Port port;
    Game game = BaseGame(japan);
    game.metas[1].contents = NpBind(69, kOtherNpId);
    game.metas[2].contents = TrophyPack("another icon", kOtherNpId);
    Play(port);
    REQUIRE(Session(App0(port), UserOf(port), kThen).Unlock(1) == 0);
    const Files usa = ReadTree(App0(port));
    REQUIRE(Expect(Install(port, kPackage, PutGame(port, "japan", game), kBase), Status::kInstalled));
    CHECK(Holds(port, japan, game.Installed()) && ReadTree(App0(port)) == usa);
    Session other(App0(port, japan), UserOf(port), kLater);
    CHECK(other.Unlocked() == 0 && other.Unlock(2) == 0);
    CHECK(Unlocks(UserOf(port)) == (std::map<int, int64_t>{{1, kThen}}));
    CHECK(Unlocks(UserOf(port), kOtherNpId) == (std::map<int, int64_t>{{2, kLater}}));
    const Files games = port.GameFiles();
    CHECK(Expect(Install(port, kPackage, PutGame(port, "europe", UpdateGame(Update())), kUpdate), Status::kUpdateForOtherTitle));
    CHECK(port.GameFiles() == games && port.Clean());
}
void SavesAndSettings() {
    const Port port;
    const GameBuild& update = Of("CUSA19610-1.02");
    InstallAgain(port, BaseGame(Usa()));
    CHECK(Expect(Install(port, kPackage, PutGame(port, "update", UpdateGame(update)), kUpdate), Status::kInstalled));
    InstallAgain(port, BaseGame(Usa()));
    CHECK(port.UserFilesIntact() && Ready(port, update));
}

// What launcher 0.1.0 installed differs behind everything the port reads of npbind.dat.
void With010() {
    const Port port;
    const Game game = BaseGame(Usa());
    SetUp(port, Usa(), From010(game.Installed()));
    GiveTrophyKey(UserOf(port));
    CHECK(!FooterIsRight(InstalledBind(port, Usa())) && PreparePack(port).status == PackStatus::kReady && PreparePack(port).np_comm_id == kNpId);
    const Snapshot pack = Take(TrophiesOf(port) / "Xml");
    KeepsTrophies(port, Usa(), [&] { InstallAgain(port, game); });
    CHECK(FooterIsRight(InstalledBind(port, Usa())) && Take(TrophiesOf(port) / "Xml") == pack);
}

constexpr Scenario kScenarios[] = {
    {56, "a valid NP Communication ID", ValidId},
    {57, "no npbind.dat", NoId},
    {58, "an NP Communication ID of another form", InvalidId},
    {59, "npbind.dat too small", TooSmall},
    {60, "valid metadata without the player's key", NoKey},
    {61, "valid metadata and its trophy files", Resources},
    {62, "the trophies are loaded", SetLoaded},
    {63, "progress stays", ProgressStays},
    {64, "a trophy unlocked before", UnlockedBefore},
    {65, "the dates of the trophies", Dates},
    {66, "trophies after installing again", Reinstalled},
    {67, "trophies after an update", UpdatedGame},
    {68, "an old prepared pack", OldPack},
    {69, "each region with its own files and trophies", Regions},
    {70, "saves and settings", SavesAndSettings},
    {108, "trophies with npbind.dat of launcher 0.1.0", With010},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("pull request 9, trophies", argc, argv); }
