// Every rule about metadata entries and trophies against the defect it is there for: it holds, it fails with the defect and
// it holds again without it. The defects are in pr09_defects/.
#include "pr09_lab.h"

#include "announced.h"

#include "pr09_defects/defects.h"

using namespace pr09;
using defects::Defect;

namespace {

constexpr int64_t kThen = 1'700'000'000;

class Injected {
public:
    explicit Injected(Defect defect) { defects::active = defect; }
    ~Injected() { defects::active = Defect::kNone; }
    Injected(const Injected&) = delete;
    Injected& operator=(const Injected&) = delete;
};

template <typename Rule> void Detects(Defect defect, Rule&& rule) {
    CHECK(rule());
    {
        const Injected injected(defect);
        const bool held = rule();
        CHECK(!held);
    }
    CHECK(rule());
}

// The rules look without checking, so that a defect fails the rule and not the program.
bool Extracts(const std::string& contents, bool sealed = true) {
    const Unsealed done = Unseal(Envelope({{kNpBind, contents, sealed}}));
    return done.result.ok() && done.files.at(kBindFile) == contents;
}
bool Refuses(const Unsealed& done) { return done.result.code == PackageResult::kReadFailed && !done.files.contains(kBindFile); }

InstallResult InstallOver(const Port& port, const Game& game) { return Install(port, kPackage, PutGame(port, "game", game), kBase, Replacing()); }
void SetUpSound(const Port& port, const Files& files) {
    const Defect asked = std::exchange(defects::active, Defect::kNone);
    SetUp(port, Usa(), files);
    defects::active = asked;
}

// ---------------------------------------------------------------- entries ---

void OriginalDefect() {
    // Entries of whole blocks and plain ones never had it.
    Detects(Defect::kSealedTail, [] { return Extracts(NpBind()); });
    const Injected injected(Defect::kSealedTail);
    const bool others = Extracts(Noise(160, 81)) && Extracts(Noise(5, 81), false);
    const Unsealed done = Unseal(Envelope({{kNpBind, NpBind()}}));
    REQUIRE(done.files.contains(kBindFile));
    const std::string& bind = done.files.at(kBindFile);
    CHECK(others && bind.size() == kBindSize && bind.substr(0, 528) == NpBind().substr(0, 528) && !FooterIsRight(bind));
}
void LastBlockCut() { Detects(Defect::kCutLastBlock, [] { return Extracts(NpBind()); }); }
void StoredSizeWritten() { Detects(Defect::kStoredSize, [] { return Extracts(NpBind()); }); }
void FirstByteChanged() { Detects(Defect::kFirstByte, [] { return Extracts(NpBind()); }); }
void FooterByteChanged() {
    Detects(Defect::kFooterByte, [] {
        const Unsealed done = Unseal(Envelope({{kNpBind, NpBind()}}));
        return done.result.ok() && FooterIsRight(done.files.at(kBindFile));
    });
}
void BytesAdded() { Detects(Defect::kMoreBytes, [] { return Extracts(NpBind()); }); }
void ReadErrorIgnored() {
    Detects(Defect::kIgnoreReadError, [] {
        std::optional<Faults> faults;
        return Refuses(Unseal(Envelope({{kNpBind, NpBind()}}), [&](const fs::path&) { faults.emplace(FailOn("read file", ".pkg", std::errc::io_error)); }));
    });
}
void IncompleteAccepted() {
    Detects(Defect::kAcceptIncomplete, [] { return Refuses(Unseal(Envelope({{kNpBind, NpBind()}}, 1))); });
}
void PlainChanged() { Detects(Defect::kCutPlain, [] { return Extracts(Noise(37, 89), false); }); }
void AlignedRefused() { Detects(Defect::kRefuseAligned, [] { return Extracts(Noise(160, 90)); }); }
void ContentsSwapped() {
    Detects(Defect::kSwapEntries, [] {
        const Unsealed done = Unseal(Envelope({{kNpTitle, Noise(160, 91)}, {kNpBind, NpBind()}}));
        return done.result.ok() && done.files.at(kTitleFile) == Noise(160, 91) && done.files.at(kBindFile) == NpBind();
    });
}

// ---------------------------------------------------------------- installations ---

void BaseBeforeUpdate() {
    Detects(Defect::kBaseGoesFirst, [] {
        const Port port;
        const GameBuild& update = Of("CUSA19610-1.01");
        return InstallOver(port, BaseGame(Usa())).ok() && Install(port, kPackage, PutGame(port, "update", UpdateGame(update)), kUpdate).ok() &&
               InstalledBind(port, update) == BindOf(update);
    });
}
void TableBeforeFileSystem() {
    Detects(Defect::kTableGoesFirst, [] {
        const Port port;
        Game game = BaseGame(Usa());
        game.files[kBindFile] = NpBind(93);
        return InstallOver(port, game).ok() && InstalledBind(port, Usa()) == NpBind(93);
    });
}
void PartKept() {
    Detects(Defect::kKeepPartial, [] {
        const Port port;
        const fs::path game = PutGame(port, "game", WithoutTrophies(BaseGame(Usa())), 3);
        return !Install(port, kPackage, game, kBase).ok() && port.GameFiles().empty();
    });
}
void OldGameLost() {
    const Files old = From010(BaseGame(Usa()).Installed());
    Detects(Defect::kLoseOldGame, [&] {
        const Port port;
        SetUpSound(port, old);
        const Faults faults([](std::string_view operation, const fs::path& path) {
            const bool image = path.parent_path().filename() == "image" && path.extension() == ".install-temp";
            return operation == "rename" && image ? std::make_error_code(std::errc::no_space_on_device) : std::error_code();
        });
        return !InstallOver(port, BaseGame(Usa())).ok() && Holds(port, Usa(), old);
    });
}
void SizeIsEnough() {
    Detects(Defect::kSizeIsEnough, [] {
        const Port port;
        SetUpSound(port, From010(BaseGame(Usa()).Installed()));
        return InstallOver(port, BaseGame(Usa())).ok() && FooterIsRight(InstalledBind(port, Usa()));
    });
}
void WrongRegion() {
    Detects(Defect::kMixRegions, [] {
        const Port port;
        SetUpSound(port, BaseGame(Usa()).Installed());
        const fs::path update = PutGame(port, "update", UpdateGame(Update()));
        return Install(port, kPackage, update, kUpdate).status == Status::kUpdateForOtherTitle;
    });
}

// ---------------------------------------------------------------- trophies ---

bool KeepsTrophies() {
    const Port port;
    if (!InstallOver(port, BaseGame(Usa())).ok()) {
        return false;
    }
    GiveTrophyKey(UserOf(port));
    const std::map<int, int64_t> earned{{1, kThen}};
    return Session(port.Paths(Usa()).app0, UserOf(port), kThen).Unlock(1) == 0 && Unlocks(UserOf(port)) == earned &&
           InstallOver(port, BaseGame(Usa())).ok() && Unlocks(UserOf(port)) == earned;
}
void TrophiesDeleted() { Detects(Defect::kDeleteTrophies, KeepsTrophies); }
void DatesChanged() { Detects(Defect::kChangeDates, KeepsTrophies); }
void OldPackUsed() {
    Detects(Defect::kOldPackStays, [] {
        const Port port;
        GiveTrophyKey(UserOf(port));
        Game game = BaseGame(Usa());
        const fs::path app0 = port.Paths(Usa()).app0;
        if (!InstallOver(port, game).ok() || trophies::PrepareTrophyPack(app0, UserOf(port)).status != trophies::PackStatus::kReady) {
            return false;
        }
        game.metas[2].contents = TrophyPack("an icon of another size");
        return InstallOver(port, game).ok() && trophies::PrepareTrophyPack(app0, UserOf(port)).status == trophies::PackStatus::kReady &&
               Read(trophies::TrophyIconPath(UserOf(port), kNpId, 1)) == "an icon of another size1";
    });
}

constexpr Scenario kScenarios[] = {
    {81, "the end of a sealed entry stays sealed", OriginalDefect},
    {82, "the last block is cut", LastBlockCut},
    {83, "the stored size is written", StoredSizeWritten},
    {84, "the first byte is another", FirstByteChanged},
    {85, "a byte of the footer is another", FooterByteChanged},
    {86, "bytes are added", BytesAdded},
    {87, "a read error is ignored", ReadErrorIgnored},
    {88, "an incomplete entry is accepted", IncompleteAccepted},
    {89, "a plain entry is changed", PlainChanged},
    {90, "an entry of whole blocks is refused", AlignedRefused},
    {91, "two entries change places", ContentsSwapped},
    {92, "the base game goes before the update", BaseBeforeUpdate},
    {93, "the entry table goes before the file system", TableBeforeFileSystem},
    {94, "a part stays after a failure", PartKept},
    {95, "the old installation is lost", OldGameLost},
    {96, "trophies are deleted", TrophiesDeleted},
    {97, "the dates of trophies change", DatesChanged},
    {98, "an old prepared pack stays", OldPackUsed},
    {99, "another region is accepted", WrongRegion},
    {100, "the size alone is enough", SizeIsEnough},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("pull request 9, counterproofs", argc, argv); }
