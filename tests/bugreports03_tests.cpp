// Reports 13S-842S39, 13S-4XLDFM, 13S-KP8KE5, 13S-GLSNW7 and 13S-PWJZ7P: a European base game whose executable is not
// known, on made-up games in temporary folders. The pages are drawn without a window and nothing connects to the service.
#include "bugreports03_lab.h"

#include "announced.h"

#include <atomic>

#include <memory>
#include <set>
#include <thread>

#ifdef _WIN32
#include <winioctl.h>
#else
#include <sys/stat.h>
#endif

#include "build_survey.h"
#include "game_install_ui.h"
#include "headless_ui.h"
#include "incident_page.h"
#include "install_lock.h"
#include "install_report.h"
#include "log_scrubber.h"
#include "package_browser.h"
#include "tsr_launcher.h"
#include "tsr_resolution.h"

using namespace europe;

namespace {

constexpr char kRunningLog[] = "13_sentinels_aegis_rim_012.log";
constexpr char kSteamDeckName[] = "CUSA19620_13 Sentinels Aegis Rim.pkg";

std::string Line(const InstallResult& result, std::string_view part) {
    for (const std::string& line : result.diagnostics) {
        if (Has(line, part)) {
            return line;
        }
    }
    return {};
}

// ---------------------------------------------------------------- the reports ---

// Launcher 0.1.0 looked for the SHA-256 of the whole file and for nothing else.
bool AcceptedBy010(std::string_view sha256) {
    return std::ranges::any_of(Known(), [&](const GameBuild& build) { return IsBuildExecutable(build, sha256); });
}

void Reproduce010() {
    const auto real = SupportedBuilds();
    CHECK(std::ranges::none_of(real, [](const GameBuild& build) { return IsBuildExecutable(build, kReportedEboot); }));
    CHECK(IsBuildExecutable(Find(real, kEurope100), "e4df1d07de8afac5f55c91ea5f54f86f8b3c9999ca7e2ac3d602d04ea11490e1"));
    const std::string repacked = LabEboot(Base(), kSameSizeComment);
    CHECK(!AcceptedBy010(Sha256(repacked)) && Identified(repacked).accepted());
    CHECK(!AcceptedBy010(Sha256(LabEboot(Base(), kCodeByte))) && !Identified(LabEboot(Base(), kCodeByte)).accepted());
}

void CheckReportedRefusal(const InstallResult& result) {
    const Files game = Reported();
    CHECK(result.file == "eboot.bin" && Says(result, "Executable not recognized"));
    CHECK(result.diagnosed.title_id == "CUSA19620" && result.diagnosed.app_ver == "01.00" && result.diagnosed.sfo_version == "01.01");
    CHECK(result.diagnosed.eboot_sha256 == Sha256(game.at("eboot.bin")));
    CHECK(Has(Line(result, "CONTENT_ID: "), "EP0177-CUSA19620_00-13SENTINELSEFIGS") && Has(Line(result, "CATEGORY: "), "gd"));
    CHECK(Has(Line(result, "identity check: "), "matches a supported build"));
    CHECK(result.completing_update == &Update() && result.needs_modules);
}

void Report(const fs::path& name, int attempts) {
    const Port port;
    const fs::path package = PutNamed(port, name, Reported());
    for (int i = 0; i < attempts; ++i) {
        const InstallResult result = Refuse(port, kPackage, package, kBase, Status::kUnsupportedBuild);
        CheckReportedRefusal(result);
        CHECK(Has(result.recognition, Utf8(name)));
    }
    CHECK(!port.Installed(Base()) && !port.Installed(Update()));
}

Files OtherGame() {
    return Overlay(LabGame(Base()), {{"sce_sys/param.sfo", Sfo({{"APP_VER", "01.00"},
                                                                {"CATEGORY", "gd"},
                                                                {"CONTENT_ID", "EP0177-CUSA10454_00-DRAGONSCROWNPRO0"},
                                                                {"TITLE", "Dragon's Crown Pro"},
                                                                {"TITLE_ID", "CUSA10454"},
                                                                {"VERSION", "01.00"}})}});
}

void Report842S39() { Report(kSteamDeckName, 1); }
void Report4XLDFM() {
    Report(kSteamDeckName, 3);
    CHECK(!Has(Joined(RefuseGame(OtherGame(), Status::kWrongGame).diagnostics), "CUSA19620"));
}
void ReportKP8KE5() { Report("13 Sentinels.PKG", 2); }
void ReportGLSNW7() { Report("01EP0177-CUSA19620_00-13SENTINELSEFIGS-A0100-V0101.pkg", 1); }
void ReportPWJZ7P() {
    Report("base.pkg", 3);
    RefuseGame(OfficialUpdate(), Status::kExpectedBasePackage);
}

void SamePackageOtherNames() {
    const Port port;
    std::set<std::string> found;
    for (const char* name : {"a.pkg", "CUSA18093 Asia.pkg", "update 1.01.pkg", "game (1) [copy].pkg"}) {
        found.insert(Joined(Refuse(port, kPackage, PutNamed(port, name, Reported()), kBase, Status::kUnsupportedBuild).diagnostics));
    }
    CHECK(found.size() == 1);
}
void UppercaseExtension() {
    const Port port;
    CHECK(Expect(Install(port, kPackage, PutNamed(port, "GAME.PKG", LabGame(Base())), kBase), Status::kInstalled));
    CHECK(Holds(port, Base(), LabGame(Base())));
}
void RepeatedAttempts() {
    const Port port;
    const fs::path package = PutNamed(port, "game.pkg", Reported());
    const InstallResult first = Refuse(port, kPackage, package, kBase, Status::kUnsupportedBuild);
    for (int i = 0; i < 4; ++i) {
        const InstallResult again = Refuse(port, kPackage, package, kBase, Status::kUnsupportedBuild);
        CHECK(again.diagnostics == first.diagnostics && again.detail == first.detail);
    }
}
void NothingLeftBehind() {
    for (const InstallSource from : kSources) {
        const Port port;
        Refuse(port, from, Put(port, from, "game", Reported()), kBase, from == kPackage ? Status::kUnsupportedBuild : Status::kUnknownExecutable);
        CHECK(port.GameFiles().empty() && !LastPreparedBuild(port.roots(), Known()));
    }
}

// ----------------------------------------------------------------- the identity ---

void Accepted(const std::string& eboot, const GameBuild& build, FileKind kind) {
    const FileIdentity found = Identified(eboot, build);
    CHECK(found.kind == kind && found.build == &build && found.accepted());
    const Port port;
    const Files game = WithEboot(LabGame(build), eboot);
    CHECK(Expect(Install(port, kFolder, port.Source("game", game)), Status::kInstalled));
    CHECK(Holds(port, build, game));
}
void Unknown(const std::string& eboot, FileKind kind = FileKind::kUnknown) {
    CHECK(Identified(eboot).kind == kind && !Identified(eboot).accepted());
    const bool damaged = kind == FileKind::kIncomplete || kind == FileKind::kCorrupted;
    RefuseGame(WithEboot(LabGame(Base()), eboot), damaged ? Status::kReadFailed : Status::kUnsupportedBuild);
}
void UnknownChange(std::string_view change) { Unknown(LabEboot(Base(), change)); }

void OfficialEurope100() { Accepted(LabEboot(Base()), Base(), FileKind::kOfficial); }
void OfficialEurope101() { Accepted(LabEboot(Update()), Update(), FileKind::kOfficial); }
void AlternateEurope101() { Accepted(LabEboot(Update(), 1), Update(), FileKind::kKnownVariant); }
void ReportedExecutable() {
    const ReportedVariant* variant = ReportedVariantOf(Find(SupportedBuilds(), kEurope100), kReportedEboot);
    CHECK(variant && variant->modules.size() == std::size(kBundledModules));
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(!IsBuildExecutable(build, kReportedEboot) && !IsBuildCanonical(build, kReportedEboot));
        CHECK(BuildKey(build) == kEurope100 || !ReportedVariantOf(build, kReportedEboot));
        CHECK(!ReportedVariantOf(build, build.eboot_sha256));
    }
    CHECK(variant && std::string_view(variant->modules[0]) != Find(SupportedBuilds(), kEurope100).modules[0]);
}
void SameSizeOtherCode() {
    const std::string other = LabEboot(Base(), kCodeByte);
    CHECK(other.size() == LabEboot(Base()).size());
    Unknown(other);
}
void SameTitleOtherExecutable() { Unknown(Pack(MakeSpec("somebody's own program", kSdk, false)).file); }
void SameMetadataOtherExecutable() {
    const Files game = LabGame(Base()), other = UnknownExecutable();
    CHECK(game.at("sce_sys/param.sfo") == other.at("sce_sys/param.sfo"));
    CHECK(CheckPackageIdentity(other.at("sce_sys/param.sfo"), Known()).build == &Base());
    UnknownChange(kDataByte);
}
void OtherBuildsExecutable(std::string_view key) {
    const std::string eboot = LabEboot(Of(key));
    CHECK(Identified(eboot).kind == FileKind::kOtherBuild);
    CHECK(!RefuseGame(WithEboot(LabGame(Base()), eboot), Status::kMixedFiles).mixed.empty());
}
void OtherRegionsExecutable() { OtherBuildsExecutable("CUSA10602-1.00"); }
void OtherVersionsExecutable() { OtherBuildsExecutable(kEurope101); }
void CutExecutable() {
    const std::string whole = LabEboot(Base());
    Unknown(whole.substr(0, whole.size() / 2), FileKind::kIncomplete);
}
void EquivalentExecutable() {
    for (const Change& change : kPackagingChanges) {
        const About about(change.what);
        const std::string eboot = Changed(EbootSpec(Base()), change);
        CHECK(Sha256(eboot) != Base().eboot_sha256 && Canonical(eboot) == Base().eboot_canonical_sha256);
        Accepted(eboot, Base(), FileKind::kEquivalent);
    }
}
void OnlyUnloadedBytes() {
    const Packed packed = Pack(EbootSpec(Base()));
    REQUIRE(!packed.unused.empty());
    for (const auto& [from, to] : packed.unused) {
        std::string eboot = packed.file;
        eboot[from] = static_cast<char>(eboot[from] ^ 1);
        CHECK(Identified(eboot).kind == FileKind::kEquivalent);
    }
}
void OtherCode() { UnknownChange(kCodeByte); }
void OtherData() { UnknownChange(kDataByte); }
void OtherEntry() { UnknownChange("the entry point"); }
void OtherImports() {
    Spec spec = EbootSpec(Base());
    PartOf(spec, kDynamic).bytes[8] ^= 1;
    Unknown(Pack(spec).file);
}
void OtherRelocations() { UnknownChange("a relocation"); }
void OtherRights() { UnknownChange("the rights of the code"); }
void InvalidStructure() {
    std::string eboot = LabEboot(Base());
    SetValue(eboot, EntryOf(eboot, 0) + 8, uint64_t(1) << 60);
    CHECK(!Identified(eboot).accepted() && Identified(eboot).kind != FileKind::kUnknown);
    CHECK(Identified("not an executable" + std::string(500, 'x')).kind == FileKind::kUnsupportedFormat);
    RefuseGame(WithEboot(LabGame(Base()), eboot), Status::kReadFailed);
}
void UnknownStaysUnknown() {
    const std::string eboot = LabEboot(Base(), kCodeByte);
    for (int i = 0; i < 3; ++i) {
        Unknown(eboot);
    }
    CHECK(!ReportedVariantOf(Base(), Sha256(eboot)));
}

// ------------------------------------------------------------------ the modules ---

void KnownModule(size_t module) {
    const FileIdentity found = IdentifiedModule(LabGame(Base()).at(ModuleFile(module)), module);
    CHECK(found.kind == FileKind::kOfficial && found.exact);
}
void KnownLibc() { KnownModule(0); }
void KnownFios2() { KnownModule(1); }
void KnownNpToolkit2() { KnownModule(2); }

void UnknownLibcOfTheSameSize() {
    const Files game = Overlay(LabGame(Base()), {{kLibc, Reported().at(kLibc)}});
    CHECK(game.at(kLibc).size() == LabGame(Base()).at(kLibc).size() && IdentifiedModule(game.at(kLibc), 0).kind == FileKind::kUnknown);
    const Port port;
    CHECK(Expect(Install(port, kFolder, port.Source("game", game), kBase), Status::kInstalled));
    CHECK(Has(CheckGameTree(port.Paths(Base()).app0, Known()).detail, "libc.prx is not the known one of"));
}
void CutLibc() {
    const std::string cut = LabGame(Base()).at(kLibc).substr(0, 300);
    CHECK(RefuseGame(Overlay(LabGame(Base()), {{kLibc, cut}}), Status::kReadFailed, kBase, kFolder).file == kLibc);
    CHECK(RefusePair(Overlay(Reported(), {{kLibc, cut}}), OfficialUpdate(), Status::kReadFailed).file == kLibc);
}
Files WithLibcOf(const Files& game, std::string_view build) { return Overlay(game, {{kLibc, LabGame(Of(build)).at(kLibc)}}); }
void OtherRegionsLibc() {
    CHECK(RefuseGame(WithLibcOf(LabGame(Base()), "CUSA10602-1.00"), Status::kMixedFiles, kBase, kFolder).file == kLibc);
    const InstallResult result = RefusePair(WithLibcOf(Reported(), "CUSA10602-1.00"), OfficialUpdate(), Status::kMixedFiles);
    CHECK(result.file == kLibc && Has(result.mixed, "Japan"));
}
void IncompatibleLibc() {
    const InstallResult result = RefusePair(Reported(), OfficialUpdate(), Status::kUnprovenModule);
    CHECK(result.file == kLibc && Has(result.detail, Sha256(Reported().at(kLibc))));
}
void MissingModules() {
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        CHECK(RefuseGame(Without(LabGame(Base()), ModuleFile(i)), Status::kIncomplete, kBase, kFolder).file == ModuleFile(i));
        CHECK(RefusePair(Without(UnknownExecutable(), ModuleFile(i)), OfficialUpdate(), Status::kIncomplete).file == ModuleFile(i));
    }
}
void MixedModules() {
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        const Files mixed = {{ModuleFile(i), LabGame(Of("CUSA19610-1.02")).at(ModuleFile(i))}};
        CHECK(RefuseGame(Overlay(LabGame(Base()), mixed), Status::kMixedFiles, kBase, kFolder).file == ModuleFile(i));
        CHECK(RefusePair(Overlay(UnknownExecutable(), mixed), OfficialUpdate(), Status::kMixedFiles).file == ModuleFile(i));
    }
}
void InheritedModules() {
    InstallsPair(UnknownExecutable(), OfficialUpdate());
    CHECK(!OfficialUpdate().contains(kLibc));
}
void UpdateWithoutModules() {
    const Port port;
    const GameCheck check = CheckUpdateTree(port.Source("update", OfficialUpdate()), Known());
    CHECK(check.state == GameFileState::kValid && check.build == &Update());
}
void FinishedModules() {
    const Port port;
    for (const Files& patch : {OfficialUpdate(), OlderUpdate()}) {
        const GameCheck check = CheckGameTree(port.Source("game", Overlay(LabGame(Base()), patch)), Known());
        CHECK(check.state == GameFileState::kValid && check.build == &Update());
    }
    for (size_t i = 0; i < std::size(kBundledModules); ++i) {
        CHECK(Sha256(OlderModules().at(ModuleFile(i))) == Update().alternate_modules[i]);
        CHECK(!IdentifiedModule(OlderModules().at(ModuleFile(i)), i, Update()).accepted());
    }
    // They belong to that executable alone.
    CHECK(RefusePair(UnknownExecutable(), Overlay(OfficialUpdate(), OlderModules()), Status::kUnprovenModule).file == kLibc);
}
void DivergentModuleDiagnosed() {
    const InstallResult result = RefuseGame(Reported(), Status::kUnsupportedBuild);
    const std::string text = Joined(result.diagnostics), libc = Reported().at(kLibc);
    CHECK(Has(text, "sce_module/libc.prx: " + std::to_string(libc.size()) + " bytes, SHA-256 " + Sha256(libc)));
    CHECK(Has(text, Canonical(libc)) && Has(text, "matches no supported build"));
}
void PolicyKept() {
    for (const auto& [name, contents] : LabModules(Base())) {
        const size_t module = name == ModuleFile(0) ? 0 : name == ModuleFile(1) ? 1 : 2;
        const Files game = Overlay(LabGame(Base()), {{name, Changed(MakeSpec(RealBuild(Base()).modules[module], kSdk, true), kSameSizeComment)}});
        CHECK(IdentifiedModule(game.at(name), module).kind == FileKind::kEquivalent);
        const Port port;
        CHECK(Expect(Install(port, kFolder, port.Source("game", game), kBase), Status::kInstalled));
        InstallsPair(WithEboot(game, LabEboot(Base(), kCodeByte)), OfficialUpdate());
    }
}
void SamePolicyEverywhere() {
    const std::string eboots[] = {LabEboot(Base()), LabEboot(Base(), kSameSizeComment), LabEboot(Base(), kCodeByte), LabEboot(Base(), kDataByte)};
    for (const std::string& eboot : eboots) {
        const Files game = WithEboot(LabGame(Base()), eboot);
        const bool accepted = Identified(eboot).accepted();
        const Port port;
        const fs::path folder = port.Source("game", game);
        CHECK((CheckGameTree(folder, Known()).state == GameFileState::kValid) == accepted);
        for (const InstallSource from : kSources) {
            CHECK(Install(port, from, Put(port, from, "game", game), kBase, Replacing()).ok() == accepted);
        }
        CHECK(Ready(port, Base()) == accepted);
        if (accepted) {
            const std::string report = Read(port.Paths(Base()).image_dir / "image.json");
            CHECK(JsonString(report, "eboot_sha256") == Sha256(eboot));
            CHECK(JsonString(report, "eboot_canonical_sha256") == Base().eboot_canonical_sha256);
        }
    }
}

// ----------------------------------------------------------- packages and folders ---

void InstallsBase(InstallSource from) {
    const Port port;
    CHECK(Expect(Install(port, from, Put(port, from, "game", LabGame(Base())), kBase), Status::kInstalled));
    CHECK(Holds(port, Base(), LabGame(Base())) && port.Clean());
}
void InstallsUpdate(InstallSource from) {
    const Port port;
    REQUIRE(Expect(Install(port, kFolder, port.Source("base", LabGame(Base())), kBase), Status::kInstalled));
    CHECK(Expect(Install(port, from, Put(port, from, "update", OfficialUpdate()), kUpdate), Status::kInstalled));
    CHECK(Holds(port, Update(), Overlay(LabGame(Base()), OfficialUpdate())) && Holds(port, Base(), LabGame(Base())));
}
void BasePackage() { InstallsBase(kPackage); }
void BaseFolder() { InstallsBase(kFolder); }
void UpdatePackage() { InstallsUpdate(kPackage); }
void UpdateFolder() { InstallsUpdate(kFolder); }
void UpdatedFolder() {
    const Port port;
    const Files game = Overlay(Reported(), OlderUpdate());
    CHECK(Expect(Install(port, kFolder, port.Source("game", game), kBase), Status::kInstalled));
    CHECK(Holds(port, Update(), game) && !port.Installed(Base()));
}
void BaseInUpdate() {
    for (const InstallSource from : kSources) {
        CHECK(Says(RefuseGame(LabGame(Base()), Status::kExpectedUpdatePackage, kUpdate, from), "Use Install game"));
    }
}
void UpdateInGame() {
    for (const InstallSource from : kSources) {
        CHECK(Says(RefuseGame(OfficialUpdate(), Status::kExpectedBasePackage, kBase, from), "Use Install update"));
    }
}
void UpdateWithoutBase() {
    for (const InstallSource from : kSources) {
        CHECK(Says(RefuseGame(OfficialUpdate(), Status::kUpdateNeedsBase, kUpdate, from), "Base game required"));
    }
}
void OtherRegionsUpdate() {
    const Port port;
    REQUIRE(Expect(Install(port, kFolder, port.Source("base", LabGame(Base())), kBase), Status::kInstalled));
    const fs::path update = Put(port, kPackage, "american", LabUpdate(Of("CUSA19610-1.01")));
    CHECK(Says(Refuse(port, kPackage, update, kUpdate, Status::kUpdateForOtherTitle), "but the installed game is CUSA19620"));
}
void WrongGame() {
    for (const InstallSource from : kSources) {
        const InstallResult result = RefuseGame(OtherGame(), Status::kWrongGame, kBase, from);
        CHECK(Says(result, "This is not 13 Sentinels: Aegis Rim") && result.diagnostics.empty() && !result.completing_update);
    }
}

// A file of `size` bytes that takes no space for what was not written.
bool MakeSparse(const fs::path& file, uint64_t size, const std::vector<std::pair<uint64_t, std::string>>& parts) {
    Write(file, "");
#ifdef _WIN32
    const HANDLE handle = CreateFileW(Long(file).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    DWORD returned = 0;
    const bool sparse = handle != INVALID_HANDLE_VALUE && DeviceIoControl(handle, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
    if (!sparse) {
        return false;
    }
#endif
    std::error_code ec;
    fs::resize_file(Long(file), size, ec);
    std::fstream out(Long(file), std::ios::binary | std::ios::in | std::ios::out);
    for (const auto& [offset, bytes] : parts) {
        out.seekp(static_cast<std::streamoff>(offset));
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    return !ec && bool(out.flush());
}

void IncompletePackage() {
    constexpr uint64_t kPresent = 396591104, kWhole = 550830080;
    std::string header = FakePackage(OlderUpdate()).substr(0, 0x4000);
    PutBe(header, 0x430, kWhole);
    const Port port;
    const fs::path package = port.temp() / "player" / "update.pkg";
    REQUIRE(MakeSparse(package, kPresent, {{0, header}}));
    for (const PackageKind kind : {kBase, kUpdate}) {
        const InstallResult result = Install(port, kPackage, package, kind);
        CHECK(Expect(result, Status::kIncomplete));
        CHECK(result.bytes_present == kPresent && result.bytes_expected == kWhole);
        CHECK(Says(result, "The package is incomplete") && !Says(result, "ownload"));
        CHECK(port.GameFiles().empty() && port.Clean());
    }
    const InstallResult joint = Join(port, {kPackage, Put(port, kPackage, "base", Reported())}, {kPackage, package});
    CHECK(Expect(joint, Status::kIncomplete) && port.GameFiles().empty());
}
void EmptyFile() {
    const Port port;
    const fs::path package = port.temp() / "player" / "game.pkg";
    Write(package, "");
    CHECK(Says(Refuse(port, kPackage, package, kBase, Status::kNotPackage), "Not a PS4 package"));
}
void UnreadableFile() {
    const Port port;
    const fs::path package = PutNamed(port, "game.pkg", LabGame(Base()));
    const Faults faults(FailOn("open file", "game.pkg", std::errc::permission_denied));
    const InstallResult result = Refuse(port, kPackage, package, kBase, Status::kReadFailed);
    CHECK(result.access.problem() == installfs::FsProblem::kAccessDenied && Says(result, "No permission to read this file"));
}
void WrongExtension() {
    const Port port;
    CHECK(Expect(Install(port, kPackage, PutNamed(port, "game.bin", LabGame(Base())), kBase), Status::kInstalled));
    const fs::path archive = port.temp() / "player" / "archive.pkg";
    Write(archive, "PK\3\4" + std::string(9000, 'z'));
    Refuse(port, kPackage, archive, kBase, Status::kNotPackage, Replacing());
}
void NamesDoNotMatter() {
    const Port port;
    CHECK(Refuse(port, kPackage, PutNamed(port, "CUSA10602 Japan 1.04.pkg", Reported()), kBase, Status::kUnsupportedBuild).diagnosed.title_id ==
          "CUSA19620");
    CHECK(Refuse(port, kFolder, port.Source("CUSA10602-1.04", Reported()), kBase, Status::kUnknownExecutable).diagnosed.title_id == "CUSA19620");
}

// --------------------------------------------------- the base game with its update ---

void KnownBaseKnownUpdate() { InstallsPair(LabGame(Base()), OfficialUpdate()); }
void EquivalentBase() { InstallsPair(WithEboot(LabGame(Base()), LabEboot(Base(), kSameSizeComment)), OfficialUpdate()); }
void UnknownBaseReplaced() {
    InstallsPair(UnknownExecutable(), OfficialUpdate());
    InstallsPair(Reported(), OlderUpdate());
    for (const auto& [base_from, update_from] : {std::pair(kFolder, kPackage), std::pair(kPackage, kFolder), std::pair(kFolder, kFolder)}) {
        const Port port;
        const Pair pair(port, Reported(), OlderUpdate(), base_from, update_from);
        CHECK(Expect(Join(port, pair.base, pair.update), Status::kInstalled));
        CHECK(Holds(port, Update(), Overlay(Reported(), OlderUpdate())) && !port.Installed(Base()));
    }
    // The unknown executable is gone before the boot image is made.
    const Port port;
    const Pair pair(port, Reported(), OlderUpdate());
    InstallHooks hooks;
    int built = 0;
    hooks.build_image = [&](const fs::path& app0, const fs::path& image) {
        ++built;
        CHECK(Sha256(Read(app0 / "eboot.bin")) == Update().alternate_eboots[0]);
        return BuildBootImage(app0, image);
    };
    CHECK(Expect(Join(port, pair.base, pair.update, hooks), Status::kInstalled) && built == 1);
}
void UnknownExecutableKept() {
    const Port port;
    const Files game = Overlay(Overlay(Reported(), OlderUpdate()), {{"eboot.bin", Reported().at("eboot.bin")}});
    const InstallResult result = Refuse(port, kFolder, port.Source("game", game), kBase, Status::kUnknownExecutable);
    CHECK(!result.completing_update);
    RefusePair(Reported(), WithEboot(OlderUpdate(), LabEboot(Update(), kCodeByte)), Status::kUnsupportedBuild);
}
void UpdateWithoutExecutable() {
    CHECK(RefusePair(UnknownExecutable(), Without(OfficialUpdate(), "eboot.bin"), Status::kIncomplete).file == "eboot.bin");
}
void IncompatibleInherited() {
    const InstallResult result = RefusePair(Reported(), OfficialUpdate(), Status::kUnprovenModule);
    CHECK(Says(result, "would stay from the base game") && Has(Joined(result.diagnostics), Canonical(Reported().at(kLibc))));
}
void IncompleteUpdate() {
    CHECK(RefusePair(UnknownExecutable(), Without(OfficialUpdate(), "ROBO_PATCH_US.CPK"), Status::kIncomplete).file == "ROBO_PATCH_US.CPK");
}
void RegionMismatch() {
    const InstallResult result = RefusePair(UnknownExecutable(), LabUpdate(Of("CUSA19610-1.01")), Status::kUpdateForOtherTitle);
    CHECK(Says(result, "This update is for CUSA19610, not for the selected base game"));
}
void WrongCategory() {
    CHECK(Says(RefusePair(UnknownExecutable(), UnknownExecutable(), Status::kExpectedUpdatePackage), "needs an update"));
    RefusePair(OfficialUpdate(), OfficialUpdate(), Status::kExpectedBasePackage);
}
void VersionMismatch() {
    const Files patch = Overlay(OfficialUpdate(), {{"sce_sys/param.sfo", Sfo({{"APP_VER", "01.07"},
                                                                              {"CATEGORY", "gp"},
                                                                              {"CONTENT_ID", Update().content_id},
                                                                              {"TITLE", kGameTitle},
                                                                              {"TITLE_ID", "CUSA19620"},
                                                                              {"VERSION", "01.00"}})}});
    RefusePair(UnknownExecutable(), patch, Status::kUnsupportedBuild);
}
void MissingBaseFiles() {
    CHECK(RefusePair(Without(UnknownExecutable(), "ROBO_GE.CPK"), OfficialUpdate(), Status::kUnprovenBase).file == "ROBO_GE.CPK");
    Files other = UnknownExecutable();
    other.at("ROBO_US.CPK") += "more";
    CHECK(RefusePair(other, OfficialUpdate(), Status::kUnprovenBase).file == "ROBO_US.CPK");
    CHECK(!RefuseGame(other, Status::kUnsupportedBuild).completing_update);
    Files damaged = UnknownExecutable();
    std::fill(damaged.at("ROBO_IT.CPK").begin(), damaged.at("ROBO_IT.CPK").end(), 'x');
    CHECK(RefusePair(damaged, OfficialUpdate(), Status::kReadFailed).file == "ROBO_IT.CPK");
    CHECK(RefusePair(Without(UnknownExecutable(), "sce_discmap.plt"), OfficialUpdate(), Status::kIncomplete).file == "sce_discmap.plt");
}

struct Joined101 {
    Joined101() : pair(port, Reported(), OlderUpdate()) { REQUIRE(Expect(Join(port, pair.base, pair.update), Status::kInstalled)); }
    Port port;
    Pair pair;
};
void FinalBootImage() {
    const Joined101 done;
    const Port plain;
    REQUIRE(Expect(Install(plain, kFolder, plain.Source("game", Overlay(LabGame(Base()), OlderUpdate()))), Status::kInstalled));
    CHECK(Read(done.port.Paths(Update()).image_dir / "boot.bin") == Read(plain.Paths(Update()).image_dir / "boot.bin"));
}
void ImageReport() {
    const Joined101 done;
    const fs::path report = done.port.Paths(Update()).image_dir / "image.json";
    std::string text = Read(report);
    CHECK(JsonString(text, "eboot_sha256") == Update().alternate_eboots[0] && JsonString(text, "title_id") == "CUSA19620");
    const std::string own = Update().alternate_eboots[0];
    text.replace(text.find(own), own.size(), Sha256(Reported().at("eboot.bin")));
    Write(report, text);
    CHECK(!Ready(done.port, Update()));
}
void HookRequirements() {
    const Joined101 done;
    TsrGameBuild loader{};
    CHECK(!tsr_game_build(Utf8(done.port.Paths(Update()).image_dir).c_str(), &loader)); // no real build has the made-up code
    const TempFolder folder;
    const auto image_of = [&](const std::string& eboot) {
        Write(folder.path() / "image.json", "{\"title_id\": \"CUSA19620\", \"app_ver\": \"01.00\", \"eboot_sha256\": \"" + eboot + "\"}");
        loader = {};
        return tsr_game_build(Utf8(folder.path()).c_str(), &loader) != 0;
    };
    CHECK(!image_of(kReportedEboot) && !loader.resolution_sites);
    CHECK(image_of(Find(SupportedBuilds(), kEurope100).eboot_sha256) && loader.resolution_site_count > 0);
    const std::string code = Read(done.port.Paths(Update()).image_dir / "boot.bin");
    char error[160] = "";
    CHECK(tsr_check_resolution(reinterpret_cast<const unsigned char*>(code.data()), code.size(), Update().resolution_sites.data(),
                               Update().resolution_sites.size(), error, sizeof(error)) != 1);
}
void Transaction() {
    const Port port;
    const Files old = Overlay(Overlay(LabGame(Base()), OfficialUpdate()), {{"sce_sys/icon0.png", "the old installation"}});
    REQUIRE(Expect(Install(port, kFolder, port.Source("old", old)), Status::kInstalled));
    const Pair pair(port, Reported(), OlderUpdate());
    InstallHooks hooks = Replacing();
    hooks.build_image = [&](const fs::path& app0, const fs::path& image) {
        CHECK(Holds(port, Update(), old) && !port.Installed(Base()));
        return BuildBootImage(app0, image);
    };
    CHECK(Expect(Join(port, pair.base, pair.update, hooks), Status::kInstalled));
    CHECK(Holds(port, Update(), Overlay(Reported(), OlderUpdate())) && port.Clean());
}

// The joint installation over an earlier one that has to survive its failure.
struct Earlier {
    Earlier() : pair(port, Reported(), OlderUpdate(), kFolder, kFolder) {
        REQUIRE(Expect(Install(port, kFolder, port.Source("old", old)), Status::kInstalled));
    }
    ~Earlier() { CHECK(Holds(port, Update(), old)); }
    InstallResult Fail(Status status, InstallHooks hooks = {}) {
        hooks.replace_active = true;
        return RefuseJoin(port, pair.base, pair.update, status, std::move(hooks));
    }
    const Files old = Overlay(Overlay(LabGame(Base()), OfficialUpdate()), {{"sce_sys/icon0.png", "the old installation"}});
    Port port;
    Pair pair;
};
void StagingFails() {
    Earlier earlier;
    {
        const Faults faults(FailOn("write", "ROBO_SP.CPK", std::errc::no_space_on_device));
        earlier.Fail(Status::kNoSpace);
    }
    {
        const Faults faults(FailOn("read", "eboot.bin", std::errc::io_error, 1));
        CHECK(earlier.Fail(Status::kReadFailed).access.failed());
    }
    const Faults faults([failed = false](std::string_view operation, const fs::path& path) mutable {
        const bool now = !failed && operation == "remove" && path.filename() == "eboot.bin";
        failed |= now;
        return now ? std::make_error_code(std::errc::io_error) : std::error_code(); // once: the clean-up removes files too
    });
    earlier.Fail(Status::kWriteFailed);
}
void PreparationFails() {
    Earlier earlier;
    InstallHooks hooks;
    hooks.build_image = [](const fs::path&, const fs::path&) { return std::string("no boot image"); };
    earlier.Fail(Status::kPrepareFailed, hooks);
    hooks.build_image = [](const fs::path& app0, const fs::path& image) {
        const std::string error = BuildBootImage(app0, image);
        std::string report = Read(image / "image.json");
        const std::string own = Update().alternate_eboots[0];
        Write(image / "image.json", report.replace(report.find(own), own.size(), Base().eboot_sha256));
        return error;
    };
    earlier.Fail(Status::kPrepareFailed, hooks);
}
void Cancelled() {
    Earlier earlier;
    for (const char* stage : {"Copying the base game...", "Copying the update...", "Verifying game files..."}) {
        const About about(stage);
        bool there = false, asked = false;
        InstallHooks hooks;
        hooks.phase = [&](const char* phase) { there = std::string_view(phase) == stage; };
        hooks.progress = [&](uint64_t, uint64_t) {
            asked |= there;
            return !there;
        };
        earlier.Fail(Status::kCancelled, hooks);
        CHECK(asked);
    }
}
void Recovery() {
    const Earlier earlier;
    const GamePaths paths = earlier.port.Paths(Update());
    const auto beside = [](const fs::path& path, const char* suffix) { return path.parent_path() / (Utf8(path.filename()) + suffix); };
    fs::rename(paths.app0, beside(paths.app0, ".install-backup"));
    Write(beside(paths.app0, ".install-temp") / "ROBO_US.CPK", "half a file");
    Write(beside(paths.app0, ".install-update") / "eboot.bin", "half an update");
    CHECK(!Ready(earlier.port, Update()));
    CHECK(FinishInterruptedInstalls(earlier.port.roots(), Known()));
    CHECK(earlier.port.Clean() && !FinishInterruptedInstalls(earlier.port.roots(), Known()));
}
void Rollback() {
    Earlier earlier;
    const Faults faults([](std::string_view operation, const fs::path& path) {
        const std::string name = Utf8(path);
        return operation == "rename" && Has(name, "image") && name.ends_with(".install-temp") ? std::make_error_code(std::errc::no_space_on_device)
                                                                                              : std::error_code();
    });
    earlier.Fail(Status::kWriteFailed);
}

// -------------------------------------------------------- the player's files and folders ---

void InstallsFrom(const fs::path& package, const Port& port) {
    Write(package, FakePackage(LabGame(Base())));
    CHECK(Expect(Install(port, kPackage, package, kBase, Replacing()), Status::kInstalled));
    CHECK(Holds(port, Base(), LabGame(Base())));
}
void AbsolutePath() {
    const Port port;
    const fs::path package = port.temp() / "player" / "game.pkg";
    REQUIRE(package.is_absolute());
    InstallsFrom(package, port);
}
void SpacesInPath() {
    const Port port;
    InstallsFrom(port.temp() / "player" / " my games " / kSteamDeckName, port);
}
void UnicodePath() {
    const Port port;
    InstallsFrom(port.temp() / "player" / PathFromUtf8("Jogos \xC3\xA9 \xE5\x8D\x81\xE4\xB8\x89\xE6\xA9\x9F\xE5\x85\xB5") / PathFromUtf8("jogo \xE2\x9C\x93.pkg"), port);
}
void LongPath() {
    const Port port;
    InstallsFrom(OfLength(port.temp() / "player", 320, "a long folder name") / "game.pkg", port);
}
void OtherCase() {
    const Port port;
    InstallsFrom(port.temp() / "player" / "Game.pkg", port);
    const fs::path other = port.temp() / "player" / "GAME.PKG";
#ifdef _WIN32
    CHECK(Expect(Install(port, kPackage, other, kBase, Replacing()), Status::kInstalled));
#else
    CHECK(Refuse(port, kPackage, other, kBase, Status::kReadFailed, Replacing()).access.problem() == installfs::FsProblem::kNotFound);
#endif
}
void ExternalFolder() {
    const Port port;
    const TempFolder drive;
    InstallsFrom(drive.path() / "game.pkg", port);
}

struct Problem {
    std::errc code;
    installfs::FsProblem problem;
    const char* title;
};
constexpr Problem kProblems[] = {
    {std::errc::no_such_file_or_directory, installfs::FsProblem::kNotFound, "File not found"},
    {std::errc::permission_denied, installfs::FsProblem::kAccessDenied, "No permission to read this file"},
    {std::errc::operation_not_permitted, installfs::FsProblem::kAccessDenied, "No permission to read this file"},
    {std::errc::device_or_resource_busy, installfs::FsProblem::kInUse, "The game files are in use"},
    {std::errc::filename_too_long, installfs::FsProblem::kPathTooLong, "The path is too long"},
    {std::errc::io_error, installfs::FsProblem::kOther, "Could not read the game files"},
    {std::errc::no_such_device, installfs::FsProblem::kOther, "Could not read the game files"},
};

// The first attempt of 13S-842S39: the file is there, and opening it fails for a reason 0.1.0 did not tell.
void SteamDeckFolder() {
    const Port port;
    const fs::path outside = port.temp() / "home" / "SR128" / kSteamDeckName, inside = port.folder() / kSteamDeckName;
    Write(outside, FakePackage(Reported()));
    for (const Problem& problem : kProblems) {
        const Faults faults(FailOn("open file", "SR128", problem.code));
        const InstallResult result = Refuse(port, kPackage, outside, kBase, Status::kReadFailed);
        CHECK(result.access.problem() == problem.problem && result.access.operation == "open file" && Says(result, problem.title));
    }
    Write(inside, Read(outside));
    CheckReportedRefusal(Refuse(port, kPackage, outside, kBase, Status::kUnsupportedBuild));
    CheckReportedRefusal(Refuse(port, kPackage, inside, kBase, Status::kUnsupportedBuild));
}
void MissingFile() {
    const Port port;
    const InstallResult result = Refuse(port, kPackage, port.temp() / "player" / "nowhere.pkg", kBase, Status::kReadFailed);
    CHECK(result.access.problem() == installfs::FsProblem::kNotFound && Says(result, "File not found"));
}

#ifdef _WIN32
// Nobody else can open the file or folder in this scope.
class Held {
public:
    explicit Held(const fs::path& path)
        : handle_(CreateFileW(Long(path).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr)) {
        REQUIRE(handle_ != INVALID_HANDLE_VALUE);
    }
    ~Held() { CloseHandle(handle_); }
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;

private:
    HANDLE handle_;
};
#else
// Without the owner's rights in this scope.
class Held {
public:
    explicit Held(const fs::path& path) : path_(path), rights_(fs::status(path).permissions()) {
        REQUIRE(account_.ordinary());
        fs::permissions(path, fs::perms::none);
    }
    ~Held() { fs::permissions(path_, rights_); }
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;

private:
    const OrdinaryAccount account_;
    fs::path path_;
    fs::perms rights_;
};
#endif

void FileWithoutPermission() {
    const Port port;
    const fs::path package = PutNamed(port, "game.pkg", LabGame(Base()));
    InstallResult result;
    {
        const Held held(package);
        result = Install(port, kPackage, package, kBase);
    }
    CHECK(Expect(result, Status::kReadFailed) && port.GameFiles().empty());
#ifdef _WIN32
    CHECK(result.access.problem() == installfs::FsProblem::kInUse);
#else
    CHECK(result.access.problem() == installfs::FsProblem::kAccessDenied && result.access.code.value() == EACCES);
#endif
    CHECK(Expect(Install(port, kPackage, package, kBase), Status::kInstalled));
}
void FolderWithoutAccess() {
    const Port port;
    const fs::path package = PutNamed(port, fs::path("closed") / "game.pkg", LabGame(Base()));
#ifdef _WIN32
    const Faults faults(FailOn("look at file", "closed", std::errc::permission_denied)); // a held folder does not hide its files
    const InstallResult result = Install(port, kPackage, package, kBase);
#else
    InstallResult result;
    {
        const Held held(package.parent_path());
        result = Install(port, kPackage, package, kBase);
    }
#endif
    CHECK(Expect(result, Status::kReadFailed) && result.access.problem() == installfs::FsProblem::kAccessDenied);
    CHECK(port.GameFiles().empty() && !Says(result, "Not a PS4 package"));
}
void RemovedAfterSelection() {
    const Port port;
    const Pair pair(port, Reported(), OlderUpdate());
    REQUIRE(Install(port, kPackage, pair.base.path, kBase).completing_update);
    REQUIRE(Remove(pair.base.path));
    CHECK(RefuseJoin(port, pair.base, pair.update, Status::kReadFailed).access.problem() == installfs::FsProblem::kNotFound);
}
void LostWhileReading() {
    const Port port;
    const Pair pair(port, Reported(), OlderUpdate());
    const fs::path package = PutNamed(port, "game.pkg", LabGame(Base()));
    std::set<std::string> stages;
    int reads = 0;
    {
        const Faults counting([&](std::string_view operation, const fs::path&) {
            reads += operation == "read file";
            return std::error_code();
        });
        const Port other;
        REQUIRE(Expect(Install(other, kPackage, package, kBase), Status::kInstalled));
    }
    REQUIRE(reads > 8);
    for (const int after : {0, 1, 3, reads / 2, reads - 1}) {
        const About about("after " + std::to_string(after) + " reads");
        const Faults faults(FailOn("read file", "game.pkg", std::errc::io_error, after));
        InstallHooks hooks;
        std::string stage;
        hooks.phase = [&](const char* phase) { stage = phase; };
        const InstallResult result = Refuse(port, kPackage, package, kBase, Status::kReadFailed, hooks);
        CHECK(result.access.operation == "read file" && result.access.code == std::errc::io_error);
        stages.insert(stage);
    }
    CHECK(stages.size() >= 2);
    const Faults faults(FailOn("read file", "update.pkg", std::errc::io_error, 2));
    CHECK(RefuseJoin(port, pair.base, pair.update, Status::kReadFailed).access.failed());
}

constexpr uint64_t kFarAway = 0x1'2000'0000; // past 4 GB
void LargeFile() {
    const TempFolder folder;
    const fs::path file = folder.path() / "large.bin";
    REQUIRE(MakeSparse(file, kFarAway + 4096, {{0, "near"}, {kFarAway, "far away"}}));
    std::ifstream in;
    uint64_t size = 0;
    installfs::FsError error;
    CHECK(installfs::OpenToRead(file, in, size, error) && size == kFarAway + 4096);
    std::string bytes(8, '\0');
    CHECK(installfs::ReadAt(in, kFarAway, bytes.data(), bytes.size(), file, error) && bytes == "far away");
    CHECK(installfs::ReadAt(in, 0, bytes.data(), 4, file, error) && bytes == "nearaway");
    CHECK(!installfs::ReadAt(in, size - 2, bytes.data(), 4, file, error) && error.operation == "read file");
}
void LargePackage() {
    const std::string whole = FakePackage(LabGame(Base()));
    std::string header = whole.substr(0, 0x4000);
    const std::string body = whole.substr(0x4000);
    PutBe(header, 0x410, kFarAway);
    PutBe(header, 0x430, kFarAway + body.size());
    const Port port;
    const fs::path package = port.temp() / "player.pkg";
    REQUIRE(MakeSparse(package, kFarAway + body.size(), {{0, header}, {kFarAway, body}}));
    CHECK(Expect(Install(port, kPackage, package, kBase), Status::kInstalled));
    CHECK(Holds(port, Base(), LabGame(Base())));
}
void AcrossVolumes() {
    // Between two volumes there are no hard links: the installer copies.
    const Port port;
    const Faults faults(FailOn("link", "", std::errc::cross_device_link));
    REQUIRE(Expect(Install(port, kFolder, port.Source("base", LabGame(Base())), kBase), Status::kInstalled));
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "update", OfficialUpdate()), kUpdate), Status::kInstalled));
    CHECK(LinkedFiles(port.Paths(Update()).app0) == 0);
    const Pair pair(port, Reported(), OlderUpdate());
    CHECK(Expect(Join(port, pair.base, pair.update, Replacing()), Status::kInstalled));
    CHECK(Holds(port, Update(), Overlay(Reported(), OlderUpdate())) && Holds(port, Base(), LabGame(Base())));
}
void NoSpace() {
    const Port port;
    const Pair pair(port, Reported(), OlderUpdate());
    {
        const Faults faults(FailOn("read the free space of", "", std::errc::io_error));
        RefuseJoin(port, pair.base, pair.update, Status::kWriteFailed);
    }
    uint64_t available = 0;
    installfs::FsError error;
    REQUIRE(installfs::SpaceAvailable(port.temp(), available, error));
    const fs::path base = port.temp() / "large";
    WriteTree(base, Reported());
    const uint64_t huge = available + (4ull << 30);
    if (!MakeSparse(base / "huge.bin", huge, {})) {
        Skip("a folder larger than the free space (this drive does not take a sparse file of that size)");
        return;
    }
    const InstallResult result = RefuseJoin(port, {kFolder, base}, pair.update, Status::kNoSpace);
    CHECK(result.space_needed > huge && result.space_available < huge && Says(result, "Not enough free space"));
}
void SpecialFiles() {
    const Port port;
    fs::create_directories(port.temp() / "player" / "folder.pkg");
    Refuse(port, kPackage, port.temp() / "player" / "folder.pkg", kBase, Status::kNotPackage);
#ifndef _WIN32
    const fs::path pipe = port.temp() / "pipe.pkg"; // opening it would wait for a writer
    REQUIRE(mkfifo(pipe.c_str(), 0600) == 0);
    Refuse(port, kPackage, pipe, kBase, Status::kNotPackage);
#endif
}
void Links() {
    const Port port;
    const fs::path package = port.temp() / "elsewhere" / "game.pkg", folder = port.temp() / "elsewhere" / "game";
    Write(package, FakePackage(LabGame(Base())));
    WriteTree(folder, LabGame(Base()));
    LinkFolder(port.temp() / "elsewhere", port.temp() / "linked");
    CHECK(Expect(Install(port, kPackage, port.temp() / "linked" / "game.pkg", kBase), Status::kInstalled));
    LinkFolder(folder, port.temp() / "linked game");
    CHECK(Expect(Install(port, kFolder, port.temp() / "linked game", kBase, Replacing()), Status::kUnsafeFolder));
    CHECK(Holds(port, Base(), LabGame(Base())) && ReadTree(folder) == LabGame(Base()));
}
void Overlapping() {
    const Port port;
    const Pair pair(port, Reported(), OlderUpdate());
    const fs::path inside = port.Paths(Update()).app0 / "game.pkg";
    Write(inside, Read(pair.base.path));
    Refuse(port, kPackage, inside, kBase, Status::kOverlapping);
    RefuseJoin(port, {kPackage, inside}, pair.update, Status::kOverlapping);
    Write(inside, Read(pair.update.path));
    RefuseJoin(port, pair.base, {kPackage, inside}, Status::kOverlapping);
    RefuseJoin(port, {kFolder, port.folder()}, pair.update, Status::kOverlapping);
}
void SystemErrors() {
    const Port port;
    const fs::path package = PutNamed(port, "game.pkg", LabGame(Base()));
    for (const char* operation : {"look at file", "open file", "read file"}) {
        for (const Problem& problem : kProblems) {
            const Faults faults(FailOn(operation, "game.pkg", problem.code));
            const InstallResult result = Refuse(port, kPackage, package, kBase, Status::kReadFailed);
            CHECK(result.access.code == problem.code && Says(result, problem.title));
            CHECK(Has(Line(result, "operation: "), operation));
            CHECK(Has(Line(result, "system: "), "error " + std::to_string(static_cast<int>(problem.code)) + ": "));
            CHECK(!Line(result, "category: ").empty() && !Has(Joined(result.diagnostics), "game.pkg"));
        }
    }
}

// ------------------------------------------------------------------- the report ---

const InstallResult& ReportedAttempt() {
    static const InstallResult result = RefuseGame(Reported(), Status::kUnsupportedBuild);
    return result;
}
AttemptReport AttemptOf(const InstallResult& result) {
    const std::shared_ptr<const AttemptReport> attempt = ReportOfAttempt(result, kRunningLog);
    REQUIRE(attempt != nullptr);
    return *attempt;
}
InstallResult AccessFailed(const fs::path& name = "game.pkg") {
    const Port port;
    const Faults faults(FailOn("open file", Utf8(name.filename()), std::errc::permission_denied));
    return Refuse(port, kPackage, PutNamed(port, name, LabGame(Base())), kBase, Status::kReadFailed);
}
ReportFacts Facts() { return {"0.1.0", "CUSA19610 1.02 USA", "1.02", "CUSA19610", std::string(64, 'a'), "SteamOS"}; }
IncidentPackage PackageOf(const InstallResult& result) {
    PrivateFacts facts;
    facts.user_names = {"ana.silva"};
    facts.profile_folders = {"/home/ana.silva"};
    const AttemptReport attempt = AttemptOf(result);
    const std::optional<IncidentPackage> package = BuildAttemptPackage(AttemptDescription(attempt), attempt, Facts(), facts);
    REQUIRE(package.has_value());
    return *package;
}
std::string DiagnosedWith(const std::string& eboot) {
    const Port port;
    const Files game = WithEboot(LabGame(Base()), eboot);
    return Joined(DiagnoseUnsupportedBuild(*OpenFolderSource(port.Source("game", game)), game.at("sce_sys/param.sfo"), Known()).lines);
}

void RecognizedIdentity() {
    const std::string text = DiagnosedWith(LabEboot(Base()));
    CHECK(Has(text, "eboot.bin is the executable of CUSA19620 1.00 Europe") && Has(text, "compatibility proven: the supported file itself"));
}
void ObservedVariant() {
    InstallResult result = ReportedAttempt();
    CHECK(!result.diagnosed.variant && !Says(result, "other players have reported"));
    result.diagnosed.variant = ReportedVariantOf(Find(SupportedBuilds(), kEurope100), kReportedEboot);
    REQUIRE(result.diagnosed.variant);
    CHECK(Says(result, "other players have reported") && Says(result, "nothing was installed") && Says(result, "with your own update 1.01"));
    CHECK(!result.ok() && !Says(result, "supported version, but"));
}
void EquivalentDiagnosed() {
    const std::string text = DiagnosedWith(LabEboot(Base(), kSameSizeComment));
    CHECK(Has(text, "another packaging of the executable of CUSA19620 1.00 Europe") && Has(text, "everything the loader uses"));
}
void UnknownDiagnosed() {
    const std::string text = Joined(ReportedAttempt().diagnostics);
    CHECK(Has(text, "eboot.bin matches no supported executable") && Has(text, "code or data the loader uses is no supported executable's"));
    CHECK(!Has(text, "Known variant"));
}
void WholeHash() {
    const std::string eboot = Reported().at("eboot.bin");
    CHECK(Has(Joined(ReportedAttempt().diagnostics), "eboot.bin: " + std::to_string(eboot.size()) + " bytes, SHA-256 " + Sha256(eboot)));
    CHECK(PackageOf(ReportedAttempt()).Value("eboot_sha256") == Sha256(eboot));
}
void SegmentHashes() {
    const std::string text = Joined(ReportedAttempt().diagnostics);
    Spec spec = EbootSpec(Base());
    const std::string known = PartOf(spec, kLoad).bytes;
    kLoadedChanges[0].change.apply(spec); // the changed code byte of UnknownExecutable
    CHECK(Has(text, Sha256(PartOf(spec, kLoad).bytes)) && !Has(text, Sha256(known)));
    CHECK(Has(text, Canonical(Reported().at("eboot.bin"))) && Has(text, std::string("canonical identity ") + Base().eboot_canonical_sha256));
}
void ModulesCompared() {
    const std::string text = Joined(ReportedAttempt().diagnostics);
    CHECK(Has(text, Sha256(Reported().at(kLibc))) && Has(text, Base().modules[1]) && Has(text, Base().modules[2]));
}
// Between a known file and an unknown one the first segment line that differs names the divergent part.
void FirstDivergence() {
    const auto structure = [](const std::string& file) { return DescribeSelf(Bytes(file), ReadSelf(Bytes(file))); };
    const std::vector<std::string> own = structure(LabEboot(Base()));
    for (const auto& [change, segment] : {std::pair(kCodeByte, "segment 0 "), std::pair(kConstantsByte, "segment 1 "), std::pair(kDataByte, "segment 2 ")}) {
        const std::vector<std::string> other = structure(LabEboot(Base(), change));
        REQUIRE(own.size() == other.size());
        size_t first = 0;
        while (first < own.size() && (own[first] == other[first] || !own[first].starts_with("segment "))) {
            ++first;
        }
        REQUIRE(first < own.size());
        CHECK(other[first].starts_with(segment) && Has(DiagnosedWith(LabEboot(Base(), change)), other[first]));
    }
}
void WrongSize() {
    const std::string text = DiagnosedWith(LabEboot(Base()).substr(0, 900));
    CHECK(Has(text, "eboot.bin: 900 bytes") && Has(text, "cut off"));
}
void AccessReported() {
    const IncidentPackage package = PackageOf(AccessFailed());
    CHECK(package.Value("game_build") == "Not identified" && package.Value("eboot_sha256").empty() && package.Value("cusa").empty());
    CHECK(Has(package.Value("log_text"), "operation: open file") && Has(package.Value("log_text"), "category: access denied"));
    CHECK(!Has(package.Value("log_text"), "supported executable"));
}
void WrongUpdateSaid() {
    const InstallResult result = RefusePair(Reported(), LabUpdate(Of("CUSA10602-1.03")), Status::kUpdateForOtherTitle);
    CHECK(Says(result, "This update is for CUSA10602") && !Says(result, "installed game is"));
}
void PathsLeftOut() {
    for (const InstallResult& result : {ReportedAttempt(), AccessFailed(fs::path("home") / "ana.silva" / "SR128" / "game.pkg")}) {
        const std::string text = AttemptOf(result).text;
        CHECK(!Has(text, "SR128") && !Has(text, "ana.silva") && !Has(text, "tsr-install-"));
    }
}
void NamesLeftOut() {
    InstallResult result = ReportedAttempt();
    result.detail += " in /home/ana.silva/games";
    const IncidentPackage package = PackageOf(result);
    for (const IncidentField& field : package.fields) {
        CHECK(!Has(field.value, "ana.silva"));
    }
}
void NoGameContents() {
    const std::string text = AttemptOf(ReportedAttempt()).text;
    CHECK(!Has(text, "made-up code") && !Has(text, "made-up data") && !Has(text, "button atlas") && text.size() < kMostLogBytes);
}
void NoCredentials() {
    InstallResult result = ReportedAttempt();
    result.detail += " password=hunter2 token: abcdef0123456789abcdef0123456789";
    const std::string text = PackageOf(result).Value("log_text");
    CHECK(!Has(text, "hunter2") && !Has(text, "abcdef0123456789abcdef0123456789"));
}
void SavedOffline() {
    const TempFolder folder;
    const IncidentPackage package = PackageOf(ReportedAttempt());
    const fs::path saved = SaveIncidentReport(package, folder.path());
    REQUIRE(!saved.empty());
    CHECK(Has(Read(saved), Sha256(Reported().at("eboot.bin"))) && Has(Read(saved), Sha256(Reported().at(kLibc))));
}

class ReportPage {
public:
    ReportPage() : service_(kBugReportUrlVariable, "https://127.0.0.1:1") {
        Write(folder_.path() / "logs" / kRunningLog, "[run]\nLauncher: open\n");
        IncidentPage::Places places;
        places.logs_dir = folder_.path() / "logs";
        places.running_log = places.logs_dir / kRunningLog;
        places.user_dir = folder_.path();
        places.post = [this](const std::string&, const std::string&, const HttpLimits&) {
            ++sent;
            return HttpReply{};
        };
        page_ = std::make_unique<IncidentPage>(std::move(places));
    }
    std::shared_ptr<const IncidentPackage> Show(const InstallResult* result) {
        return page_->SetAttempt(result ? ReportOfAttempt(*result, kRunningLog) : nullptr, Facts());
    }
    std::atomic<int> sent{0};

private:
    TempFolder folder_;
    Environment service_;
    std::unique_ptr<IncidentPage> page_;
};
void NothingSent() {
    ReportPage page;
    const InstallResult access = AccessFailed();
    CHECK(page.Show(&ReportedAttempt()) && page.Show(&access) && !page.Show(nullptr));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(page.sent == 0);
}
void AttemptsKeptApart() {
    ReportPage page;
    const InstallResult access = AccessFailed();
    const auto first = page.Show(&ReportedAttempt()), second = page.Show(&access), third = page.Show(&ReportedAttempt());
    REQUIRE(first && second && third);
    CHECK(first->Value("log_text") == third->Value("log_text") && first->Value("log_text") != second->Value("log_text"));
    CHECK(!Has(second->Value("log_text"), Sha256(Reported().at("eboot.bin"))) && second->Value("description") != first->Value("description"));
}
void NothingRemains() {
    const Port port;
    const fs::path package = PutNamed(port, "game.pkg", Reported()), good = PutNamed(port, "good.pkg", LabGame(Base()));
    CHECK(!Install(port, kPackage, package, kBase).diagnostics.empty());
    const InstallResult done = Install(port, kPackage, good, kBase);
    CHECK(done.ok() && done.diagnostics.empty() && !done.access.failed() && !done.completing_update && !ReportOfAttempt(done, kRunningLog));
}
void ReportFormat() {
    const char* const keys[] = {"description", "launcher_version", "game_build", "game_version", "cusa", "eboot_sha256", "operating_system", "renderer",
                                "gpu", "driver", "render_resolution", "log_file", "log_clipped", "log_text"};
    for (const InstallResult& result : {ReportedAttempt(), AccessFailed(), RefusePair(Reported(), OfficialUpdate(), Status::kUnprovenModule)}) {
        const IncidentPackage package = PackageOf(result);
        CHECK(package.fields.size() == std::size(keys));
        for (size_t i = 0; i < package.fields.size(); ++i) {
            CHECK(package.fields[i].key == keys[i]);
        }
        CHECK(!package.Value("game_build").empty() && package.Value("log_clipped") == "no" && package.Value("log_file") == kRunningLog);
        CHECK(CountCharacters(package.Value("description")) >= kFewestDescriptionCharacters);
    }
}

// ------------------------------------------------------------------- the nine builds ---

void InstallsBuild(std::string_view key) {
    const GameBuild& build = Of(key);
    for (const InstallSource from : kSources) {
        const Port port;
        const GameBuild* base = BaseBuildOf(build, Known());
        if (base) {
            REQUIRE(Expect(Install(port, from, Put(port, from, "base", LabGame(*base)), kBase), Status::kInstalled));
        }
        CHECK(Expect(Install(port, from, Put(port, from, "game", base ? LabUpdate(build) : LabGame(build)), base ? kUpdate : kBase), Status::kInstalled));
        CHECK(Holds(port, build, base ? Overlay(LabGame(*base), LabUpdate(build)) : LabGame(build)));
        CHECK(LastPreparedBuild(port.roots(), Known()) == &build);
        CHECK(!base || Holds(port, *base, LabGame(*base)));
    }
}
void Usa100() { InstallsBuild("CUSA19610-1.00"); }
void Usa101() { InstallsBuild("CUSA19610-1.01"); }
void Usa102() { InstallsBuild("CUSA19610-1.02"); }
void Europe100() { InstallsBuild(kEurope100); }
void Europe101() { InstallsBuild(kEurope101); }
void Japan100() { InstallsBuild("CUSA10602-1.00"); }
void Japan103() { InstallsBuild("CUSA10602-1.03"); }
void Japan104() { InstallsBuild("CUSA10602-1.04"); }
void Asia100() { InstallsBuild("CUSA18093-1.00"); }

void EuropeAlternate() {
    const Port port;
    REQUIRE(Expect(Install(port, kPackage, Put(port, kPackage, "base", LabGame(Base())), kBase), Status::kInstalled));
    CHECK(Expect(Install(port, kPackage, Put(port, kPackage, "update", OlderUpdate()), kUpdate), Status::kInstalled));
    CHECK(Holds(port, Update(), Overlay(LabGame(Base()), OlderUpdate())));
}
void CanonicalVariants() {
    CHECK(Known().size() == 9);
    for (const GameBuild& build : Known()) {
        CHECK(Identified(LabEboot(build, kSameSizeComment), build).kind == FileKind::kEquivalent);
        CHECK(Identified(LabEboot(build, kCodeByte), build).kind == FileKind::kUnknown);
        CHECK(build.archive_sizes.empty() == (BuildKey(build) != kEurope100));
    }
}
void Asia0102() {
    const Files game = Overlay(WithEboot(LabGame(Of("CUSA18093-1.00")), Pack(MakeSpec("another edition", kSdk, false)).file),
                               {{"sce_sys/param.sfo", Sfo({{"APP_VER", "01.00"},
                                                           {"CATEGORY", "gd"},
                                                           {"CONTENT_ID", Of("CUSA18093-1.00").content_id},
                                                           {"TITLE", kGameTitle},
                                                           {"TITLE_ID", "CUSA18093"},
                                                           {"VERSION", "01.02"}})}});
    for (const InstallSource from : kSources) {
        const InstallResult result = RefuseGame(game, Status::kUnsupportedBuild, kBase, from);
        CHECK(result.diagnosed.edition && !result.completing_update && Says(result, "Known edition, not supported yet"));
    }
}
void ForeignExecutables() {
    for (const GameBuild& build : Known()) {
        const About about(build.label);
        const Port port;
        const InstallResult result = Refuse(port, kFolder, port.Source("game", WithEboot(LabGame(build), LabEboot(build, kCodeByte))), PackageKind::kAny,
                                            Status::kUnknownExecutable);
        CHECK((result.completing_update != nullptr) == (&build == &Base()));
    }
}
void InstalledKept() {
    const Port port;
    const GameBuild& usa = Of("CUSA19610-1.00");
    REQUIRE(Expect(Install(port, kFolder, port.Source("american", LabGame(usa)), kBase), Status::kInstalled));
    Refuse(port, kPackage, PutNamed(port, "game.pkg", Reported()), kBase, Status::kUnsupportedBuild, Replacing());
    const Pair pair(port, Reported(), OlderUpdate());
    CHECK(Expect(Join(port, pair.base, pair.update, Replacing()), Status::kInstalled));
    CHECK(Holds(port, usa, LabGame(usa)) && LastPreparedBuild(port.roots(), Known()) == &Update());
}
void PlayersFilesKept(const char* part) {
    const Joined101 done;
    const Port untouched;
    CHECK(done.port.UserFilesIntact());
    const Files user = ReadTree(done.port.folder() / "user");
    CHECK(user == ReadTree(untouched.folder() / "user"));
    CHECK(std::ranges::any_of(user, [&](const auto& file) { return Has(file.first, part); }));
}
void SavesKept() { PlayersFilesKept("savedata/"); }
void SettingsKept() { PlayersFilesKept("tsr.ini"); }
void PackagesKept() {
    const Joined101 done;
    CHECK(Read(done.pair.base.path) == FakePackage(Reported()) && Read(done.pair.update.path) == FakePackage(OlderUpdate()));
}
void FoldersKept() {
    const Port port;
    const Pair pair(port, Reported(), OlderUpdate(), kFolder, kFolder);
    const Snapshot before = Take(port.temp() / "player");
    CHECK(Expect(Join(port, pair.base, pair.update), Status::kInstalled));
    CHECK(Take(port.temp() / "player") == before);
    CHECK(LinkedFiles(port.temp() / "player") == 0);
}
void Lock() {
    const Port port;
    const Pair pair(port, Reported(), OlderUpdate());
    fs::create_directories(port.roots().prepared);
    const FileLock held(port.roots().prepared.parent_path() / kInstallLockFile);
    REQUIRE(held.held());
    CHECK(Expect(Join(port, pair.base, pair.update), Status::kBusy));
    CHECK(Expect(Install(port, kPackage, pair.base.path, kBase), Status::kBusy));
    CHECK(!port.Installed(Update()) && !port.Installed(Base()));
}
// The same decisions have to come out of the Windows and the Linux build of this program.
void SameDecisions() {
    std::string table;
    const auto decide = [&](const char* name, const Files& game, const Files& patch) {
        const Port port;
        const Pair pair(port, game, patch);
        const InstallResult alone = Install(port, kPackage, pair.base.path, kBase);
        const InstallResult both = Join(port, pair.base, pair.update, Replacing());
        table += std::string(name) + " " + std::to_string(static_cast<int>(alone.status)) + " " + std::to_string(static_cast<int>(both.status)) + "\n";
    };
    decide("known", LabGame(Base()), OfficialUpdate());
    decide("unknown", UnknownExecutable(), OfficialUpdate());
    decide("reported", Reported(), OfficialUpdate());
    decide("reported, older firmware", Reported(), OlderUpdate());
    const auto code = [](Status status) { return std::to_string(static_cast<int>(status)); };
    CHECK(table == "known " + code(Status::kInstalled) + " " + code(Status::kInstalled) + "\nunknown " + code(Status::kUnsupportedBuild) + " " +
                       code(Status::kInstalled) + "\nreported " + code(Status::kUnsupportedBuild) + " " + code(Status::kUnprovenModule) +
                       "\nreported, older firmware " + code(Status::kUnsupportedBuild) + " " + code(Status::kInstalled) + "\n");
}

// --------------------------------------------------------------------- the button ---

enum class Input { kMouse, kKeyboard, kController };

// The Play page after a refusal: the notice, the button for the update and the row of Install game below them.
class PlayPage {
public:
    PlayPage(float scale, const InstallResult& refused) : ui_({1280, 720}, scale), update_(refused.completing_update) {
        fonts_ = trg::LoadSystemFonts(trg::layout::kTextBody);
        const auto attempt = ReportOfAttempt(refused, kRunningLog);
        std::shared_ptr<const IncidentPackage> package;
        if (attempt) {
            package = std::make_shared<const IncidentPackage>(PackageOf(refused));
        }
        notice_.Show(DescribeInstall(refused), package, folder_.path());
        trg::LauncherConfig config;
        config.settings = &settings_;
        config.theme = trg::Theme::Midnight();
        config.fonts = fonts_;
        trg::Page page;
        page.name = "Play";
        page.draw = [this](trg::Ui& ui) { Draw(ui); };
        config.pages.push_back(std::move(page));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }

    bool Choose(Input input, InstallSource source) {
        const ImGuiKey confirm = input == Input::kController ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter;
        focus_ = true;
        Frames(3);
        if (input == Input::kMouse) {
            Click({(min_.x + max_.x) / 2, (min_.y + max_.y) / 2});
        } else {
            Key(confirm);
        }
        ImGuiWindow* menu = ui_.Popup();
        if (!menu) {
            return false;
        }
        const ImGuiID row = menu->GetID(InstallSourceLabel(source));
        if (input == Input::kMouse) {
            const float line = menu->Size.y / 4 * (source == kPackage ? 1.0f : 3.0f);
            Click({menu->Pos.x + menu->Size.x / 2, menu->Pos.y + line});
        } else {
            if (source == kFolder) {
                Key(input == Input::kController ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow);
            }
            CHECK(ui_.context().NavId == row);
            Key(confirm);
        }
        return !ui_.Popup();
    }
    // The button's label fits it, and it is inside the window once it has the focus.
    bool Readable() {
        focus_ = true;
        Frames(4);
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        return min_.x >= 0 && min_.y >= 0 && max_.x <= screen.x && max_.y <= screen.y && max_.x - min_.x > label_width_;
    }
    std::vector<InstallRequest> requests;

private:
    void Draw(trg::Ui& ui) {
        notice_.Draw(ui);
        if (focus_) {
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
            focus_ = false;
        }
        const auto request = InstallWithUpdateButton(*update_, [] { return true; });
        min_ = ImGui::GetItemRectMin();
        max_ = ImGui::GetItemRectMax();
        label_width_ = ImGui::CalcTextSize("Install with update 1.01...").x;
        if (request) {
            requests.push_back(*request);
        }
        ui.Row("Game files");
        InstallGameButton(ui, false, [] { return true; });
        ui.EndRows();
    }
    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            ui_.Frame([this] { launcher_->Frame(); });
        }
    }
    void Key(ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        Frames(3);
        ImGui::GetIO().AddKeyEvent(key, false);
        Frames(3);
    }
    void Click(ImVec2 at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        Frames(2);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        Frames(2);
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        Frames(3);
    }

    TempFolder folder_;
    HeadlessUi ui_;
    trg::MemorySettings settings_;
    trg::Fonts fonts_;
    InstallFailureNotice notice_;
    std::unique_ptr<trg::Launcher> launcher_;
    const GameBuild* update_;
    ImVec2 min_, max_;
    float label_width_ = 0;
    bool focus_ = false;
};

void ButtonAt(float scale) {
    InstallResult reported = ReportedAttempt();
    reported.diagnosed.variant = &ReportedVariants()[0]; // the longer text
    for (const Input input : {Input::kMouse, Input::kKeyboard, Input::kController}) {
        for (const InstallSource source : kSources) {
            PlayPage page(scale, reported);
            CHECK(page.Readable());
            CHECK(page.Choose(input, source));
            CHECK(page.requests.size() == 1 && page.requests[0].source == source && page.requests[0].kind == PackageKind::kUpdateOfBase);
        }
    }
}
void ButtonAt100() { ButtonAt(1.0f); }
void ButtonAt150() { ButtonAt(1.5f); }
void ButtonAt225() { ButtonAt(2.25f); }
void ButtonAt300() { ButtonAt(3.0f); }
void FromButtonToGame() {
    const Port port;
    const Pair pair(port, Reported(), OlderUpdate());
    const auto outcome = std::make_shared<InstallResult>();
    InstallHooks hooks;
    hooks.base = pair.base;
    trg::Task task;
    CHECK(StartInstallTask(task, {kPackage, PackageKind::kUpdateOfBase}, pair.update.path, port.roots(), hooks, outcome, Known()));
    for (int i = 0; i < 6000 && task.running(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(task.Finish() == trg::Task::State::kDone && Expect(*outcome, Status::kInstalled) && Ready(port, Update()));
    CHECK(Has(InstallSourceTitle(kPackage, PackageKind::kUpdateOfBase), "update package"));
}

constexpr Scenario kScenarios[] = {
    {1, "what launcher 0.1.0 decided, and what is decided now", Reproduce010},
    {2, "report 13S-842S39", Report842S39},
    {3, "report 13S-4XLDFM, and the other game selected there", Report4XLDFM},
    {4, "report 13S-KP8KE5", ReportKP8KE5},
    {5, "report 13S-GLSNW7", ReportGLSNW7},
    {6, "report 13S-PWJZ7P, and the update selected as the game", ReportPWJZ7P},
    {7, "one package under several names", SamePackageOtherNames},
    {8, "the extension in capitals", UppercaseExtension},
    {9, "the same package again and again", RepeatedAttempts},
    {10, "a refusal installs nothing", NothingLeftBehind},
    {11, "the executable of Europe 1.00", OfficialEurope100},
    {12, "the executable of Europe 1.01", OfficialEurope101},
    {13, "the other packaging of Europe 1.01", AlternateEurope101},
    {14, "the reported hash is named and never accepted", ReportedExecutable},
    {15, "the same size, other code", SameSizeOtherCode},
    {16, "the same TITLE_ID, another executable", SameTitleOtherExecutable},
    {17, "the same metadata, another executable", SameMetadataOtherExecutable},
    {18, "another region's executable", OtherRegionsExecutable},
    {19, "another version's executable", OtherVersionsExecutable},
    {20, "a cut executable", CutExecutable},
    {21, "an equivalent executable", EquivalentExecutable},
    {22, "a difference only outside what is loaded", OnlyUnloadedBytes},
    {23, "a difference in the code", OtherCode},
    {24, "a difference in the data", OtherData},
    {25, "another entry point", OtherEntry},
    {26, "other imports", OtherImports},
    {27, "other relocations", OtherRelocations},
    {28, "other segment rights", OtherRights},
    {29, "an invalid structure", InvalidStructure},
    {30, "an unknown executable stays unknown", UnknownStaysUnknown},
    {31, "the known libc.prx", KnownLibc},
    {32, "an unknown libc.prx of the expected size", UnknownLibcOfTheSameSize},
    {33, "a cut libc.prx", CutLibc},
    {34, "another region's libc.prx", OtherRegionsLibc},
    {35, "an unproven libc.prx in the finished game", IncompatibleLibc},
    {36, "the known libSceFios2.prx", KnownFios2},
    {37, "the known libSceNpToolkit2.prx", KnownNpToolkit2},
    {38, "missing modules", MissingModules},
    {39, "mixed modules", MixedModules},
    {40, "modules that stay from the base game", InheritedModules},
    {41, "an update without modules", UpdateWithoutModules},
    {42, "the finished game's modules", FinishedModules},
    {43, "the diagnosis of a divergent module", DivergentModuleDiagnosed},
    {44, "other packagings of the modules are still accepted", PolicyKept},
    {45, "installer, readiness and boot image decide the same", SamePolicyEverywhere},
    {46, "the European base package", BasePackage},
    {47, "the European base folder", BaseFolder},
    {48, "the European update package", UpdatePackage},
    {49, "the European update folder", UpdateFolder},
    {50, "a folder with the update applied", UpdatedFolder},
    {51, "the base game in Install update", BaseInUpdate},
    {52, "the update in Install game", UpdateInGame},
    {53, "the update without its base game", UpdateWithoutBase},
    {54, "another region's update", OtherRegionsUpdate},
    {55, "another game, CUSA10454", WrongGame},
    {56, "396591104 of 550830080 bytes, report 13S-PWJZ7P", IncompletePackage},
    {57, "an empty file", EmptyFile},
    {58, "a file that cannot be opened", UnreadableFile},
    {59, "another extension", WrongExtension},
    {60, "the name decides nothing", NamesDoNotMatter},
    {61, "a known base game and its update", KnownBaseKnownUpdate},
    {62, "an equivalent base game and its update", EquivalentBase},
    {63, "an unknown base executable, replaced by the update", UnknownBaseReplaced},
    {64, "an unknown executable in the finished game", UnknownExecutableKept},
    {65, "an update that brings no executable", UpdateWithoutExecutable},
    {66, "an unknown module that would stay", IncompatibleInherited},
    {67, "an incomplete update", IncompleteUpdate},
    {68, "the update of another region", RegionMismatch},
    {69, "a base game as the update, an update as the base game", WrongCategory},
    {70, "an update of another version", VersionMismatch},
    {71, "missing, other and damaged files of the base game", MissingBaseFiles},
    {72, "the boot image is the update's", FinalBootImage},
    {73, "image.json belongs to the executable", ImageReport},
    {74, "features need the identified code", HookRequirements},
    {75, "the earlier installation stays until the last step", Transaction},
    {76, "copying fails", StagingFails},
    {77, "the preparation fails", PreparationFails},
    {78, "cancelled at every stage", Cancelled},
    {79, "recovery after an interruption", Recovery},
    {80, "the exchange fails and is undone", Rollback},
    {81, "an absolute path", AbsolutePath},
    {82, "spaces in the path", SpacesInPath},
    {83, "Unicode in the path", UnicodePath},
    {84, "a long path", LongPath},
    {85, "upper and lower case", OtherCase},
    {86, "a folder elsewhere", ExternalFolder},
    {87, "a folder named SR128 and the copy beside the port, report 13S-842S39", SteamDeckFolder},
    {88, "a file that does not exist", MissingFile},
    {89, "a file without permission or held by another program", FileWithoutPermission},
    {90, "a folder without access", FolderWithoutAccess},
    {91, "the file is gone after it was selected", RemovedAfterSelection},
    {92, "the file is lost while it is read", LostWhileReading},
    {93, "a file over 4 GB", LargeFile},
    {94, "a package with offsets over 32 bits", LargePackage},
    {95, "source and port on different volumes", AcrossVolumes},
    {96, "not enough free space", NoSpace},
    {97, "special files", SpecialFiles},
    {98, "links", Links},
    {99, "files inside the port's game folder", Overlapping},
    {100, "every system error is told", SystemErrors},
    {101, "the report of a known identity", RecognizedIdentity},
    {102, "the message for the variant players reported", ObservedVariant},
    {103, "the report of an equivalent executable", EquivalentDiagnosed},
    {104, "the report of an unknown executable", UnknownDiagnosed},
    {105, "the whole hash", WholeHash},
    {106, "the hashes of the segments", SegmentHashes},
    {107, "the modules", ModulesCompared},
    {108, "the first divergent segment", FirstDivergence},
    {109, "an executable of the wrong size", WrongSize},
    {110, "access denied", AccessReported},
    {111, "the wrong update", WrongUpdateSaid},
    {112, "no paths", PathsLeftOut},
    {113, "no names", NamesLeftOut},
    {114, "no contents of the game", NoGameContents},
    {115, "no credentials", NoCredentials},
    {116, "the report is saved offline", SavedOffline},
    {117, "nothing is sent", NothingSent},
    {118, "each attempt has its own report", AttemptsKeptApart},
    {119, "nothing remains of an earlier attempt", NothingRemains},
    {120, "the fields the service takes", ReportFormat},
    {121, "CUSA19610 1.00", Usa100},
    {122, "CUSA19610 1.01", Usa101},
    {123, "CUSA19610 1.02", Usa102},
    {124, "CUSA19620 1.00", Europe100},
    {125, "CUSA19620 1.01", Europe101},
    {126, "CUSA10602 1.00", Japan100},
    {127, "CUSA10602 1.03", Japan103},
    {128, "CUSA10602 1.04", Japan104},
    {129, "CUSA18093 1.00", Asia100},
    {130, "the other packaging of Europe 1.01 over the base game", EuropeAlternate},
    {131, "other packagings of all nine builds", CanonicalVariants},
    {132, "CUSA18093 VERSION 01.02 is still refused", Asia0102},
    {133, "an unknown executable in every build", ForeignExecutables},
    {134, "installed games stay", InstalledKept},
    {135, "saves stay", SavesKept},
    {136, "settings stay", SettingsKept},
    {137, "the player's packages stay", PackagesKept},
    {138, "the player's folders stay", FoldersKept},
    {139, "one installation at a time", Lock},
    {140, "the same decisions on Windows and Linux", SameDecisions},
    {166, "Install with update at 100%, mouse, keyboard and controller", ButtonAt100},
    {167, "Install with update at 150%", ButtonAt150},
    {168, "Install with update at 225%", ButtonAt225},
    {169, "Install with update at 300%", ButtonAt300},
    {170, "from the button's request to the installed game", FromButtonToGame},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 03", argc, argv); }
