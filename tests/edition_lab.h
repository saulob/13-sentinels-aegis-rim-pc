// Issues 3 and 5: a made-up copy of the Asian edition CUSA18093 VERSION 01.02. Only its metadata, file names, sizes and
// hashes come from the report of issue 5; the files are synthetic and prove nothing about the real ones.
#pragma once

#include "executable_lab.h"

#include <cstdlib>
#include <optional>
#include <set>

#include "build_diagnostics.h"
#include "build_survey.h"
#include "cheat_code_lab.h"
#include "lzcnt_compat.h"
#include "menu_code_lab.h"
#include "wide_code_lab.h"

namespace edition {

using namespace lab;

inline constexpr PackageKind kBase = PackageKind::kBase, kUpdate = PackageKind::kUpdate;
inline constexpr InstallSource kPackage = InstallSource::kPackage, kFolder = InstallSource::kFolder;
inline std::string By(InstallSource from) { return from == kFolder ? "from a folder" : "from a package"; }

inline constexpr char kAsia100[] = "CUSA18093-1.00", kAsia102[] = "CUSA18093-1.00-v1.02", kUsa100[] = "CUSA19610-1.00";
inline constexpr char kEditionLabel[] = "CUSA18093 Asia, VERSION 01.02";
inline constexpr char kAsiaContentId[] = "HP0177-CUSA18093_00-13K0000000000000";

struct ReportedFile {
    const char* name;
    uint64_t size;
    const char* sha256;
};
inline constexpr ReportedFile kReportedEboot{"eboot.bin", 14687079, "4efe0907a8705486ad123c938729c775fa32ed3f4875a82f75b8b5672a8ea1d6"};
inline constexpr ReportedFile kReportedModules[] = {
    {"libc.prx", 1374594, "a8a1fe7c9fe728c54a188e96f6df09e639dd79bcee09c54700bca72dfe3c220d"},
    {"libSceFios2.prx", 457105, "70ad28f25c59f26e31f7d41c99623b6c3867a75a3c2cc0769344239aee86f5be"},
    {"libSceNpToolkit2.prx", 838494, "c4248504d66deefd698caf38edd0f884a2e05e5839795b22dadeb2b0108ea61d"}};
inline constexpr ReportedFile kReportedArchives[] = {
    {"ROBO_CN.CPK", 3860292400, ""},       {"ROBO_KO.CPK", 1116175960, ""},     {"ROBO_TW.CPK", 1124202072, ""},
    {"ROBO_PATCH2_CN.CPK", 615448008, ""}, {"ROBO_PATCH2_KO.CPK", 3437120, ""}, {"ROBO_PATCH2_TW.CPK", 5012016, ""}};

// ------------------------------------------------------------------- texts ---

inline bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

inline std::string Joined(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) {
        text += line + "\n";
    }
    return text;
}
inline bool HasLine(const std::vector<std::string>& lines, std::string_view line) {
    const bool found = std::find(lines.begin(), lines.end(), line) != lines.end();
    if (!found) {
        std::printf("no line \"%s\"\n", std::string(line).c_str());
    }
    return found;
}
inline bool Says(const std::vector<std::string>& lines, std::string_view part) {
    const bool found = Has(Joined(lines), part);
    if (!found) {
        std::printf("nothing says \"%s\"\n", std::string(part).c_str());
    }
    return found;
}

// ---------------------------------------------------------------- param.sfo ---

struct AsiaFields {
    std::string app_ver = "01.00", version = "01.02", category = "gd", content_id = kAsiaContentId;
};
inline std::string AsiaSfo(const AsiaFields& fields = {}) {
    return Sfo({{"APP_VER", fields.app_ver},
                {"CATEGORY", fields.category},
                {"CONTENT_ID", fields.content_id},
                {"TITLE", kGameTitle},
                {"TITLE_ID", "CUSA18093"},
                {"VERSION", fields.version}});
}
inline std::string OldSfo() { return AsiaSfo({.version = "01.01"}); }

// ------------------------------------------- an executable with every feature's code ---

// Code of the forms the features look for, those of CUSA10602 1.04, at places no real build has them.
class FeatureCode {
public:
    static constexpr size_t kSize = 0x4000;
    static constexpr uint32_t kScene = 0x200, kPollCall = 0x216, kPoll = 0x300, kFlagGetter = 0x400, kLayoutBind = 0x480, kFlagReads = 0x500,
                              kDispatch = 0x700, kTextureCopy = 0x783, kLayoutGetter = 0x800, kEncoderCalls = 0xA00, kDetiler = 0x2000,
                              kResolution = 0x2400, kLzcnt = 0x2800, kCheats = 0x3800, kWide = 0x1400, kWideEnd = 0x2000;
    static constexpr MenuCode kMenu{.late = true, .query = 0xB40, .layout = 0xBA0, .setup = 0xE90, .defaults = 0xBC0, .picker = 0xC00,
                                    .icons = 0xC50, .jump_table = 0xC80};

    explicit FeatureCode(const std::string& start) : bytes_(start) {
        bytes_.resize(kSize, '\xCC');
        Scene(kScene);
        Put(kPoll, "554889e54156534c8d35000000008b87100000004889fb418b4e0485c174");
        Put(kFlagGetter, "488b3d00000000e900000000");
        Put(kLayoutBind, "498bb510010000498b9518010000");
        for (uint32_t i = 0; i < 7; ++i) {
            Call(kFlagReads + 0x20 * i, kFlagGetter);
            Put(kFlagReads + 0x20 * i + 5, "80781400");
        }
        Put(kFlagReads + 0x40 - 3, "4989c7");
        Put(kDispatch, "488b45c88b0083f802");
        Put(kTextureCopy - 3, "4c01e041f6462008");
        Put(kLayoutGetter, "488b47084885c07408488b8080010000c3");
        for (uint32_t i = 0; i < 3; ++i) {
            Call(kEncoderCalls + 0x20 * i, kDetiler);
        }
        Put(kDetiler, "554889e54157415641554154534883e4e04881ec800100004c8b3d000000004885ff498b0748898424400100"
                      "00b80000d3800f84900000004989f44885f60f84800000004989d64885d2");
        Resolution();
        Lzcnt();
        WriteMenuCode(kMenu, {[this](size_t at, std::string_view hex) { Put(at, hex); },
                              [this](size_t at, uint32_t value) {
                                  std::string word;
                                  AppendLe(word, value);
                                  bytes_.replace(at, word.size(), word);
                              }});
        for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
            const std::vector<uint8_t> code = CheatCode("CUSA10602-1.04", CheatSite(site)).bytes;
            bytes_.replace(CheatAt(site), code.size(), reinterpret_cast<const char*>(code.data()), code.size());
        }
        for (const CheatSite site : {CHEAT_SITE_TERMINAL, CHEAT_SITE_ACTIVE_UNIT}) { // each leads to a variable in the image
            const uint32_t at = CheatAt(site) + uint32_t(CheatCode("CUSA10602-1.04", site).site);
            std::string displacement;
            AppendLe(displacement, (site == CHEAT_SITE_TERMINAL ? 0x100u : 0x108u) - (at + 4));
            bytes_.replace(at, displacement.size(), displacement);
        }
        const std::vector<uint8_t> wide = MakeWideBlob("CUSA10602-1.04").bytes;
        if (wide.size() > kWideEnd - kWide) {
            throw std::logic_error("no room for the code of the wide pictures");
        }
        bytes_.replace(kWide, wide.size(), reinterpret_cast<const char*>(wide.data()), wide.size());
    }
    static constexpr uint32_t CheatAt(int site) { return kCheats + 0x80 * uint32_t(site); }

    void Put(size_t at, std::string_view hex) {
        const std::vector<uint8_t> code = FromHex(hex);
        bytes_.replace(at, code.size(), reinterpret_cast<const char*>(code.data()), code.size());
    }
    void Call(uint32_t at, uint32_t target) {
        std::string code = "\xE8";
        AppendLe(code, target - (at + 5));
        bytes_.replace(at, code.size(), code);
    }
    void Copy(size_t from, size_t to, size_t length) { bytes_.replace(to, length, bytes_.substr(from, length)); }
    void Scene(uint32_t at) {
        Put(at, "488d05000000008b40344185871000000075104889df");
        Call(at + kPollCall - kScene, kPoll);
        Put(at + kPollCall - kScene + 5, "84c00f84000100000fb74316");
    }
    const std::string& bytes() const { return bytes_; }

private:
    void Resolution() {
        const std::span<const TsrResolutionSite> sites = SupportedBuilds().front().resolution_sites;
        uint32_t base = kResolution, first = sites.front().offset, last = first;
        for (const TsrResolutionSite& site : sites) {
            if (site.offset - last > 0x40) {
                base += 0x100;
                first = site.offset;
            }
            last = site.offset;
            std::string code(reinterpret_cast<const char*>(site.opcode), site.opcode_length);
            AppendLe(code, site.value);
            bytes_.replace(base + site.offset - first, code.size(), code);
        }
    }
    void Lzcnt() {
        const LzcntBuild& known = *std::find_if(std::begin(lzcnt_builds), std::end(lzcnt_builds),
                                                [](const LzcntBuild& build) { return std::string_view(build.build) == "CUSA10602-1.04"; });
        size_t at = kLzcnt;
        for (size_t i = 0; i < known.count; ++i) {
            bytes_.replace(at, known.shapes[i].length, reinterpret_cast<const char*>(known.shapes[i].bytes), known.shapes[i].length);
            bytes_.replace(at + known.shapes[i].length, 2, "\x90\x90");
            at += known.shapes[i].length + 2;
        }
    }

    std::string bytes_;
};

using CodeChange = std::function<void(FeatureCode& code)>;

// The made-up executable of the edition; `change` alters the code the features look for.
inline Spec EditionSpec(const CodeChange& change = {}) {
    Spec spec = MakeSpec("the made-up edition", kSdk, false);
    FeatureCode code(PartOf(spec, kLoad).bytes);
    if (change) {
        change(code);
    }
    PartOf(spec, kLoad).bytes = code.bytes();
    PartOf(spec, kLoad).memory = FeatureCode::kSize;
    const std::string names("ROBO%s.CPK\0ROBO_PATCH2%s.CPK\0", 29);
    PartOf(spec, kLoad, 1).bytes.replace(0x70, names.size(), names);
    return spec;
}
inline std::string EditionEboot(const CodeChange& change = {}) { return Pack(EditionSpec(change)).file; }

inline Files EditionModules() {
    Files files;
    for (const char* module : kBundledModules) {
        files[std::string("sce_module/") + module] = Pack(MakeSpec(std::string("the edition's ") + module, kSdk, true)).file;
    }
    return files;
}

// ---------------------------------------------------------------- the edition ---

// Texts and interface in every archive, as the known regional and update archives have them; one language has the voices.
inline std::string EditionArchive(const std::string& name) {
    std::vector<const char*> entries{"FMS/ScriptText.fms", "FMS/SysMsg.fms", "GUI/Interface.ftx", "GUI/Interface.mbs"};
    if (!Has(name, "PATCH2")) {
        entries.insert(entries.end(), {"GUI/Title.ftx", "GUI/Title.mbs", "Manual/Manual00.ftx", "Other/Font.ttf"});
    }
    if (name == "ROBO_CN.CPK") {
        entries.insert(entries.end(), {"Sound/voice.acb", "Sound/voice.awb"});
    }
    std::vector<std::pair<std::string, std::string>> contents;
    for (const char* entry : entries) {
        contents.emplace_back(entry, "made-up " + std::string(entry) + " of " + name);
    }
    return Cpk(contents);
}

inline Files EditionGame(const CodeChange& change = {}) {
    Files files = Overlay(LabGame(LabBuild(kAsia100)), EditionModules());
    for (const ReportedFile& archive : kReportedArchives) {
        files[archive.name] = EditionArchive(archive.name);
    }
    files["eboot.bin"] = EditionEboot(change);
    files["sce_sys/param.sfo"] = AsiaSfo();
    return files;
}
inline const Files& TheEdition() {
    static const Files files = EditionGame();
    return files;
}

// The nine made-up builds and, as if it had been validated, the edition as a tenth.
class EditionTable {
public:
    EditionTable() : builds_(Labs().begin(), Labs().end()) {
        static constexpr PackageLayer kLayers[] = {{"01.00", "01.02", false}};
        static constexpr const char* kExtra[] = {"ROBO_TW.CPK", "ROBO_KO.CPK", "ROBO_PATCH2_CN.CPK", "ROBO_PATCH2_KO.CPK", "ROBO_PATCH2_TW.CPK"};
        const std::string eboot = EditionEboot();
        eboot_ = Sha256(eboot);
        eboot_canonical_ = Canonical(eboot);
        const Files modules = EditionModules();
        for (size_t i = 0; i < std::size(kBundledModules); ++i) {
            const std::string& file = modules.at(std::string("sce_module/") + kBundledModules[i]);
            hashes_[i] = Sha256(file);
            canonical_[i] = Canonical(file);
            module_hashes_[i] = hashes_[i].c_str();
            module_canonical_[i] = canonical_[i].c_str();
        }
        GameBuild build = LabBuild(kAsia100);
        build.edition = "v1.02";
        build.folder = kAsia102;
        build.label = "CUSA18093 1.00 Asia v1.02";
        build.layers = kLayers;
        build.eboot_sha256 = eboot_.c_str();
        build.eboot_canonical_sha256 = eboot_canonical_.c_str();
        build.alternate_eboots = {};
        build.alternate_canonical_sha256 = {};
        build.extra_files = kExtra;
        build.modules = module_hashes_;
        build.module_canonical_sha256 = module_canonical_;
        build.resolution_sites = {};
        builds_.push_back(build);
    }
    EditionTable(const EditionTable&) = delete;
    EditionTable& operator=(const EditionTable&) = delete;
    std::span<const GameBuild> builds() const { return builds_; }

private:
    std::string eboot_, eboot_canonical_, hashes_[std::size(kBundledModules)], canonical_[std::size(kBundledModules)];
    const char *module_hashes_[std::size(kBundledModules)] = {}, *module_canonical_[std::size(kBundledModules)] = {};
    std::vector<GameBuild> builds_;
};
inline std::span<const GameBuild> WithEdition() {
    static const EditionTable table;
    return table.builds();
}

// -------------------------------------------------------------- the diagnosis ---

// A game that exists only in memory. `sizes` replaces the size a file is listed with.
class MemorySource final : public GameSource {
public:
    explicit MemorySource(fixture::Files files, std::map<std::string, uint64_t> sizes = {}, std::string kind = "game folder")
        : files_(std::move(files)), sizes_(std::move(sizes)), kind_(std::move(kind)) {}

    std::string Kind() const override { return kind_; }
    std::vector<SourceEntry> Files() const override {
        std::vector<SourceEntry> entries;
        for (const auto& [name, contents] : files_) {
            const auto listed = sizes_.find(name);
            entries.push_back({name, listed == sizes_.end() ? contents.size() : listed->second});
        }
        return entries;
    }
    bool Read(const std::string& path, uint64_t max_bytes, std::vector<uint8_t>& out) const override {
        const auto file = files_.find(path);
        out.clear();
        if (file == files_.end() || file->second.size() > max_bytes) {
            return false;
        }
        out.assign(file->second.begin(), file->second.end());
        return true;
    }
    bool ReadRange(const std::string& path, uint64_t offset, size_t length, std::vector<uint8_t>& out) const override {
        const auto file = files_.find(path);
        out.clear();
        if (file == files_.end() || offset > file->second.size() || length > file->second.size() - offset) {
            return false;
        }
        const auto begin = file->second.begin() + std::ptrdiff_t(offset);
        out.assign(begin, begin + std::ptrdiff_t(length));
        return true;
    }

private:
    fixture::Files files_;
    std::map<std::string, uint64_t> sizes_;
    std::string kind_;
};

inline UnsupportedReport Diagnose(const Files& files, std::span<const GameBuild> builds = Labs()) {
    return DiagnoseUnsupportedBuild(MemorySource(files), files.at("sce_sys/param.sfo"), builds);
}
inline BuildSurvey SurveyOf(const GameSource& source, const std::string& sfo, std::span<const GameBuild> builds = Labs()) {
    return SurveyBuild(source, sfo, ReadExecutables(source, sfo, builds), builds);
}
inline BuildSurvey SurveyOf(const Files& files, std::span<const GameBuild> builds = Labs()) {
    return SurveyOf(MemorySource(files), files.at("sce_sys/param.sfo"), builds);
}

inline const FeatureSurvey& FeatureOf(const BuildSurvey& survey, std::string_view name) {
    const FeatureSurvey* feature = survey.Find(name);
    if (!feature) {
        throw std::runtime_error("the survey lacks " + std::string(name));
    }
    return *feature;
}
inline void Tell(const FeatureSurvey& feature) {
    std::printf("  %s: %s: %s\n", feature.name, SurveyStateName(feature.state), feature.reason.c_str());
    for (const std::string& detail : feature.details) {
        std::printf("    %s\n", detail.c_str());
    }
}
inline bool Is(const FeatureSurvey& feature, SurveyState state) {
    if (feature.state != state) {
        std::printf("%s is %s instead of %s\n", feature.name, SurveyStateName(feature.state), SurveyStateName(state));
        Tell(feature);
    }
    return feature.state == state;
}
inline bool Is(const BuildSurvey& survey, std::string_view name, SurveyState state) { return Is(FeatureOf(survey, name), state); }
inline bool Because(const FeatureSurvey& feature, std::string_view reason) {
    if (feature.reason != reason) {
        std::printf("%s gives another reason\n  expected: %s\n  received: %s\n", feature.name, std::string(reason).c_str(), feature.reason.c_str());
        Tell(feature);
    }
    return feature.reason == reason;
}
inline bool BeginsWith(const FeatureSurvey& feature, std::string_view reason) {
    const bool begins = feature.reason.starts_with(reason);
    return begins || Because(feature, std::string(reason) + "...");
}

// ---------------------------------------------------------------- real files ---

inline constexpr char kNotHere[] =
    "no file of the real CUSA18093 VERSION 01.02 is on this system, so everything about it stays unproven "
    "(TSR_TEST_ASIA_102 can name an extracted folder of it, which is only read)";

// Runs the check on the real edition where the player has it.
inline void OnRealEdition(void (*check)(const GameSource& source, const std::string& sfo)) {
    const char* named = std::getenv("TSR_TEST_ASIA_102");
    if (!named || !*named) {
        Skip(kNotHere);
        return;
    }
    const fs::path folder = PathFromUtf8(named);
    const std::string sfo = fixture::Read(folder / "sce_sys" / "param.sfo");
    CHECK(EditionOfSfo(sfo) != nullptr);
    check(*OpenFolderSource(folder), sfo);
}

} // namespace edition
