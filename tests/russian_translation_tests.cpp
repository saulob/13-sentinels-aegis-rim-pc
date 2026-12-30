// The real Russian translation package over the real European game, both only read. Neither comes with the project:
// TSR_TEST_MOD_PACKAGE names the package and TSR_TEST_GAMES the folder of prepared games; without them the scenarios are
// skipped and say so.
#include "mod_lab.h"

#include <cstring>
#include <set>
#include <tuple>

#include "build_diagnostics.h"
#include "controller_prompts.h"
#include "executable_identity.h"
#include "mods/mod_prompts.h"
#include "pkg_extract.h"
#include "source_stream.h"
#include "tsr_launcher.h"
#include "tsr_mods.h"

using namespace lab;

namespace {

constexpr uint64_t kPackageSize = 619446272;
constexpr char kPackageSha256[] = "28c4c796e451c40dba5f53a99092e7b19ea3326711b4b47066854396b093b83a";
constexpr char kExecutableSha256[] = "53cbd8a90ff3441ffb63db99919a3814d1c7818a2a474770423b046ab993fc69";
constexpr char kExecutableCanonical[] = "11c9dc548703e7c5cce5e05d7a3c76d78673290d3690d46b4c435d25c68b1354";
constexpr char kModId[] = "russian-translation";
constexpr size_t kTranslatedPaths = 73, kLetterRecords = 202;
constexpr uint64_t kTranslatedBytes = 203051672; // of the package's own files

const GameBuild& Supported(std::string_view key) {
    for (const GameBuild& build : SupportedBuilds()) {
        if (BuildKey(build) == key) {
            return build;
        }
    }
    throw std::runtime_error("no build " + std::string(key));
}
const GameBuild& Base() { return Supported("CUSA19620-1.00"); }
const GameBuild& Update() { return Supported("CUSA19620-1.01"); }

std::string LowerCase(std::string text) {
    for (char& c : text) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

// ---------------------------------------------------------- the real files ---

std::optional<fs::path> FromEnvironment(const char* name) {
    const char* value = std::getenv(name);
    return value && *value ? std::optional(PathFromUtf8(value)) : std::nullopt;
}

// A variable that names something that is not there is a mistake, never a reason to skip.
std::optional<fs::path> ThePackage() {
    const auto package = FromEnvironment("TSR_TEST_MOD_PACKAGE");
    if (!package) {
        Skip("the real Russian translation package (TSR_TEST_MOD_PACKAGE)");
        return std::nullopt;
    }
    REQUIRE(fs::is_regular_file(Long(*package)));
    return package;
}

std::optional<GameRoots> TheGames() {
    const auto given = FromEnvironment("TSR_TEST_GAMES");
    const fs::path source = PathFromUtf8(TSR_SOURCE_DIR);
    GameRoots roots;
    roots.prepared = given.value_or(source / "game" / "prepared");
    if (given) {
        REQUIRE(fs::is_directory(Long(*given)));
    }
    for (const fs::path& images : {FromEnvironment("TSR_TEST_IMAGES").value_or(fs::path()), roots.prepared.parent_path() / "image", source / "build" / "image"}) {
        if (!images.empty() && Exists(images / Base().folder / "boot.bin")) {
            roots.image = images;
            break;
        }
    }
    const std::vector<const GameBuild*> prepared = PreparedBuilds(roots);
    if (std::find(prepared.begin(), prepared.end(), &Base()) == prepared.end()) {
        Skip(std::string("the real installed game ") + Base().label + " (TSR_TEST_GAMES)");
        return std::nullopt;
    }
    return roots;
}

// Size, time and links of the real files: enough to see any write without reading gigabytes again.
struct Stamp {
    uintmax_t size = 0, links = 0;
    fs::file_time_type modified;
    bool operator==(const Stamp&) const = default;
};
using Stamps = std::map<std::string, Stamp>;

Stamps StampsOf(const fs::path& path) {
    Stamps stamps;
    const auto add = [&](const fs::path& file) {
        stamps[Utf8(file)] = {fs::file_size(Long(file)), fs::hard_link_count(Long(file)), fs::last_write_time(Long(file))};
    };
    if (fs::is_regular_file(Long(path))) {
        add(path);
        return stamps;
    }
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(Long(path))) {
        if (entry.is_regular_file()) {
            add(entry.path());
        }
    }
    return stamps;
}

// The translation installed once for every scenario, in a user folder of its own.
class Installed {
public:
    Installed(const fs::path& package, const GameRoots& games) : package_file(package), roots(games) {
        before = Now();
        ImportHooks hooks;
        hooks.phase = [&](const char* text) { phases.push_back(text); };
        result = ImportMod(InstallSource::kPackage, package, roots, mods(), hooks);
        for (const std::string& line : result.log) {
            std::printf("  %s\n", line.c_str());
        }
        installed = ListMods(mods());
    }
    fs::path mods() const { return temp.path() / "user" / kModsFolder; }
    const InstalledMod& mod() const {
        const InstalledMod* found = FindMod(installed, kModId);
        if (!found) {
            throw std::runtime_error("the translation is not installed: " + DescribeImport(result).text);
        }
        return *found;
    }
    // The mod's file for a path in a build, read once; the port reads the one on the disk every time.
    const std::string& FileFor(const std::string& path, const GameBuild& build) const {
        static const std::string kNone;
        for (const ModResource* resource : mod().manifest.ResourcesFor(build)) {
            if (resource->path == path) {
                const auto [file, unread] = files_.try_emplace(resource->file);
                if (unread) file->second = Read(mod().FileOf(*resource));
                return file->second;
            }
        }
        return kNone;
    }
    std::set<std::string> Paths(const GameBuild& build) const {
        std::set<std::string> paths;
        for (const ModResource* resource : mod().manifest.ResourcesFor(build)) {
            paths.insert(resource->path);
        }
        return paths;
    }
    std::unique_ptr<ModSession> Session(const fs::path& app0, const fs::path& image_dir, const GameBuild& build, bool enabled) const {
        const std::vector<std::string> ids = enabled ? std::vector<std::string>{kModId} : std::vector<std::string>{};
        SessionOptions options;
        options.enabled = ids;
        options.text_language = "english";
        options.image_dir = image_dir;
        return OpenModSession(mods(), app0, build, options);
    }
    Stamps Now() const {
        Stamps stamps = StampsOf(roots.prepared / Base().folder);
        stamps.merge(StampsOf(package_file));
        stamps.merge(StampsOf(roots.image / Base().folder));
        return stamps;
    }

    TempFolder temp;
    fs::path package_file;
    GameRoots roots;
    Stamps before;
    ImportResult result;
    std::vector<std::string> phases;
    std::vector<InstalledMod> installed;

private:
    mutable std::map<std::string, std::string> files_;
};
std::unique_ptr<Installed> the_installation;

const Installed* Translation() {
    if (!the_installation) {
        const auto package = ThePackage();
        const auto games = package ? TheGames() : std::nullopt;
        if (!games) {
            return nullptr;
        }
        the_installation = std::make_unique<Installed>(*package, *games);
    }
    return the_installation.get();
}

// ------------------------------------------------------------- the package ---

void IdentityOfThePackage() {
    const auto file = ThePackage();
    if (!file) {
        return;
    }
    CHECK(fs::file_size(Long(*file)) == kPackageSize);
    REQUIRE(Sha256Hex(*file) == kPackageSha256);
    Package package;
    REQUIRE(package.Open(*file).ok());
    REQUIRE(package.LoadFiles().ok());
    const auto field = [&](const char* key) { return SfoString(package.sfo(), key); };
    CHECK(field("TITLE_ID") == "CUSA19620" && field("CATEGORY") == "gp");
    CHECK(field("CONTENT_ID") == Update().content_id && package.content_id() == Update().content_id);
    CHECK(field("APP_VER") == "01.01" && field("VERSION") == "01.00");
    CHECK(Has(field("PUBTOOLINFO"), "c_date=20230308"));
    std::map<std::string, uint64_t> files;
    for (const PackageFile& inside : package.Files()) {
        files[inside.path] = inside.size;
    }
    CHECK(files["ROBO_PATCH_US.CPK"] == 601937080 && files["eboot.bin"] == 15096185);
    CHECK(std::none_of(files.begin(), files.end(), [](const auto& f) { return f.first.starts_with("sce_module") || f.first == "ROBO_US.CPK"; }));
}

// What an update of the game is asked before it is installed: this package names a known version and brings an executable
// that is nobody's.
void RefusedAsAnUpdate() {
    const auto file = ThePackage();
    if (!file) {
        return;
    }
    Package package;
    REQUIRE(package.Open(*file).ok() && package.LoadFiles().ok());
    const GameCheck named = CheckPackageIdentity(package.sfo());
    REQUIRE(named.state == GameFileState::kValid && named.build == &Update());
    CHECK(named.build->layers[named.layer].update);
    std::vector<uint8_t> executable;
    REQUIRE(package.ReadFile("eboot.bin", 64u << 20, executable).ok());
    const FileIdentity found = IdentifyExecutable(executable, named.build, "CUSA19620", SupportedBuilds());
    CHECK(found.kind == FileKind::kUnknown && !found.accepted() && !found.build);
    CHECK(found.sha256 == kExecutableSha256 && found.canonical_sha256 == kExecutableCanonical);
    CHECK(CheckExecutable(found, Update()).state != GameFileState::kValid);
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(!IsBuildExecutable(build, found.sha256) && !IsBuildCanonical(build, found.canonical_sha256));
    }

    // Its only difference is the letters: with the game's own ones back it is the official update's executable.
    const auto games = TheGames();
    if (!games) {
        return;
    }
    const std::vector<std::vector<uint8_t>> pages = ReadGlyphPages(BuildPaths(*games, Base()).image_dir, Base());
    REQUIRE(pages.size() == GlyphFonts().size());
    SelfImage image = ReadSelf(executable);
    REQUIRE(image.state == SelfState::kWhole);
    size_t changed = 0;
    for (size_t font = 0; font < pages.size(); ++font) {
        const uint64_t address = GlyphPageAddress(Update(), font).value();
        const auto holds = [&](const ProgramHeader& p) { return p.type == 1 && address >= p.vaddr && address - p.vaddr + kGlyphPageSize <= p.filesz; };
        const auto segment = std::find_if(image.headers.begin(), image.headers.end(), holds);
        REQUIRE(segment != image.headers.end());
        const std::span<uint8_t> page(image.elf.data() + segment->offset + (address - segment->vaddr), kGlyphPageSize);
        changed += ChangedGlyphs(font, pages[font], page).size();
        std::copy(pages[font].begin(), pages[font].end(), page.begin());
    }
    CHECK(changed == kLetterRecords);
    CHECK(CanonicalIdentityOf(executable, image).sha256 == Update().eboot_canonical_sha256);
}

// --------------------------------------------------------- the installation ---

void InstallsOverTheRealGame() {
    const Installed* real = Translation();
    if (!real) {
        return;
    }
    const ImportResult& result = real->result;
    REQUIRE(result.status == ImportStatus::kInstalled);
    CHECK(result.id == kModId && result.name == "Russian translation" && result.language_name == "Russian" && result.version == "2023-03-08");
    CHECK(result.made_for == Update().label && result.region == "Europe");
    CHECK(result.builds == (std::vector<std::string>{Base().label, Update().label}));
    CHECK(!real->phases.empty());

    const ModManifest& manifest = real->mod().manifest;
    CHECK(manifest.type == ModType::kTranslation && manifest.language == "ru" && manifest.replaces_language == "english");
    CHECK(manifest.builds == (std::vector<std::string>{"CUSA19620-1.00", "CUSA19620-1.01"}));
    CHECK(manifest.glyphs.size() == kLetterRecords);
    CHECK(real->Paths(Base()).size() == kTranslatedPaths && real->Paths(Base()) == real->Paths(Update()));
    CHECK(manifest.resources.size() == kTranslatedPaths + 1); // fms/sysmsg.fms, numbered in two ways
    uint64_t bytes = 0;
    for (const ModResource* resource : manifest.ResourcesFor(Update())) {
        bytes += resource->size;
        CHECK(IsReplaceablePath(resource->path));
    }
    CHECK(bytes == kTranslatedBytes);
    CHECK(Records(real->FileFor(kMessages, Update())).size() == kMessages101);
    const std::vector<std::string> messages = Records(real->FileFor(kMessages, Base()));
    CHECK(messages.size() == kMessages100);
    std::vector<std::string> renumbered = Records(real->FileFor(kMessages, Update()));
    renumbered.erase(renumbered.begin() + 45);
    CHECK(messages == renumbered);

    size_t files = 0;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(Long(real->mods() / kModId))) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string type = LowerCase(Utf8(entry.path().extension()));
        CHECK(type == ".fms" || type == ".ftx" || type == ".otf" || entry.path().filename() == kManifestFile);
        ++files;
    }
    CHECK(files == manifest.resources.size() + 1);
    CHECK(CheckModFiles(real->mod()).problem.empty());
    CHECK(real->Now() == real->before);
}

// Another name, and another folder: the package is known by what is in it.
void RenamedAndInstalledAgain() {
    const Installed* real = Translation();
    if (!real) {
        return;
    }
    const auto again = [&](const fs::path& file) { return ImportMod(InstallSource::kPackage, file, real->roots, real->mods()); };
    const Stamps installed = StampsOf(real->mods() / kModId);
    CHECK(again(real->package_file).status == ImportStatus::kAlreadyInstalled);
    const TempFolder temp;
    fs::path renamed = temp.path() / PathFromUtf8("São João – обновление v9.99.pkg");
    std::error_code ec;
    fs::create_symlink(fs::absolute(real->package_file), Long(renamed), ec);
    if (ec) {
        // Windows, without the right to make symbolic links: the same file under another spelling of its name. The package is
        // never copied for this.
        std::string name = Utf8(real->package_file.filename());
        for (char& c : name) c = c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
        renamed = real->package_file.parent_path() / PathFromUtf8(name);
    }
    CHECK(again(renamed).status == ImportStatus::kAlreadyInstalled);
    CHECK(StampsOf(real->mods() / kModId) == installed);
    CHECK(ListMods(real->mods()).size() == 1 && real->Now() == real->before);
}

std::vector<fs::path> PackagesNextTo(const fs::path& package) {
    std::vector<fs::path> packages;
    for (const fs::directory_entry& entry : fs::directory_iterator(Long(package.parent_path()))) {
        if (entry.is_regular_file() && LowerCase(Utf8(entry.path().extension())) == ".pkg" && entry.path().filename() != package.filename()) {
            packages.push_back(package.parent_path() / entry.path().filename());
        }
    }
    std::sort(packages.begin(), packages.end());
    return packages;
}

// The supported build an official package installs, nullptr for any other package.
const GameBuild* OfficialBuild(Package& package, const fs::path& file) {
    std::vector<uint8_t> executable;
    if (!package.Open(file).ok() || !package.LoadFiles().ok()) {
        return nullptr;
    }
    const GameCheck named = CheckPackageIdentity(package.sfo());
    if (named.state != GameFileState::kValid || !package.ReadFile("eboot.bin", 64u << 20, executable).ok()) {
        return nullptr;
    }
    return IdentifyExecutable(executable, named.build, named.build->title_id, SupportedBuilds()).accepted() ? named.build : nullptr;
}

void OfficialPackagesAreNoTranslation() {
    const Installed* real = Translation();
    if (!real) {
        return;
    }
    const std::vector<fs::path> packages = PackagesNextTo(real->package_file);
    if (packages.empty()) {
        Skip("official packages: none next to the translation's");
        return;
    }
    size_t recognized = 0;
    for (size_t i = 0; i < packages.size(); ++i) {
        Package package;
        const GameBuild* official = OfficialBuild(package, packages[i]);
        const About about("package " + std::to_string(i + 1) + ", " + (official ? official->label : "no supported build"));
        const ImportResult result = ImportMod(InstallSource::kPackage, packages[i], real->roots, real->mods());
        const About received("what the import said", [&] { return StateOfImport(result); });
        CHECK(!result.ok());
        CHECK(ListMods(real->mods()).size() == 1);
        CHECK(!Exists(real->mods() / ".staging"));
        CHECK(!Exists(real->mods() / kModsLockFile));
        if (!official) {
            CHECK(result.status != ImportStatus::kOfficialPackage && result.status != ImportStatus::kOfficialUpdate);
            continue;
        }
        const bool update = FinishedLayer(*official).update;
        const std::string message = Told(DescribeImport(result));
        CHECK(result.status == (update ? ImportStatus::kOfficialUpdate : ImportStatus::kOfficialPackage));
        CHECK(result.made_for == official->label);
        CHECK(Has(message, official->label));
        CHECK(Has(message, update ? "Use Install update" : "Use Install game"));
        const std::vector<const GameBuild*> prepared = PreparedBuilds(real->roots);
        const bool installed = std::any_of(prepared.begin(), prepared.end(), [&](const GameBuild* build) { return SameEdition(*build, *official); });
        CHECK(Has(message, " game first.") == (update && !installed));
        ++recognized;
    }
    CHECK(recognized > 0);
}

// ------------------------------------------------------- what the game reads ---

BlockPatch PatchOf(std::span<const uint8_t> bytes) {
    std::string why;
    const auto patch = ParseBlockPatch(bytes, &why);
    if (!patch) {
        throw std::runtime_error("the icons: " + why);
    }
    return *patch;
}

// The blocks a patch puts on a texture, when it was made for exactly this one.
std::optional<std::string> WithIcons(const std::string& path, const std::string& texture, const BlockPatch& patch) {
    const uint32_t crc = Crc32(Bytes(texture));
    for (const BlockPatchTarget& target : patch.targets) {
        if (LowerCase(target.name) != path || target.size != texture.size() || target.crc_before != crc) {
            continue;
        }
        std::string painted = texture;
        for (const BlockRun& run : target.runs) {
            std::memcpy(painted.data() + run.offset, run.data.data(), run.data.size());
        }
        if (Crc32(Bytes(painted)) == target.crc_after) {
            return painted;
        }
    }
    return std::nullopt;
}

// The picture or text a path has to have, worked out without the code under test.
class Expected {
public:
    Expected(const Installed& real, const GameBuild& build)
        : real_(real), build_(build), xbox_(PatchOf(XboxPromptsPatch(build))), translated_(PatchOf(TranslatedPromptsPatch())) {}

    bool Painted(const std::string& path) const {
        return std::any_of(xbox_.targets.begin(), xbox_.targets.end(), [&](const BlockPatchTarget& t) { return t.archive == build_.regional_archive && LowerCase(t.name) == path; });
    }
    std::set<std::string> PaintedPaths() const {
        std::set<std::string> paths;
        for (const BlockPatchTarget& target : xbox_.targets) {
            if (target.archive == build_.regional_archive) {
                paths.insert(LowerCase(target.name));
            }
        }
        return paths;
    }
    // `original` is the same for a path at every call.
    const std::string& Of(const std::string& path, const std::string& original, bool russian, bool xbox) const {
        const std::string& translated = russian ? real_.FileFor(path, build_) : kNone;
        const std::string& shown = translated.empty() ? original : translated;
        if (!xbox || !Painted(path)) {
            return shown;
        }
        const auto [found, unknown] = painted_.try_emplace({path, russian});
        if (unknown) found->second = WithBoth(path, original, translated);
        return found->second;
    }

private:
    std::string WithBoth(const std::string& path, const std::string& original, const std::string& translated) const {
        const std::optional<std::string> game = WithIcons(path, original, xbox_);
        if (!game) {
            throw std::runtime_error("no icons for the game's own " + path);
        }
        if (translated.empty()) {
            return *game;
        }
        if (auto painted = WithIcons(path, translated, translated_)) {
            return *painted;
        }
        // The translation left the picture under every icon alone.
        std::string painted = translated;
        for (size_t at = 0; at < painted.size(); ++at) {
            if ((*game)[at] != original[at]) {
                CHECK(translated[at] == original[at]);
                painted[at] = (*game)[at];
            }
        }
        return painted;
    }

    static inline const std::string kNone;
    mutable std::map<std::pair<std::string, bool>, std::string> painted_;
    const Installed& real_;
    const GameBuild& build_;
    BlockPatch xbox_, translated_;
};

// The stored bytes of an archive's entries, as they are copied into a smaller archive.
using StoredBytes = std::function<std::string(const CpkEntry& entry)>;

std::vector<ArchiveEntry> Copied(const CpkArchive& archive, const std::set<std::string>& paths, const StoredBytes& read) {
    std::vector<ArchiveEntry> entries;
    for (const CpkEntry& entry : archive.entries()) {
        if (paths.contains(LowerCase(entry.path))) {
            entries.push_back({entry.path, read(entry), entry.compressed(), entry.extract_size});
        }
    }
    return entries;
}

StoredBytes FromFile(const fs::path& file) {
    const auto in = std::make_shared<std::ifstream>(Long(file), std::ios::binary);
    return [in](const CpkEntry& entry) {
        std::string bytes(entry.size, '\0');
        in->seekg(std::streamoff(entry.offset));
        if (!in->read(bytes.data(), std::streamsize(bytes.size()))) {
            throw std::runtime_error("cannot read " + entry.path);
        }
        return bytes;
    };
}

void ReadFromTheRealArchives() {
    const Installed* real = Translation();
    if (!real) {
        return;
    }
    const GamePaths paths = BuildPaths(real->roots, Base());
    const auto session = real->Session(paths.app0, paths.image_dir, Base(), true);
    CHECK(session->read_again == 0); // checked when it was installed
    REQUIRE(Ids(session->plan) == std::vector<std::string>{kModId});
    CHECK(session->plan.translation && session->language->key == "english");
    SeenGame seen(*session, Base());
    REQUIRE(seen.error.empty() && session->game.archives().size() == 1);
    CHECK(seen.overlay.notes.empty() && seen.overlay.glyphs.size() == kLetterRecords);

    const LanguageArchive& archive = session->game.archives().front();
    const bool xbox = !archive.patched.empty();
    const Expected expected(*real, Base());
    const std::set<std::string> replaced = real->Paths(Base());
    size_t translated = 0, untouched = 0;
    for (const CpkEntry& own : archive.installed.entries()) {
        const CpkEntry* shown = seen.at(0).archive().Find(own.path);
        const std::string path = LowerCase(own.path);
        if (!replaced.contains(path)) {
            untouched += shown && shown->offset == own.offset && shown->size == own.size && shown->extract_size == own.extract_size && shown->id == own.id;
            continue;
        }
        const About about(path);
        const CpkEntry* original = archive.original.Find(own.path);
        const std::string game = xbox && expected.Painted(path) ? Text(archive.original.Read(*original)) : std::string();
        CHECK(shown && seen.EntryOf(0, path) == expected.Of(path, game, true, xbox));
        ++translated;
    }
    CHECK(translated == kTranslatedPaths && untouched + translated == archive.installed.entries().size());
    CHECK(real->Now() == real->before);
}

// The real entries the translation and the icons share, in an archive small enough to be patched again and again.
class SmallGame {
public:
    SmallGame(const Installed& real, const GameBuild& build, const std::set<std::string>& paths) : app0(temp.path() / "app0") {
        const fs::path main = BuildPaths(real.roots, Base()).app0 / build.regional_archive;
        CpkArchive archive;
        std::string why;
        if (!archive.OpenOriginal(main, &why)) {
            throw std::runtime_error("the real archive: " + why);
        }
        Write(app0 / build.regional_archive, Archive(Copied(archive, paths, FromFile(main))));
        for (const std::string& path : paths) {
            if (const CpkEntry* entry = archive.Find(path)) {
                originals[path] = Text(archive.Read(*entry));
            }
        }
    }

    TempFolder temp;
    fs::path app0;
    Files originals; // by path, unpacked
};

void IconsAndTranslationInEveryOrder() {
    const Installed* real = Translation();
    if (!real) {
        return;
    }
    const Expected expected(*real, Base());
    const std::set<std::string> translated = real->Paths(Base()), painted = expected.PaintedPaths();
    std::set<std::string> paths = translated, both;
    paths.insert(painted.begin(), painted.end());
    std::set_intersection(translated.begin(), translated.end(), painted.begin(), painted.end(), std::inserter(both, both.end()));
    CHECK(!both.empty() && both.contains(kButtons));
    const SmallGame game(*real, Base(), paths);
    REQUIRE(game.originals.size() == paths.size());
    const fs::path archive = game.app0 / Base().regional_archive, image_dir = BuildPaths(real->roots, Base()).image_dir;
    const std::string as_installed = Sha256Hex(archive);
    const BlockPatch icons = PatchForArchive(PatchOf(XboxPromptsPatch(Base())), archive);

    struct State {
        bool russian, xbox;
    };
    // Every switch of one of the two, in both directions and with the other on and off.
    constexpr State kWalk[] = {{false, false}, {true, false}, {true, true}, {false, true}, {false, false}, {false, true}, {true, true}, {true, false}, {false, false}};
    bool xbox = false;
    for (const State& state : kWalk) {
        const About about(std::string(state.russian ? "Russian" : "English") + (state.xbox ? " with Xbox icons" : " with PlayStation icons"));
        if (state.xbox != xbox) {
            const PatchResult switched = state.xbox ? ApplyBlockPatch(archive, icons) : RevertBlockPatch(archive);
            REQUIRE(switched.ok);
            xbox = state.xbox;
        }
        const auto session = real->Session(game.app0, image_dir, Base(), state.russian);
        CHECK(session->plan.skipped.empty() && session->plan.applied.size() == size_t(state.russian));
        std::string seen_error;
        if (!state.russian) {
            REQUIRE(session->game.Open(game.app0, Base(), *LanguageNamed(Base(), "english"), &seen_error));
        }
        const SeenGame seen(*session, Base());
        REQUIRE(seen.error.empty());
        CHECK(seen.overlay.notes.empty() && seen.overlay.painted == (state.russian && state.xbox ? both.size() : 0));
        for (const std::string& path : paths) {
            const About entry(path);
            CHECK(seen.Entry(path) == expected.Of(path, game.originals.at(path), state.russian, state.xbox));
        }
    }
    CHECK(Sha256Hex(archive) == as_installed && !Exists(UndoPath(archive)));
    CHECK(real->Now() == real->before);
}

// 1.01 has its own numbering of the messages and a second archive over the first.
void OverTheOfficialUpdate() {
    const Installed* real = Translation();
    if (!real) {
        return;
    }
    const fs::path image_dir = BuildPaths(real->roots, Update()).image_dir;
    Package package;
    const std::vector<fs::path> packages = PackagesNextTo(real->package_file);
    const auto update = std::find_if(packages.begin(), packages.end(), [&](const fs::path& file) {
        Package candidate;
        return OfficialBuild(candidate, file) == &Update();
    });
    if (update == packages.end() || !Exists(image_dir / "boot.bin")) {
        Skip(std::string("the official ") + Update().label + " package next to the translation's, and its boot image");
        return;
    }
    REQUIRE(package.Open(*update).ok() && package.LoadFiles().ok());
    constexpr char kPatchArchive[] = "ROBO_PATCH_US.CPK";
    const std::unique_ptr<GameSource> source = OpenPackageSource(package);
    uint64_t size = 0;
    for (const PackageFile& file : package.Files()) {
        size = file.path == kPatchArchive ? file.size : size;
    }
    SourceStreamBuffer buffer(*source, kPatchArchive, size);
    std::istream stream(&buffer);
    CpkArchive official;
    REQUIRE(official.OpenStream(stream));
    const std::set<std::string> paths = real->Paths(Update());
    const SmallGame game(*real, Update(), paths);
    const std::vector<ArchiveEntry> newer = Copied(official, paths, [&](const CpkEntry& entry) {
        std::vector<uint8_t> bytes;
        if (!source->ReadRange(kPatchArchive, entry.offset, entry.size, bytes)) {
            throw std::runtime_error("cannot read " + entry.path);
        }
        return Text(bytes);
    });
    REQUIRE(!newer.empty());
    Write(game.app0 / kPatchArchive, Archive(newer));

    const auto session = real->Session(game.app0, image_dir, Update(), true);
    REQUIRE(session->plan.skipped.empty() && session->plan.translation);
    REQUIRE(session->game.archives().size() == 2);
    const SeenGame seen(*session, Update());
    REQUIRE(seen.error.empty() && seen.overlay.archives.size() == 2);
    for (const std::string& path : paths) {
        const About about(path);
        const std::string mine = real->FileFor(path, Update());
        CHECK(seen.Entry(path) == mine);
        if (path.ends_with(".fms")) {
            const LanguageArchives::Entry own = session->game.Find(path);
            const std::vector<std::string> theirs = Records(Text(own.archive->original.Read(*own.entry))), ours = Records(mine);
            CHECK(theirs.size() == ours.size() && !FirstFormatMismatch(theirs, ours));
        }
    }
}

// ----------------------------------------------------------- the game's start ---

struct Registered {
    std::string guest;
    uint64_t length = 0;
    std::vector<std::tuple<uint64_t, uint64_t, std::string>> files;
    size_t tables = 0;
    bool operator==(const Registered&) const = default;
};
std::vector<Registered> registered;
int Register(const char* guest, uint64_t length, const RuntimeFilePatch* patches, size_t count) {
    Registered& archive = registered.emplace_back(Registered{guest, length, {}, 0});
    for (size_t i = 0; i < count; ++i) {
        if (patches[i].file) {
            archive.files.emplace_back(patches[i].offset, patches[i].size, patches[i].file);
        } else {
            ++archive.tables;
        }
    }
    return 0;
}
void Clear() { registered.clear(); }

std::vector<unsigned char> MemoryOf(const fs::path& boot) {
    const std::string file = Read(boot);
    uint64_t size = 0;
    if (file.size() < 16 || !file.starts_with("TSRBOOT1")) {
        throw std::runtime_error("no boot image");
    }
    std::memcpy(&size, file.data() + 8, sizeof(size));
    return {file.end() - std::ptrdiff_t(size), file.end()};
}

void StartsWithoutTheLauncher() {
    const Installed* real = Translation();
    if (!real) {
        return;
    }
    const GamePaths paths = BuildPaths(real->roots, Base());
    const std::vector<unsigned char> own = MemoryOf(paths.image_dir / "boot.bin");
    const fs::path ini = real->mods().parent_path() / "tsr.ini";
    const std::string settings_file = Utf8(ini), app0 = Utf8(paths.app0), image_dir = Utf8(paths.image_dir);
    std::optional<std::vector<Registered>> first;
    std::vector<unsigned char> image;
    const auto start = [&] {
        image = own;
        registered.clear();
        const TsrModsStart run{settings_file.c_str(), app0.c_str(), image_dir.c_str(), image.data(), image.size(), Register, Clear};
        return tsr_mods_start(&run);
    };
    LauncherSettings settings(ini);
    for (const char* buttons : {"0", "1", "0"}) {
        const About about(std::string("Japanese Menu Buttons ") + buttons);
        REQUIRE(settings.SaveNow({{"launcher", "0"}, {kEnabledModsKey, kModId}, {kJapaneseMenuButtonsKey, buttons}}));
        CHECK(start() == LanguageNamed(Base(), "english")->ps4_id);
        CHECK(tsr_japanese_menu_buttons(settings_file.c_str()) == (buttons[0] == '1'));
        REQUIRE(registered.size() == 1);
        CHECK(registered[0].guest == "/app0/ROBO_US.CPK" && registered[0].tables > 0);
        CHECK(!first || *first == registered);
        first = registered;

        std::vector<bool> letters(own.size());
        for (const GlyphRecord& glyph : real->mod().manifest.glyphs) {
            const size_t at = size_t(*GlyphPageAddress(Base(), glyph.font)) + size_t(glyph.code) * kGlyphRecordSize;
            CHECK(std::equal(glyph.data.begin(), glyph.data.end(), image.begin() + std::ptrdiff_t(at)));
            std::fill_n(letters.begin() + std::ptrdiff_t(at), kGlyphRecordSize, true);
        }
        size_t elsewhere = 0;
        for (size_t at = 0; at < own.size(); ++at) {
            elsewhere += image[at] != own[at] && !letters[at];
        }
        CHECK(elsewhere == 0 && image != own);
    }
    REQUIRE(settings.SaveNow({{kEnabledModsKey, ""}}));
    CHECK(start() == -1 && registered.empty() && image == own);
    CHECK(real->Now() == real->before);
}

void RemovedAgain() {
    const Installed* real = Translation();
    if (!real) {
        return;
    }
    installfs::FsError error;
    CHECK(RemoveMod(real->mods(), kModId, error));
    CHECK(ListMods(real->mods()).empty() && !Exists(real->mods() / kModId) && !Exists(real->mods() / ".removed"));
    const GamePaths paths = BuildPaths(real->roots, Base());
    const auto session = real->Session(paths.app0, paths.image_dir, Base(), true);
    CHECK(session->plan.applied.empty() && session->plan.skipped.size() == 1);
    CHECK(real->Now() == real->before);
}

constexpr Scenario kScenarios[] = {
    {1, "the package: size, SHA-256, param.sfo and what is in it", IdentityOfThePackage},
    {16, "why it is no game update: a known version with an executable that is no build's, different in its letters alone", RefusedAsAnUpdate},
    {21, "installed over the real game: what is taken and what is not", InstallsOverTheRealGame},
    {25, "installed again, and under another name", RenamedAndInstalledAgain},
    {19, "official packages are not taken for a translation", OfficialPackagesAreNoTranslation},
    {67, "the real archives with the translation: its files, and every other entry where it was", ReadFromTheRealArchives},
    {90, "Russian and Xbox icons switched in every order", IconsAndTranslationInEveryOrder},
    {85, "over the official update 1.01", OverTheOfficialUpdate},
    {88, "the game's start without the launcher, Japanese Menu Buttons off and on", StartsWithoutTheLauncher},
    {28, "removed: the game as it was", RemovedAgain},
};

} // namespace

int main() {
    const int result = RunScenarios("russian translation", kScenarios);
    the_installation.reset();
    return result;
}
