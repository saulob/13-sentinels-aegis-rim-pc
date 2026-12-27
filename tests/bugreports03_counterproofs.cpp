// Every rule about the European base game against the defect it is there for: it holds, it fails with the defect and it
// holds again without it. The defects are in bugreports03_defects/.
#include "bugreports03_lab.h"

#include "announced.h"

#include "bugreports03_defects/defects.h"
#include "install_report.h"
#include "tsr_launcher.h"

using namespace europe;
using defects::Defect;

namespace {

constexpr char kLogName[] = "13_sentinels_aegis_rim_012.log";

// The rules below look without checking, so that a defect fails the rule and not the program.
InstallResult Try(const Files& game, PackageKind kind = kBase, InstallSource from = kPackage) {
    const Port port;
    return Install(port, from, Put(port, from, "game", game), kind);
}
InstallResult TryPair(const Files& game, const Files& patch) {
    const Port port;
    const Pair pair(port, game, patch);
    return Join(port, pair.base, pair.update);
}

template <typename Rule> void Detects(Defect defect, Rule&& rule) {
    CHECK(rule());
    defects::active = defect;
    bool held = true;
    try {
        held = rule();
    } catch (...) {
        defects::active = Defect::kNone;
        throw;
    }
    defects::active = Defect::kNone;
    CHECK(!held);
    CHECK(rule());
}

// A known executable installs and this one is refused as what it is; a refusal by a later check is not this rule's.
void RefusesEboot(Defect defect, const std::string& eboot, Status status = Status::kUnsupportedBuild, InstallSource from = kPackage) {
    Detects(defect, [&] {
        return Try(LabGame(Base()), kBase, from).ok() && Try(WithEboot(LabGame(Base()), eboot), kBase, from).status == status;
    });
}
void RefusesChange(Defect defect, std::string_view change) { RefusesEboot(defect, LabEboot(Base(), change)); }

void BySize() {
    const std::string other = LabEboot(Base(), kDataByte);
    REQUIRE(other.size() == defects::known_eboot.size());
    RefusesEboot(Defect::kAcceptSize, other);
}
void ByTitle() { RefusesEboot(Defect::kAcceptTitle, Pack(MakeSpec("somebody's own program", kSdk, false)).file); }
void ByVersion() { RefusesEboot(Defect::kAcceptVersion, LabEboot(Update()), Status::kMixedFiles); }
void ByArchives() { RefusesEboot(Defect::kAcceptArchives, LabEboot(Base(), kCodeByte), Status::kUnknownExecutable, kFolder); }
void ByReport() {
    const Files game = Reported();
    REQUIRE(Sha256(game.at("eboot.bin")) == defects::reported_sha256);
    Detects(Defect::kAcceptReported, [&] {
        const InstallResult result = Try(game);
        return result.status == Status::kUnsupportedBuild && result.diagnosed.variant;
    });
}
void OtherCode() { RefusesChange(Defect::kIgnoreCode, kCodeByte); }
void OtherData() { RefusesChange(Defect::kIgnoreData, kDataByte); }
void OtherRelocations() { RefusesChange(Defect::kIgnoreRelocations, "a relocation"); }
void OtherImports() {
    Spec spec = EbootSpec(Base());
    PartOf(spec, kDynamic).bytes[8] ^= 1;
    RefusesEboot(Defect::kIgnoreImports, Pack(spec).file);
}

void UnprovenModule() {
    Detects(Defect::kAcceptUnknownModule, [] {
        return TryPair(UnknownExecutable(), OfficialUpdate()).ok() && TryPair(Reported(), OfficialUpdate()).status == Status::kUnprovenModule;
    });
}
void MixedModule() {
    const Files mixed = Overlay(LabGame(Base()), {{kLibc, LabGame(Of("CUSA10602-1.00")).at(kLibc)}});
    Detects(Defect::kAcceptMixedModule, [&] { return Try(mixed, kBase, kFolder).status == Status::kMixedFiles; });
}

void IncompletePackage() {
    // The game's files are all there; only what follows them is missing.
    std::string package = FakePackage(LabGame(Base()));
    PutBe(package, 0x430, uint64_t(package.size() + 0x10000));
    Detects(Defect::kAcceptIncompletePackage, [&] {
        const Port port;
        const fs::path file = port.temp() / "player" / "game.pkg";
        Write(file, package);
        return Install(port, kPackage, file, kBase).status == Status::kIncomplete;
    });
}
void UpdateAsBase() {
    Detects(Defect::kUpdateIsBase, [] { return Try(OfficialUpdate()).status == Status::kExpectedBasePackage; });
}
void OtherGame() {
    const Files game = Overlay(LabGame(Base()), {{"sce_sys/param.sfo", Sfo({{"APP_VER", "01.00"},
                                                                            {"CATEGORY", "gd"},
                                                                            {"CONTENT_ID", "EP0177-CUSA10454_00-DRAGONSCROWNPRO0"},
                                                                            {"TITLE", "Dragon's Crown Pro"},
                                                                            {"TITLE_ID", "CUSA10454"},
                                                                            {"VERSION", "01.00"}})}});
    Detects(Defect::kAcceptOtherGame, [&] {
        const Port port;
        bool unpacked = false;
        InstallHooks hooks;
        hooks.phase = [&](const char* phase) { unpacked |= Has(phase, "Unpacking"); };
        return Install(port, kPackage, Put(port, kPackage, "game", game), kBase, hooks).status == Status::kWrongGame && !unpacked;
    });
}
void OtherRegion() {
    Detects(Defect::kAcceptOtherRegion,
            [] { return TryPair(UnknownExecutable(), LabUpdate(Of("CUSA19610-1.01"))).status == Status::kUpdateForOtherTitle; });
}

void OtherImage() {
    const Port port;
    REQUIRE(Expect(Install(port, kFolder, port.Source("game", LabGame(Base()))), Status::kInstalled));
    const fs::path report = port.Paths(Base()).image_dir / "image.json";
    std::string text = Read(report);
    const std::string own = Base().eboot_sha256;
    Write(report, text.replace(text.find(own), own.size(), Update().eboot_sha256));
    Detects(Defect::kAcceptOtherImage, [&] { return !Ready(port, Base()); });
}
void Hooks() {
    const TempFolder folder;
    const auto loads = [&](const std::string& eboot) {
        Write(folder.path() / "image.json", "{\"title_id\": \"CUSA19620\", \"app_ver\": \"01.00\", \"eboot_sha256\": \"" + eboot + "\"}");
        TsrGameBuild build{};
        return tsr_game_build(Utf8(folder.path()).c_str(), &build) != 0;
    };
    const std::string known = Find(SupportedBuilds(), kEurope100).eboot_sha256;
    Detects(Defect::kHooksForUnknown, [&] { return loads(known) && !loads(kReportedEboot); });
}

InstallHooks FailingPreparation() {
    InstallHooks hooks = Replacing();
    hooks.build_image = [](const fs::path&, const fs::path&) { return std::string("no boot image"); };
    return hooks;
}
void ReadyTooEarly() {
    Detects(Defect::kReadyBeforeChecks, [] {
        const Port port;
        const Pair pair(port, Reported(), OlderUpdate());
        return !Join(port, pair.base, pair.update, FailingPreparation()).ok() && !port.Installed(Update()) && !port.Installed(Base());
    });
}
void EarlierGameLost() {
    const Files old = Overlay(LabGame(Base()), OfficialUpdate());
    Detects(Defect::kDropEarlierFirst, [&] {
        const Port port;
        REQUIRE(Expect(Install(port, kFolder, port.Source("old", old)), Status::kInstalled));
        const Pair pair(port, Reported(), OlderUpdate());
        return !Join(port, pair.base, pair.update, FailingPreparation()).ok() && Holds(port, Update(), old);
    });
}
void OriginalWritten() {
    Detects(Defect::kWriteOriginal, [] {
        const Port port;
        const Pair pair(port, Reported(), OlderUpdate());
        const Snapshot before = Take(port.temp() / "player");
        return Join(port, pair.base, pair.update).ok() && Take(port.temp() / "player") == before;
    });
}

void VariantNamed() {
    Detects(Defect::kHideVariant, [] {
        const InstallResult result = Try(Reported());
        return Has(Joined(result.diagnostics), "Known variant: this eboot.bin was reported before for CUSA19620-1.00") &&
               Says(result, "other players have reported");
    });
}
InstallResult Denied() {
    const Port port;
    const Faults faults(FailOn("look at file", "SR128", std::errc::permission_denied));
    return Install(port, kPackage, PutNamed(port, fs::path("SR128") / "game.pkg", LabGame(Base())), kBase);
}
void PathTold() {
    const InstallResult result = Denied();
    REQUIRE(Has(result.detail, "SR128"));
    Detects(Defect::kTellPath, [&] {
        const auto report = ReportOfAttempt(result, kLogName);
        return report && !Has(report->text, "SR128");
    });
}
void EarlierReport() {
    const InstallResult first = Try(Reported()), second = Denied();
    Detects(Defect::kKeepEarlierReport, [&] {
        ReportOfAttempt(first, kLogName);
        const auto report = ReportOfAttempt(second, kLogName);
        return report && report->eboot_sha256.empty() && Has(report->text, "operation: look at file");
    });
}
void AccessErrorHidden() {
    Detects(Defect::kHideAccessError, [] {
        const InstallResult result = Denied();
        return result.status == Status::kReadFailed && Says(result, "No permission to read this file");
    });
}
void UnknownAsUnreadable() {
    Detects(Defect::kUnknownIsUnreadable, [] {
        const InstallResult result = Try(Reported());
        return result.status == Status::kUnsupportedBuild && Says(result, "Executable not recognized") && !Says(result, "could not be read");
    });
}

constexpr Scenario kScenarios[] = {
    {141, "an executable accepted by its size", BySize},
    {142, "an executable accepted by its TITLE_ID", ByTitle},
    {143, "an executable accepted by its version", ByVersion},
    {144, "an executable accepted by the archives' sizes", ByArchives},
    {145, "the reported executable accepted without proof", ByReport},
    {146, "a difference in the code ignored", OtherCode},
    {147, "a difference in the data ignored", OtherData},
    {148, "a difference in the relocations ignored", OtherRelocations},
    {149, "a difference in the imports ignored", OtherImports},
    {150, "an unproven module accepted", UnprovenModule},
    {151, "mixed files accepted", MixedModule},
    {152, "an incomplete package accepted", IncompletePackage},
    {153, "an update taken for the base game", UpdateAsBase},
    {154, "another game accepted", OtherGame},
    {155, "another region's update accepted", OtherRegion},
    {156, "a boot image of another executable accepted", OtherImage},
    {157, "features for an unidentified executable", Hooks},
    {158, "ready before the last check", ReadyTooEarly},
    {159, "the earlier installation lost in a failure", EarlierGameLost},
    {160, "the player's file written", OriginalWritten},
    {161, "the reported variant left out of the diagnosis", VariantNamed},
    {162, "the player's path told", PathTold},
    {163, "the report of an earlier attempt used again", EarlierReport},
    {164, "an access error shown as another kind of file", AccessErrorHidden},
    {165, "an unknown version shown as an unreadable file", UnknownAsUnreadable},
};

} // namespace

int main(int argc, char** argv) {
    defects::known_eboot = LabEboot(Base());
    defects::reported_sha256 = Sha256(Reported().at("eboot.bin"));
    return RunAnnounced<kScenarios>("bug reports 03, counterproofs", argc, argv);
}
