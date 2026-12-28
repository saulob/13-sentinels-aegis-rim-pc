// Every rule about identities, recovery, reading and diagnostics against the defect it is there for: it holds, it fails with
// the defect and it holds again without it. The defects are in bugreports04_defects/.
#include "bugreports04_lab.h"

#include "announced.h"

#include "bugreports04_defects/defects.h"
#include "install_report.h"

using namespace repair;
using defects::Defect;

namespace {

const GameBuild& AsiaBuild() { return Of(kAsia100); }

const Files& Old() {
    static const Files game = LabGame(Usa());
    return game;
}
const Files& New() {
    static const Files game = WithEboot(LabGame(Usa()), LabEboot(Usa(), kSameSizeComment));
    return game;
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

// The rules below look without checking, so that a defect fails the rule and not the program.
void Place(const Port& port, const GameBuild& build, const Files& files) {
    const Defect asked = std::exchange(defects::active, Defect::kNone);
    SetUp(port, build, files);
    defects::active = asked;
}
InstallResult Try(const Files& game) {
    const Port port;
    return Install(port, kPackage, Put(port, kPackage, "game", game), kBase);
}
InstallResult Replace(const Port& port, InstallHooks hooks = Replacing()) {
    return Install(port, kPackage, Put(port, kPackage, "game", New()), kBase, std::move(hooks));
}
bool Unpacks(const Files& game) {
    const Port port;
    bool unpacked = false;
    InstallHooks hooks;
    hooks.phase = [&](const char* phase) { unpacked |= Has(phase, "Unpacking"); };
    Install(port, kPackage, Put(port, kPackage, "game", game), kBase, hooks);
    return unpacked;
}

void ByName() {
    Detects(Defect::kNameTellsGame, [] {
        const Port port;
        return Install(port, kPackage, PutNamed(port, "CUSA10602.pkg", LabGame(AsiaBuild())), kBase).ok() && Ready(port, AsiaBuild());
    });
}
void UnknownVersion() {
    const Files game = Overlay(LabGame(AsiaBuild()), {{"sce_sys/param.sfo", AsiaSfo("01.00")}});
    Detects(Defect::kAcceptVersion, [&] { return Unpacks(LabGame(AsiaBuild())) && !Unpacks(game); });
}
void AppVerAsVersion() {
    Detects(Defect::kAppVerIsVersion, [] {
        return CheckPackageIdentity(AsiaSfo("01.01"), Known()).build == &AsiaBuild() &&
               CheckPackageIdentity(AsiaSfo("01.00"), Known()).state != GameFileState::kValid && Try(LabGame(AsiaBuild())).ok();
    });
}
void UnknownExecutableAccepted() {
    const Files game = WithEboot(LabGame(AsiaBuild()), LabEboot(AsiaBuild(), kCodeByte));
    Detects(Defect::kAcceptExecutable, [&] { return Try(game).status == Status::kUnsupportedBuild; });
}
void OtherModuleAccepted() {
    const Files game = Overlay(LabGame(AsiaBuild()), {{kLibc, Old().at(kLibc)}});
    Detects(Defect::kAcceptModule, [&] { return Try(game).status == Status::kMixedFiles; });
}

const Files kOthers{{"photos/cat.jpg", "a cat"}, {"notes.txt", "mine"}};

void UnknownFilesDeleted() {
    Detects(Defect::kDeleteUnknown, [] {
        const Port port;
        Place(port, Usa(), Old());
        WriteTree(port.Paths(Usa()).app0, kOthers);
        return Replace(port).ok() && ReadTree(KeptGame(port, Usa())) == kOthers;
    });
}
// The marker of an update's folder starts as a hard link to the one of the installed base game.
void WrittenThroughLink() {
    Detects(Defect::kWriteThroughLink, [] {
        const Port port;
        const GameBuild& update = Of("CUSA19610-1.01");
        Place(port, Usa(), Old());
        const Files before = ReadTree(port.Paths(Usa()).app0);
        return Install(port, kPackage, Put(port, kPackage, "update", LabUpdate(update)), kUpdate).ok() && ReadTree(port.Paths(Usa()).app0) == before;
    });
}
void LinkFollowed() {
    Detects(Defect::kFollowLink, [] {
        const Port port;
        Place(port, Usa(), Old());
        const fs::path outside = port.temp() / "outside";
        WriteTree(outside, kOthers);
        LinkFolder(outside, port.Paths(Usa()).app0 / "linked");
        return Replace(port).ok() && ReadTree(outside) == kOthers;
    });
}
void PublishedEarly() {
    Detects(Defect::kPublishEarly, [] {
        const Port port;
        Place(port, Usa(), Old());
        InstallHooks hooks = Replacing();
        hooks.build_image = [](const fs::path&, const fs::path&) { return std::string("no boot image"); };
        return Replace(port, hooks).status == Status::kPrepareFailed && Holds(port, Usa(), Old());
    });
}
void OldGameLost() {
    Detects(Defect::kLoseOldGame, [] {
        const Port port;
        Place(port, Usa(), Old());
        const Faults faults([](std::string_view operation, const fs::path& path) {
            const bool new_image = operation == "rename" && path.extension() == ".install-temp" && path.parent_path().filename() == "image";
            return new_image ? std::make_error_code(std::errc::io_error) : std::error_code();
        });
        return Replace(port).status == Status::kWriteFailed && Holds(port, Usa(), Old());
    });
}

InstallResult Failing(const Port& port, const char* operation, std::errc error = std::errc::io_error) {
    Place(port, Usa(), Old());
    const Faults faults(FailOn(operation, kArchive, error));
    return Replace(port);
}
void SidesSwapped() {
    Detects(Defect::kSwapSides, [] {
        const Port port;
        const InstallResult result = Failing(port, "write");
        return Says(result, "could not be written to the port's folder game/prepared/CUSA19610-1.00") && !result.access.failed();
    });
}

// The package loses its end while it is unpacked: `left` bytes of its last file's data stay.
bool SeesTheEnd(uint64_t left) {
    const Port port;
    const Crafted package(Old());
    const auto last = std::ranges::max_element(package.layout.first, {}, [](const auto& file) { return file.second; });
    const fs::path file = package.In(port);
    InstallHooks hooks;
    bool cut = false;
    hooks.progress = [&](uint64_t, uint64_t) {
        if (!std::exchange(cut, true)) {
            fs::resize_file(Long(file), package.At(last->first) + left);
        }
        return true;
    };
    const InstallResult result = Install(port, kPackage, file, kBase, hooks);
    return result.status == Status::kReadFailed && result.fault.kind == PackageFault::kUnexpectedEnd && result.fault.received == left && result.file == last->first;
}
void PartialRead() {
    Detects(Defect::kPartIsWhole, [] { return SeesTheEnd(kPfsBlock / 2); });
}
void UnexpectedEnd() {
    Detects(Defect::kEndIsWhole, [] { return SeesTheEnd(0); });
}
void ShortOffset() {
    const Crafted package(Old(), {.far_file = kArchive, .far_at = 4 * kGiB + 0x35000});
    Detects(Defect::kOffset32, [&] {
        const Port port;
        return Install(port, kPackage, package.In(port), kBase).ok() && Holds(port, Usa(), Old());
    });
}
void UnpackingIgnored() {
    Shape shape{.compressed = true};
    shape.blocks = [](std::vector<std::string>& stored, const InnerLayout& layout) { stored[layout.first.at(kArchive)] = "\x78\x01 this is not what zlib writes"; };
    const Crafted package(Old(), shape);
    Detects(Defect::kIgnoreUnpacking, [&] {
        const Port port;
        const InstallResult result = Install(port, kPackage, package.In(port), kBase);
        return result.status == Status::kReadFailed && result.fault.kind == PackageFault::kDecompression && !port.Installed(Usa());
    });
}
void FailureIgnored(Defect defect, const char* operation, std::errc error, Status status) {
    Detects(defect, [&] {
        const Port port;
        const InstallResult result = Failing(port, operation, error);
        return result.status == status && result.cause.operation == operation && Holds(port, Usa(), Old());
    });
}
void WriteIgnored() { FailureIgnored(Defect::kIgnoreWrite, "write", std::errc::io_error, Status::kWriteFailed); }
void FlushIgnored() { FailureIgnored(Defect::kIgnoreFlush, "flush", std::errc::io_error, Status::kWriteFailed); }
void NoSpaceIgnored() { FailureIgnored(Defect::kIgnoreNoSpace, "write", std::errc::no_space_on_device, Status::kNoSpace); }
void IncompleteAccepted() {
    Detects(Defect::kAcceptIncomplete, [] {
        const InstallResult result = Try(Without(Old(), kArchive));
        return result.status == Status::kIncomplete && result.file == kArchive;
    });
}
void NoAdvance() {
    Detects(Defect::kNoAdvance, [] {
        int calls = 0;
        size_t received = 0;
        char data[16];
        const auto stuck = [&](size_t, void*, size_t) {
            ++calls;
            return int64_t(0);
        };
        return !installfs::ReadAllWith(data, sizeof(data), stuck, received) && calls == 1 && received == 0;
    });
}

void CodeLost() {
    Detects(Defect::kLoseCode, [] {
        const Port port;
        const FailsAt fails(1, std::errc::no_such_device);
        const InstallResult result = Replace(port, fails.hooks);
        const std::string told = "error " + std::to_string(static_cast<int>(std::errc::no_such_device)) + ": ";
        return result.status == Status::kReadFailed && result.access.code == std::errc::no_such_device && Line(result, "system").starts_with(told);
    });
}
void FirstErrorReplaced() {
    Detects(Defect::kCleaningReplaces, [] {
        const Port port;
        Place(port, Usa(), Old());
        const Faults faults([](std::string_view operation, const fs::path& path) {
            if (operation == "write" && path.filename() == kArchive) {
                return std::make_error_code(std::errc::io_error);
            }
            const bool cleaning = operation == "remove" && Has(Utf8(path), ".install-temp") && Exists(path / kArchive);
            return cleaning ? std::make_error_code(std::errc::device_or_resource_busy) : std::error_code();
        });
        const InstallResult result = Replace(port);
        return result.cause.operation == "write" && Line(result, "temporary files").starts_with("some could not be removed");
    });
}
void PathTold() {
    const Port port;
    const InstallResult result = Failing(port, "write");
    const std::string own = Utf8(port.temp().filename());
    REQUIRE(Has(result.detail, own));
    Detects(Defect::kTellPath, [&] {
        const auto report = ReportOfAttempt(result, "13_sentinels_aegis_rim_012.log");
        return report && !Has(report->text, own) && Has(report->text, "The installation failed during: ");
    });
}
void PercentWrong() {
    InstallResult result;
    result.bytes_done = 1'270'000'000;
    result.bytes_total = 4'200'000'000;
    Detects(Defect::kWrongPercent, [&] { return PercentDone(result) == "30%"; });
}

void MarkerTrusted() {
    const Files others = Overlay(kOthers, {{kArchive, "a file of the player's with this name"}});
    Detects(Defect::kMarkerIsProof, [&] {
        const Port port;
        const fs::path app0 = port.Paths(Usa()).app0;
        WriteTree(app0, others);
        Write(app0 / kPreparedMarker, "{\"version\": \"1.00\", \"scope\": \"full\"}");
        return Replace(port).ok() && ReadTree(KeptGame(port, Usa())) == others;
    });
}
void CancelIgnored() {
    Detects(Defect::kPublishAfterCancel, [] {
        const Port port;
        Place(port, Usa(), Old());
        InstallHooks hooks = Replacing();
        hooks.progress = [](uint64_t, uint64_t) { return false; };
        return Replace(port, hooks).status == Status::kCancelled && Holds(port, Usa(), Old());
    });
}
void RegionsMixed() {
    Detects(Defect::kMixRegions, [] {
        const Port port;
        Place(port, Base(), LabGame(Base()));
        const fs::path update = Put(port, kPackage, "update", LabUpdate(Of("CUSA19610-1.01")));
        return Install(port, kPackage, update, kUpdate).status == Status::kUpdateForOtherTitle && Holds(port, Base(), LabGame(Base()));
    });
}
void SettingsChanged() {
    Detects(Defect::kChangeSettings, [] {
        const Port port;
        return !Install(port, kPackage, Put(port, kPackage, "game", Asia("01.00")), kBase).ok() && port.UserFilesIntact();
    });
}
void OldGameTouched() {
    Detects(Defect::kTouchOldGame, [] {
        const Port port;
        return !Failing(port, "write").ok() && Holds(port, Usa(), Old());
    });
}
void GenericDiagnostics() {
    Detects(Defect::kGenericDiagnostics, [] {
        const Port port;
        const FailsAt fails(30, std::errc::io_error);
        const InstallResult result = Replace(port, fails.hooks);
        for (const char* line : {"build", "where", "file", "operation", "system", "category", "position", "blocks", "progress", "temporary files",
                                 "rollback", "installation before this one"}) {
            if (Line(result, line).empty()) {
                return false;
            }
        }
        return result.stage == "Unpacking the game files...";
    });
}

constexpr Scenario kScenarios[] = {
    {136, "the game told by the file's name", ByName},
    {137, "an unknown VERSION accepted", UnknownVersion},
    {138, "APP_VER taken for VERSION", AppVerAsVersion},
    {139, "an unknown executable accepted", UnknownExecutableAccepted},
    {140, "another region's module accepted", OtherModuleAccepted},
    {141, "unknown files deleted", UnknownFilesDeleted},
    {142, "a file written through a hard link", WrittenThroughLink},
    {143, "a link followed", LinkFollowed},
    {144, "published before the last check", PublishedEarly},
    {145, "the old installation lost in the rollback", OldGameLost},
    {146, "source and destination confused", SidesSwapped},
    {147, "a partial read taken for a whole one", PartialRead},
    {148, "the end of the file taken for data", UnexpectedEnd},
    {149, "an offset cut to 32 bits", ShortOffset},
    {150, "a block that does not unpack ignored", UnpackingIgnored},
    {151, "an error in writing ignored", WriteIgnored},
    {152, "an error in closing ignored", FlushIgnored},
    {153, "a full drive ignored", NoSpaceIgnored},
    {154, "an incomplete game accepted", IncompleteAccepted},
    {155, "a read that does not advance repeated", NoAdvance},
    {156, "the system's code lost", CodeLost},
    {157, "the first error replaced by the cleaning's", FirstErrorReplaced},
    {158, "a path of this computer told", PathTold},
    {159, "a wrong percentage", PercentWrong},
    {160, "a false marker trusted", MarkerTrusted},
    {161, "published after cancelling", CancelIgnored},
    {162, "an update of another region laid over", RegionsMixed},
    {163, "the settings changed by a refusal", SettingsChanged},
    {164, "the old installation changed by a failure", OldGameTouched},
    {165, "the diagnostics of 0.1.0", GenericDiagnostics},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, counterproofs", argc, argv); }
