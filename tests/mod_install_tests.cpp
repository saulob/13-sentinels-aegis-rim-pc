// Issue 2: installing, replacing and removing mods with the real importer, from made-up packages and folders. Every failure
// has to leave the game, the player's files, the chosen source and the mods installed before as they were.
#include "mod_lab.h"

#include <chrono>
#include <set>
#include <thread>

#include "executable_identity.h"
#include "install_lock.h"
#include "install_source.h"

using namespace lab;

namespace {

using Status = ImportStatus;

bool Says(const ImportResult& result, std::string_view part) {
    const InstallMessage message = DescribeImport(result);
    return Has(message.title + "\n" + message.text, part);
}

bool Is(const ImportResult& result, Status status) {
    if (result.status != status) {
        const InstallMessage message = DescribeImport(result);
        std::printf("status %d instead of %d: %s: %s\n", int(result.status), int(status), message.title.c_str(), message.text.c_str());
        for (const std::string& line : result.log) {
            std::printf("  %s\n", line.c_str());
        }
    }
    return result.status == status;
}

// Refused, cancelled or failed: nothing is another way than before.
ImportResult Unchanged(const ModPort& port, const fs::path& source, Status status, const ImportHooks& hooks = {}, InstallSource from = InstallSource::kFolder) {
    const Files mods = ReadTree(port.mods);
    const bool folder = from == InstallSource::kFolder && fs::is_directory(Long(source));
    const Snapshot original = folder ? Take(source) : Snapshot();
    const std::string package = folder || !Exists(source) ? std::string() : Read(source);
    const ImportResult result = port.Import(source, hooks, from);
    CHECK(Is(result, status));
    CHECK(!DescribeImport(result).title.empty() && !DescribeImport(result).text.empty());
    CHECK(ReadTree(port.mods) == mods);
    CHECK(folder ? Take(source) == original : !Exists(source) || Read(source) == package);
    CHECK(port.RestIntact() && port.Clean());
    return result;
}
ImportResult Refused(const ModPort& port, const Files& files, Status status) {
    static int number = 0;
    return Unchanged(port, port.port.Source("refused " + std::to_string(++number), files), status);
}

InstalledMod OnlyMod(const ModPort& port) {
    const std::vector<InstalledMod> mods = ListMods(port.mods);
    REQUIRE(mods.size() == 1);
    REQUIRE(mods[0].usable());
    return mods[0];
}

// The translation is there, whole, and the game would use it.
void Installed(const ModPort& port, const ImportResult& result) {
    REQUIRE(result.ok());
    const InstalledMod mod = OnlyMod(port);
    CHECK(mod.id == result.id && mod.manifest.type == ModType::kTranslation && mod.manifest.replaces_language == "english");
    CHECK(CheckModFiles(mod).problem.empty());
    const auto session = port.Session({mod.id});
    REQUIRE(session->plan.translation != nullptr);
    CHECK(session->read_again == 0); // what the import verified is not read again
    const SeenGame seen(*session, Build("CUSA19620-1.00"));
    CHECK(seen.error.empty());
    std::vector<std::string> messages = Messages("Synthetic");
    CHECK(Records(seen.Entry(kMessages)) == messages);
    CHECK(Records(seen.Entry(kTips)) == Tips("Synthetic"));
    CHECK(seen.Entry(kStory) == Table(Story("English")) && seen.Entry(kLetters) == Texture("more letters") && seen.Entry(kFontFile) == FontFile("translation"));
    CHECK(seen.Entry(kButtons) == Texture("buttons") && seen.Entry("script/start.bin") == "code of the game");
    CHECK(port.RestIntact() && port.Clean());
}

// ---------------------------------------------------------------- packages ---

void PackageAndFolder() {
    const Files package = TranslationPackage();
    std::vector<std::string> manifests;
    // The name says nothing: the same package under any other one is the same mod.
    for (const char* name : {"russian.pkg", "update (1).PKG", "\xE7\xBF\xBB\xE8\xAF\x91 \xD0\xBF.pkg", "game.bin"}) {
        const About about(name);
        const ModPort port;
        const ImportResult result = port.ImportPackage(PathFromUtf8(name), package);
        CHECK(Is(result, Status::kInstalled));
        Installed(port, result);
        CHECK(result.made_for == Build("CUSA19620-1.01").label && result.region == "Europe" && result.version == "2025-01-02");
        CHECK((result.builds == std::vector<std::string>{Build("CUSA19620-1.00").label, Build("CUSA19620-1.01").label}));
        CHECK(result.files == 5 && Says(result, "CUSA19620 1.00 Europe"));
        manifests.push_back(Read(port.mods / result.id / kManifestFile));
    }
    const ModPort port;
    const ImportResult result = port.ImportFiles("extracted folder", package);
    Installed(port, result);
    manifests.push_back(Read(port.mods / result.id / kManifestFile));
    CHECK(std::set<std::string>(manifests.begin(), manifests.end()).size() == 1);

    // What it replaces is written down with the hash of the game's own file.
    const InstalledMod mod = OnlyMod(port);
    const std::string key = "CUSA19620-1.00";
    for (const ModResource* resource : mod.manifest.ResourcesFor(Build(key))) {
        const auto source = std::find_if(resource->sources.begin(), resource->sources.end(), [&](const auto& s) { return s.first == key; });
        REQUIRE(source != resource->sources.end());
        const std::string own = resource->path == kMessages ? Table(Messages("English")) : resource->path == kTips ? Table(Tips("English"))
                                : resource->path == kLetters ? Texture("letters") : FontFile("game");
        CHECK(source->second == Sha256(own));
    }
    CHECK(mod.manifest.ResourcesFor(Build(key)).size() == 4 && mod.manifest.ResourcesFor(Build("CUSA19620-1.01")).size() == 4);
    // Nothing of the package that is no text, texture or font is in the mod.
    for (const auto& [name, contents] : ReadTree(port.mods / mod.id)) {
        CHECK(name == kManifestFile || (name.starts_with("resources/") && (name.ends_with(".fms") || name.ends_with(".ftx") || name.ends_with(".otf"))));
        CHECK(!Has(contents, "made-up eboot.bin") && !Has(contents, "made-up module"));
    }
}

// The Japanese updates have a .plt file next to archives without a language in their names.
void JapaneseUpdates() {
    size_t archives = 0, others = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        for (const std::string& name : ArchivesOf(build)) {
            const About about(BuildKey(build) + " " + name);
            const bool is_archive = name.ends_with(".CPK");
            CHECK((LanguageOfArchive(build, name) != nullptr) == is_archive);
            (is_archive ? archives : others)++;
        }
    }
    CHECK(archives > 20 && others == 5);

    const std::vector<ArchiveEntry> entries = {{"FMS/tips.fms", Table(Tips("Synthetic"))}, {"Other/Font.ftx", Texture("more letters"), true}};
    for (const char* key : {"CUSA10602-1.03", "CUSA10602-1.04"}) {
        const ModPort port({"CUSA10602-1.00"});
        const Files package = TranslationPackage(entries, key);
        const ImportResult result = port.ImportFiles("translation", package);
        const About about(std::string("a translation over ") + key, [&] { return StateOfImport(result); });
        CHECK(package.contains("sce_discmap_patch.plt"));
        REQUIRE(result.status == Status::kInstalled);
        CHECK(result.made_for == Build(key).label);
        const InstalledMod mod = OnlyMod(port);
        CHECK(mod.manifest.replaces_language == "japanese" && mod.manifest.resources.size() == 2);
        const auto session = port.Session({mod.id}, "japanese", "CUSA10602-1.00");
        const SeenGame seen(*session, Build("CUSA10602-1.00"));
        CHECK(seen.error.empty());
        CHECK(seen.Entry(kTips) == Table(Tips("Synthetic")) && seen.Entry(kStory) == Table(Story("Japanese")));
        CHECK(port.RestIntact() && port.Clean());
        // Without the base game nothing says it is an official package or a damaged one.
        const ModPort european;
        const ImportResult other = Refused(european, package, Status::kOtherRegion);
        CHECK(Says(other, "Japan"));
    }
}

// Each kind of package the player may choose by mistake has a name of its own and the way that installs it.
void KindsOfPackages() {
    const auto told = [](Status status, const std::string& reason) {
        ImportResult result;
        result.status = status;
        result.made_for = "CUSA10602 1.04 Japan";
        result.region = "Japan";
        result.reason = reason;
        return Told(DescribeImport(result));
    };
    const std::string update = told(Status::kOfficialUpdate, ""), game = told(Status::kOfficialPackage, "");
    CHECK(Has(update, "official CUSA10602 1.04 Japan update") && Has(update, "Use Install update") && !Has(update, "Install game"));
    CHECK(Has(game, "official CUSA10602 1.04 Japan game") && Has(game, "Use Install game") && !Has(game, "Install update"));
    CHECK(Has(told(Status::kOfficialUpdate, "Install the Japan game first."), "Install the Japan game first."));
    std::set<std::string> messages;
    const Status statuses[] = {Status::kInstalled,         Status::kOfficialPackage, Status::kOfficialUpdate, Status::kOtherRegion, Status::kUnknownVersion,
                               Status::kUnknownExecutable, Status::kDamaged,         Status::kNotAMod,        Status::kWrongGame,   Status::kIncompatible};
    for (const Status status : statuses) {
        messages.insert(told(status, ""));
    }
    CHECK(messages.size() == std::size(statuses));
}

Files WithSfo(Files files, const std::string& key, const std::string& value) {
    std::vector<std::pair<std::string, std::string>> fields;
    for (const char* name : {"APP_VER", "CATEGORY", "CONTENT_ID", "PUBTOOLINFO", "TITLE", "TITLE_ID", "VERSION"}) {
        fields.emplace_back(name, key == name ? value : SfoString(files.at("sce_sys/param.sfo"), name));
    }
    files["sce_sys/param.sfo"] = Sfo(fields);
    return files;
}

void PackageIdentity() {
    const ModPort port;
    const Files package = TranslationPackage();
    CHECK(Says(Refused(port, WithSfo(package, "TITLE_ID", "CUSA00001"), Status::kWrongGame), "not for 13 Sentinels"));
    CHECK(Says(Refused(port, WithSfo(package, "APP_VER", "01.07"), Status::kUnknownVersion), "01.07"));
    Refused(port, WithSfo(package, "CONTENT_ID", "EP0000-CUSA19620_00-0000000000000000"), Status::kUnknownVersion);
    Refused(port, WithSfo(package, "VERSION", "09.00"), Status::kUnknownVersion);
    Refused(port, WithSfo(package, "CATEGORY", "gd"), Status::kUnknownVersion);
    Refused(port, Without(package, "sce_sys/param.sfo"), Status::kNotAMod);
    Refused(port, {{"readme.txt", "a folder of something else"}}, Status::kNotAMod);

    const ModPort american({"CUSA19610-1.00"});
    const ImportResult other = Refused(american, package, Status::kOtherRegion);
    CHECK(Says(other, "Europe") && Says(other, Build("CUSA19610-1.00").label));
    const ModPort empty(std::vector<std::string_view>{});
    CHECK(Says(Refused(empty, package, Status::kBaseMissing), "Install the Europe game first"));
}

void PackageContents() {
    const ModPort port;
    const Files package = TranslationPackage();
    Refused(port, Without(package, "eboot.bin"), Status::kIncomplete);
    Refused(port, Without(package, "ROBO_PATCH_US.CPK"), Status::kNothingToImport);
    Files changed = package;
    changed["eboot.bin"] = SelfFile("an executable nobody knows");
    CHECK(Says(Refused(port, changed, Status::kUnknownExecutable), "does not know"));
    changed["eboot.bin"] = Executable(Build("CUSA10602-1.00"));
    Refused(port, changed, Status::kUnknownExecutable);
    changed["eboot.bin"] = SelfFile("cut off").substr(0, 100);
    const Status damaged = port.ImportFiles("cut executable", changed).status;
    CHECK(damaged == Status::kDamaged || damaged == Status::kUnknownExecutable);
    CHECK(ListMods(port.mods).empty());

    const auto with = [&](std::vector<ArchiveEntry> entries) {
        Files files = package;
        files["ROBO_PATCH_US.CPK"] = Archive(entries);
        return files;
    };
    changed = package;
    changed["ROBO_PATCH_US.CPK"].resize(changed["ROBO_PATCH_US.CPK"].size() - 100);
    CHECK(Says(Refused(port, changed, Status::kDamaged), "cut off"));
    changed["ROBO_PATCH_US.CPK"] = "not an archive";
    Refused(port, changed, Status::kDamaged);
    std::vector<ArchiveEntry> entries = TranslatedEntries();
    entries[1].data = "FMSB but no table" + std::string(80, 'x');
    CHECK(Says(Refused(port, with(entries), Status::kDamaged), kTips));
    entries = TranslatedEntries();
    entries[3].data = "PNG and not a texture" + std::string(4075, 'x');
    CHECK(Says(Refused(port, with(entries), Status::kDamaged), kLetters));
    // A compressed entry that does not unpack.
    changed = package;
    std::string& archive = changed["ROBO_PATCH_US.CPK"];
    const size_t stream = archive.find("CRILAYLA");
    REQUIRE(stream != std::string::npos);
    archive[stream + 8] = char(archive[stream + 8] + 3);
    CHECK(Says(Refused(port, changed, Status::kDamaged), "unpacked"));

    // Files that do not fit the installed game, and files it does not have.
    entries = TranslatedEntries();
    entries[1].data = Table({"a table", "of another size"});
    CHECK(Says(Refused(port, with(entries), Status::kIncompatible), "2 texts"));
    entries = TranslatedEntries();
    std::vector<std::string> tips = Tips("Synthetic");
    tips[2] = "the value is gone";
    entries[1].data = Table(tips);
    CHECK(Says(Refused(port, with(entries), Status::kIncompatible), "values the game fills in"));
    entries = TranslatedEntries();
    entries[3].data = Texture("more letters", 8192);
    CHECK(Says(Refused(port, with(entries), Status::kIncompatible), "another size"));
    CHECK(Is(Refused(port, with({{"FMS/unknown.fms", Table({"x"})}, {"Script/start.bin", "other code"}}), Status::kNothingToImport), Status::kNothingToImport));
    Refused(port, with({TextEntries("English")[1], TextEntries("English")[0]}), Status::kNothingToImport);

    // An unknown module is no reason to refuse the texts, and it is not installed.
    changed = package;
    changed["sce_module/libc.prx"] = SelfFile("a module nobody knows");
    const ImportResult with_module = port.ImportFiles("with a module", changed);
    CHECK(Is(with_module, Status::kInstalled));
    Installed(port, with_module);
}

void DamagedPackages() {
    const ModPort port;
    const std::string whole = FakePackage(TranslationPackage());
    const auto refused = [&](const std::string& contents) {
        static int number = 0;
        const fs::path file = port.port.temp() / "player" / ("damaged " + std::to_string(++number) + ".pkg");
        Write(file, contents);
        const ImportResult result = Unchanged(port, file, port.Import(file, {}, InstallSource::kPackage).status, {}, InstallSource::kPackage);
        CHECK(!result.ok());
        return result.status;
    };
    CHECK(refused("") == Status::kNotAMod || refused("") == Status::kIncomplete);
    CHECK(refused("PK\3\4 a zip file" + std::string(5000, 'x')) == Status::kNotAMod);
    for (const size_t size : {whole.size() / 4, whole.size() / 2, whole.size() - 0x10000}) {
        const About about("cut to " + std::to_string(size) + " bytes");
        refused(whole.substr(0, size));
    }
    CHECK(refused(whole.substr(0, whole.size() / 2)) == Status::kIncomplete);
    CHECK(Is(port.Import(port.port.temp() / "player" / "absent.pkg", {}, InstallSource::kPackage), Status::kReadFailed) ||
          ListMods(port.mods).empty());
}

// The installer of games still refuses what only the Mods page takes.
void NotAnUpdate() {
    const ModPort port;
    Files package = TranslationPackage();
    package["eboot.bin"] = SelfFile("an executable nobody knows");
    const fs::path source = port.port.Source("as an update", package);
    const Files games = port.port.GameFiles();
    const InstallResult result = port.port.Install(source, PackageKind::kUpdate);
    CHECK(!result.ok() && port.port.GameFiles() == games);
    const InstallMessage message = DescribeInstall(result);
    CHECK(Has(message.text, "Mods page"));
}

// ------------------------------------------------------------ installing ---

void Again() {
    const ModPort port;
    const fs::path source = port.port.Source("translation", TranslationPackage());
    const ImportResult first = port.Import(source);
    Installed(port, first);
    const Files files = ReadTree(port.mods);
    CHECK(Is(port.Import(source), Status::kAlreadyInstalled) && ReadTree(port.mods) == files);
    // A damaged one is repaired by installing it again.
    const fs::path tips = port.mods / first.id / "resources" / "fms" / "tips.fms";
    Write(tips, "damaged");
    CHECK(port.Session({first.id})->plan.applied.empty());
    CHECK(Is(port.Import(source), Status::kInstalled));
    Installed(port, port.Import(source));
    // Another version of the same mod takes its place, and what the old one had besides is gone.
    ModSource mod = MadeUpTranslation("native");
    AddFile(mod, kLetters, Texture("old letters"), Texture("letters"));
    CHECK(Is(port.ImportFiles("native 1", ModFiles(mod)), Status::kInstalled));
    ModSource newer = MadeUpTranslation("native", "Newer");
    newer.manifest.version = "2.0";
    const ImportResult replaced = port.ImportFiles("native 2", ModFiles(newer));
    CHECK(Is(replaced, Status::kInstalled) && replaced.version == "2.0");
    CHECK(ReadTree(port.mods / "native") == ModFiles(newer));
    CHECK(ListMods(port.mods).size() == 2 && port.Clean());
}

void Removing() {
    const ModPort port;
    const ImportResult result = port.ImportFiles("translation", TranslationPackage());
    REQUIRE(result.ok());
    PutMod(port.mods, MadeUpTranslation("other"));
    const Files other = ReadTree(port.mods / "other");
    installfs::FsError error;
    {
        const Faults faults([](std::string_view operation, const fs::path&) {
            return operation == "rename" ? Error(std::errc::permission_denied) : std::error_code();
        });
        const Files before = ReadTree(port.mods / result.id);
        CHECK(!RemoveMod(port.mods, result.id, error) && error.failed());
        CHECK(ReadTree(port.mods / result.id) == before);
        CHECK(port.Clean());
    }
    error = {};
    CHECK(RemoveMod(port.mods, result.id, error) && !error.failed());
    CHECK(!Exists(port.mods / result.id) && !Exists(port.mods / ".cache" / (result.id + ".txt")));
    CHECK(ReadTree(port.mods / "other") == other && port.RestIntact() && port.Clean());
    CHECK(port.Session({result.id})->plan.applied.empty());
    CHECK(!RemoveMod(port.mods, result.id, error)); // it is gone
    CHECK(port.ImportFiles("translation", TranslationPackage()).status == Status::kInstalled);
}

ModSource NativeMod() {
    ModSource mod = MadeUpTranslation("native");
    AddFile(mod, kLetters, Texture("native letters"), Texture("letters"));
    return mod;
}

void NativeFolders() {
    const ModPort port;
    const ModSource mod = NativeMod();
    const ImportResult result = port.ImportFiles("any name", ModFiles(mod));
    CHECK(Is(result, Status::kInstalled) && result.id == "native" && result.name == mod.manifest.name && result.files == 3);
    CHECK(ReadTree(port.mods / "native") == ModFiles(mod));
    // Only what the manifest lists is taken.
    CHECK(Remove(port.mods / "native"));
    Files more = ModFiles(mod);
    more["resources/run.exe"] = "MZ";
    more["notes.txt"] = "notes";
    CHECK(port.ImportFiles("with more", more).ok() && ReadTree(port.mods / "native") == ModFiles(mod));
    CHECK(Remove(port.mods / "native"));

    Files broken = ModFiles(mod);
    broken["resources/fms/tips.fms"] += "x";
    CHECK(Says(Refused(port, broken, Status::kDamaged), "tips.fms"));
    Refused(port, Without(ModFiles(mod), "resources/fms/tips.fms"), Status::kDamaged);
    broken = ModFiles(mod);
    broken[kManifestFile] = "{\"format\": 9}";
    CHECK(Says(Refused(port, broken, Status::kNotAMod), "format 9"));
    ModSource other = NativeMod();
    other.manifest.builds = {"CUSA19610-1.00"};
    CHECK(Says(Refused(port, ModFiles(other), Status::kOtherBuild), "CUSA19610 1.00 USA"));
    other.manifest.builds = {"CUSA99999-1.00"};
    Refused(port, ModFiles(other), Status::kUnknownVersion);
    other = EmptyMod("other");
    AddFile(other, "fms/other.fms", Table({"x"}));
    CHECK(Says(Refused(port, ModFiles(other), Status::kIncompatible), "fms/other.fms"));
    const ModPort empty(std::vector<std::string_view>{});
    Refused(empty, ModFiles(mod), Status::kBaseMissing);
}

void Cancelling() {
    const Files package = TranslationPackage(), native = ModFiles(NativeMod());
    for (const bool folder : {false, true}) {
        const Files& files = folder ? native : package;
        const About about(folder ? "a mod folder" : "a package");
        const ModPort port;
        CHECK(port.ImportFiles("before", ModFiles(MadeUpTranslation("before"))).ok());
        const fs::path source = port.port.Source("source", files);
        int asked = 0;
        ImportHooks count;
        bool beyond = false;
        count.progress = [&](uint64_t done, uint64_t total) {
            ++asked;
            beyond |= done > total;
            return true;
        };
        std::vector<std::string> phases;
        count.phase = [&](const char* text) { phases.push_back(text); };
        const ImportResult whole = port.Import(source, count);
        REQUIRE(whole.ok());
        CHECK(asked > 5 && !beyond && phases.size() >= 3 && phases.front() == "Checking the mod...");
        CHECK(Remove(port.mods / whole.id) && Remove(port.mods / ".cache" / (whole.id + ".txt")));
        // Wherever it is cancelled, nothing of it stays.
        for (int stop = 1; stop <= asked; ++stop) {
            const About at("at step " + std::to_string(stop));
            int step = 0;
            ImportHooks hooks;
            hooks.progress = [&](uint64_t, uint64_t) { return ++step < stop; };
            Unchanged(port, source, Status::kCancelled, hooks);
        }
    }
}

// --------------------------------------------------------------- failures ---

void FailingFiles() {
    struct Failure {
        const char *operation, *name; // an empty name: the first such operation
        std::errc code;
        Status status;
    };
    const Failure failures[] = {
        {"write", "tips.fms", std::errc::no_space_on_device, Status::kNoSpace},
        {"write", "tips.fms", std::errc::permission_denied, Status::kWriteFailed},
        {"write", "tips.fms", std::errc::io_error, Status::kWriteFailed},
        {"write", kManifestFile, std::errc::no_space_on_device, Status::kNoSpace},
        {"write", kManifestFile, std::errc::io_error, Status::kWriteFailed},
        {"create folder", "import", std::errc::permission_denied, Status::kWriteFailed},
        {"create folder", "fms", std::errc::no_space_on_device, Status::kNoSpace},
        {"read the free space of", "", std::errc::io_error, Status::kWriteFailed},
        {"rename", "import", std::errc::permission_denied, Status::kWriteFailed},
    };
    const ModPort port;
    CHECK(port.ImportFiles("before", ModFiles(MadeUpTranslation("before"))).ok());
    const fs::path package = port.port.Source("package", TranslationPackage()), native = port.port.Source("native", ModFiles(NativeMod()));
    for (const fs::path& source : {package, native}) {
        for (const Failure& failure : failures) {
            const About about(std::string(failure.operation) + " " + failure.name + " of " + Utf8(source.filename()));
            bool hit = false;
            const Faults faults([&](std::string_view operation, const fs::path& path) {
                const bool lasting = std::string_view(failure.operation) == "rename"; // a moment's refusal is waited out
                if ((hit && !lasting) || operation != failure.operation || (*failure.name && path.filename() != failure.name) ||
                    Has(Utf8(path), "player")) {
                    return std::error_code();
                }
                hit = true;
                return Error(failure.code);
            });
            Unchanged(port, source, failure.status);
            CHECK(hit);
        }
    }
    {
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            return operation == "read" && path.filename() == "tips.fms" ? Error(std::errc::io_error) : std::error_code();
        });
        Unchanged(port, native, Status::kReadFailed);
    }
#ifdef _WIN32
    {
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            return operation == "write" && path.filename() == "tips.fms" ? std::error_code(ERROR_SHARING_VIOLATION, std::system_category()) : std::error_code();
        });
        CHECK(Says(Unchanged(port, package, Status::kWriteFailed), "in use by another program"));
    }
#endif
    CHECK(port.Import(package).ok() && port.Import(native).ok());
}

// Replacing an installed mod fails between the two renames: the old version is back.
void FailingActivation() {
    const ModPort port;
    CHECK(port.ImportFiles("first", ModFiles(NativeMod())).ok());
    ModSource newer = MadeUpTranslation("native", "Newer");
    newer.manifest.version = "2.0";
    const fs::path source = port.port.Source("newer", ModFiles(newer));
    for (int fail_at = 1; fail_at <= 3; ++fail_at) {
        const About about("rename " + std::to_string(fail_at));
        std::vector<fs::path> renamed;
        const Faults faults([&](std::string_view operation, const fs::path& path) {
            if (operation != "rename") return std::error_code();
            if (renamed.empty() || renamed.back() != path) renamed.push_back(path);
            return int(renamed.size()) == fail_at ? Error(std::errc::permission_denied) : std::error_code();
        });
        const ImportResult result = port.Import(source);
        CHECK(Is(result, Status::kWriteFailed));
        tsr::installfs::SetFaultHookForTesting({});
        CHECK(ReadTree(port.mods / "native") == ModFiles(NativeMod()));
        CHECK(!port.Session({"native"})->plan.applied.empty());
        CHECK(port.Clean());
        FinishInterruptedMods(port.mods);
        CHECK(ReadTree(port.mods / "native") == ModFiles(NativeMod()) && port.Clean() && port.RestIntact());
    }
    // A scanner that holds the folder for a moment does not stop it.
    int refused = 0;
    const Faults faults([&](std::string_view operation, const fs::path&) {
        return operation == "rename" && refused++ < 2 ? Error(std::errc::permission_denied) : std::error_code();
    });
    CHECK(port.Import(source).ok() && ReadTree(port.mods / "native") == ModFiles(newer) && refused > 2);
}

void Interrupted() {
    const ModPort port;
    const Files own = ModFiles(NativeMod()), newer = ModFiles(MadeUpTranslation("native", "Newer"));
    struct State {
        const char* what;
        Files live, staged, old, removed;
        Files expected;
    };
    const State states[] = {
        {"while preparing the first one", {}, newer, {}, {}, {}},
        {"while preparing another version", own, newer, {}, {}, own},
        {"with the old one aside", {}, newer, own, {}, own},
        {"with the new one in place", newer, {}, own, {}, newer},
        {"while removing", {}, {}, {}, own, {}},
        {"with half a staging folder", own, {{"resources/fms/tips.fms", "ha"}}, {}, {}, own},
    };
    for (const State& state : states) {
        for (const bool at_start : {true, false}) {
            const About about(std::string(state.what) + (at_start ? ", recovered at the start" : ", recovered by the next import"));
            CHECK(Remove(port.mods));
            const std::pair<const char*, const Files&> places[] = {
                {"native", state.live}, {".staging/native", state.staged}, {".old/native", state.old}, {".removed/native", state.removed}};
            for (const auto& [place, files] : places) {
                if (!files.empty()) {
                    WriteTree(port.mods / place, files);
                }
            }
            if (at_start) {
                RecoverMods(port.mods);
            } else {
                port.ImportFiles("nothing", {{"readme.txt", "x"}});
            }
            CHECK(ReadTree(port.mods / "native") == state.expected);
            CHECK(ListMods(port.mods).size() == !state.expected.empty() && port.Clean());
        }
    }
    CHECK(!RecoverMods(port.port.temp() / "absent") && !Exists(port.port.temp() / "absent"));
    CHECK(port.RestIntact());
}

void Concurrent() {
    const ModPort port;
    const fs::path source = port.port.Source("translation", TranslationPackage());
    WriteTree(port.mods / ".staging" / "import", {{"half", "of another window's work"}});
    {
        const FileLock other(port.mods / kModsLockFile);
        REQUIRE(other.held());
        CHECK(Is(port.Import(source), Status::kBusy));
        CHECK(!RecoverMods(port.mods));
        CHECK(Read(port.mods / ".staging" / "import" / "half") == "of another window's work");
    }
    const ImportResult result = port.Import(source);
    Installed(port, result);
}

// ------------------------------------------------------------ file system ---

void NamesAndDepth() {
    const Files native = ModFiles(NativeMod());
    for (const char* name : {"with spaces", "Jos\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC", "100% (copy) [x] 'q'"}) {
        const About about(name);
        const ModPort port({"CUSA19620-1.00"}, PathFromUtf8(name));
        CHECK(Is(port.Import(port.port.Source(PathFromUtf8(std::string("source ") + name), native)), Status::kInstalled));
        CHECK(!port.Session({"native"})->plan.applied.empty() && port.RestIntact());
    }
    const ModPort port;
    const fs::path deep = OfLength(port.port.temp() / "player", 320, "a folder of the player");
    WriteTree(deep, TranslationPackage());
    CHECK(Is(port.Import(deep), Status::kInstalled));
    // The mods folder is read by the game's own file layer, which needs a path every program can open.
    const fs::path mods = OfLength(port.port.temp(), 300, "mods");
    const ImportResult result = ImportMod(InstallSource::kFolder, port.port.Source("native", native), port.port.roots(), mods, {}, All());
    CHECK(result.status == (installfs::OpensWithoutPrefix(mods / std::string(40, 'x')) ? Status::kInstalled : Status::kPathTooLong));
    // Extra files with any names are no obstacle.
    Files odd = native;
    odd["\xD1\x84\xD0\xB0\xD0\xB9\xD0\xBB.txt"] = "x";
    CHECK(port.ImportFiles("odd names", odd).ok());
}

void FoldersThatOverlap() {
    const ModPort port;
    CHECK(port.ImportFiles("native", ModFiles(NativeMod())).ok());
    const Files before = ReadTree(port.port.folder());
    for (const fs::path& folder : {port.mods, port.port.folder(), port.port.folder() / "user"}) {
        CHECK(Is(port.Import(folder), Status::kUnsafe) && ReadTree(port.port.folder()) == before);
    }
    Unchanged(port, port.mods / "native", Status::kUnsafe);
    Unchanged(port, port.port.Paths(Build("CUSA19620-1.00")).app0, Status::kUnsafe);
}

void LinksInTheSource() {
    const ModPort port;
    const Files native = ModFiles(NativeMod());
    const fs::path outside = port.port.Source("outside", {{"fms/tips.fms", Table(Tips("Synthetic"))}, {"secret.txt", "of the player"}});
    const fs::path linked = port.port.Source("linked", Without(native, "resources/fms/tips.fms"));
    CHECK(Remove(linked / "resources" / "fms"));
    LinkFolder(outside / "fms", linked / "resources" / "fms");
    CHECK(Says(port.Import(linked), "links") && ListMods(port.mods).empty());
    CHECK(ReadTree(outside).size() == 2);
    // A mod folder that is itself a link is refused as well.
    const fs::path source = port.port.Source("source", native), alias = port.port.temp() / "player" / "alias";
    LinkFolder(source, alias);
    CHECK(!port.Import(alias).ok() || ReadTree(source) == native);

    // Hard links are ordinary files: the mod gets files of its own, and changing them changes nobody else's.
    const fs::path twin = port.port.temp() / "player" / "twin.fms";
    installfs::FsError error;
    REQUIRE(installfs::HardLink(source / "resources" / "fms" / "tips.fms", twin, error));
    CHECK(Remove(port.mods));
    CHECK(Is(port.Import(source), Status::kInstalled) && LinkedFiles(port.mods) == 0);
    Write(port.mods / "native" / "resources" / "fms" / "tips.fms", "changed by hand");
    CHECK(Read(twin) == native.at("resources/fms/tips.fms") && ReadTree(source) == native);
}

// The installed game shares its archives with another folder; a mod never writes through that.
void SharedGameFiles() {
    const ModPort port;
    const fs::path archive = port.port.Paths(Build("CUSA19620-1.00")).app0 / "ROBO_US.CPK", twin = port.port.temp() / "other installation.cpk";
    installfs::FsError error;
    REQUIRE(installfs::HardLink(archive, twin, error));
    const std::string before = Read(twin);
    const ImportResult result = port.ImportFiles("translation", TranslationPackage());
    REQUIRE(result.ok());
    const auto session = port.Session({result.id});
    const SeenGame seen(*session, Build("CUSA19620-1.00"));
    CHECK(seen.error.empty() && Read(twin) == before && fs::hard_link_count(twin) == 2);
    CHECK(RemoveMod(port.mods, result.id, error) && Read(twin) == before && Read(archive) == before);
}

void ReadOnlySource() {
#ifndef _WIN32
    const OrdinaryAccount account;
#endif
    const ModPort port;
    const fs::path source = port.port.Source("source", ModFiles(NativeMod()));
    for (const auto& [name, contents] : ModFiles(NativeMod())) {
        fs::permissions(source / name, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    }
    CHECK(Is(port.Import(source), Status::kInstalled));
    // The mod's own files can be changed and removed all the same.
    installfs::FsError error;
    CHECK(RemoveMod(port.mods, "native", error) && port.RestIntact());
    for (const auto& [name, contents] : ModFiles(NativeMod())) {
        fs::permissions(source / name, fs::perms::owner_write, fs::perm_options::add);
    }
#ifndef _WIN32
    if (!account.ordinary()) {
        Skip("a file without permission: the system does not let the administrator do without its rights here");
        return;
    }
    const fs::path file = source / "resources" / "fms" / "tips.fms";
    fs::permissions(file, fs::perms::none);
    const ImportResult result = port.Import(source);
    fs::permissions(file, fs::perms::owner_all);
    CHECK(Is(result, Status::kReadFailed));
    CHECK(ListMods(port.mods).empty());
    CHECK(port.Clean());
#endif
}

void SpecialFiles() {
#ifdef _WIN32
    NotApplicable("sockets and pipes in a folder: Windows has none there");
#else
    const ModPort port;
    const fs::path source = port.port.Source("source", ModFiles(NativeMod()));
    REQUIRE(mkfifo((source / "pipe").c_str(), 0600) == 0);
    const ImportResult result = port.Import(source);
    CHECK(Is(result, Status::kUnsafe) && ListMods(port.mods).empty());
#endif
}

// ------------------------------------------------------------- more builds ---

void AfterAnUpdate() {
    const ModPort port;
    const ImportResult result = port.ImportFiles("translation", TranslationPackage());
    Installed(port, result);
    // The update is installed later: the same mod fits it, with the update's own numbering.
    const GameBuild& updated = Build("CUSA19620-1.01");
    REQUIRE(port.port.Install(port.port.Source("update", TextGame(updated))).ok());
    const auto session = port.Session({result.id}, "english", "CUSA19620-1.01");
    REQUIRE(session->plan.translation != nullptr);
    CHECK(session->read_again == 0);
    const SeenGame seen(*session, updated);
    CHECK(seen.error.empty() && Records(seen.Entry(kMessages)) == Messages("Synthetic", kMessages101) && Records(seen.Entry(kTips)) == Tips("Synthetic"));
    CHECK(!port.Session({result.id})->plan.applied.empty()); // and the base game still
    // With both installed, a new import writes both down.
    CHECK(Remove(port.mods));
    const ImportResult again = port.ImportFiles("again", TranslationPackage());
    CHECK(Is(again, Status::kInstalled) && again.id == result.id && again.builds.size() == 2);
    for (const ModResource& resource : OnlyMod(port).manifest.resources) {
        CHECK(resource.sources.size() == (resource.path == kMessages ? 1u : 2u));
    }
    // A game that is another one than the mod was checked with is compared again.
    ModSource strict = EmptyMod("strict");
    AddFile(strict, kTips, Table(Tips("Synthetic")), Table(Tips("Italian")));
    CHECK(Is(port.ImportFiles("strict", ModFiles(strict)), Status::kInstalled));
    CHECK(Has(ReasonFor(port.Session({"strict"})->plan, "strict"), "not the file the mod was made for"));
}

// A text that would make the game read a value it was not given is refused, installed or put there by hand.
void TextsWithoutTheirValues() {
    std::vector<std::string> none = Messages("Synthetic"), other = none, more = none;
    none[5] = "Synthetic message";
    other[5] = "Synthetic %s of %05d";
    more[6] += " %s";
    for (const std::vector<std::string>& records : {none, other, more}) {
        ModSource mod = EmptyMod("values");
        AddFile(mod, kMessages, Table(records), Table(Messages("English")));
        const ModPort port;
        CHECK(!port.ImportFiles("values", ModFiles(mod)).ok() && ListMods(port.mods).empty() && port.Clean());
        PutMod(port.mods, mod);
        const auto session = port.Session({"values"});
        REQUIRE(session != nullptr);
        CHECK(session->plan.applied.empty() && Has(ReasonFor(session->plan, "values"), "does not have the values the game fills in"));
        CHECK(port.RestIntact());
    }
    ModSource right = EmptyMod("right");
    AddFile(right, kMessages, Table(Messages("Synthetic")), Table(Messages("English")));
    const ModPort port;
    CHECK(port.ImportFiles("right", ModFiles(right)).ok() && !port.Session({"right"})->plan.applied.empty());
}

// Checks that would let a wrong result pass are themselves checked.
void Counterproofs() {
    const ModPort port;
    const ImportResult result = port.ImportFiles("translation", TranslationPackage());
    REQUIRE(result.ok());
    const auto session = port.Session({result.id});
    SeenGame seen(*session, Build("CUSA19620-1.00"));
    REQUIRE(seen.error.empty() && !seen.overlay.archives.empty());
    // A piece at another offset is not the entry any more.
    auto& pieces = seen.overlay.archives[0].pieces;
    const auto file = std::find_if(pieces.begin(), pieces.end(), [](const OverlayPiece& piece) { return !piece.data; });
    REQUIRE(file != pieces.end());
    const std::vector<std::string> paths = {kMessages, kTips, kLetters, kFontFile};
    std::vector<std::string> before;
    for (const std::string& path : paths) {
        before.push_back(seen.Entry(path));
    }
    file->offset -= 16;
    size_t wrong = 0;
    for (size_t i = 0; i < paths.size(); ++i) {
        wrong += seen.Entry(paths[i]) != before[i];
    }
    CHECK(wrong == 1);
    // A single byte written to the game or left in the mods folder is noticed.
    const fs::path archive = port.port.Paths(Build("CUSA19620-1.00")).app0 / "ROBO_US.CPK";
    const std::string own = Read(archive);
    CHECK(port.RestIntact() && port.Clean());
    std::string touched = own;
    touched.back() = char(touched.back() ^ 1);
    Write(archive, touched);
    CHECK(!port.RestIntact());
    Write(port.mods / ".old" / "x", "");
    CHECK(!port.Clean());
}

constexpr Scenario kScenarios[] = {
    {1, "a translation package under any name, and its extracted folder", PackageAndFolder},
    {5, "package identity: title, content, version, category, region, no game", PackageIdentity},
    {12, "package contents: executable, module, archives, tables, textures, values", PackageContents},
    {13, "damaged and incomplete packages", DamagedPackages},
    {202, "the Japanese updates: a .plt file is no archive", JapaneseUpdates},
    {203, "official game, official update and the other kinds told apart", KindsOfPackages},
    {20, "the game installer still refuses it and names the Mods page", NotAnUpdate},
    {25, "installing again, repairing, another version", Again},
    {28, "removing", Removing},
    {21, "mod folders with a manifest", NativeFolders},
    {29, "cancelling at every step", Cancelling},
    {30, "disk full, locked files, read and write failures", FailingFiles},
    {34, "a failure while the new version takes the old one's place", FailingActivation},
    {35, "interrupted preparation, activation and removal, recovered", Interrupted},
    {38, "two windows at once", Concurrent},
    {41, "Unicode, spaces, long paths", NamesAndDepth},
    {44, "folders that overlap the port's", FoldersThatOverlap},
    {47, "links, junctions and hard links in the source", LinksInTheSource},
    {50, "a game that shares its files", SharedGameFiles},
    {51, "read-only and unreadable files", ReadOnlySource},
    {53, "special files", SpecialFiles},
    {85, "a game update installed after the mod", AfterAnUpdate},
    {1332, "texts without the values the game fills in", TextsWithoutTheirValues},
    {151, "counterproofs: wrong offsets, a touched game, leftovers", Counterproofs},
};

} // namespace

int main() { return RunScenarios("mod-install", kScenarios); }
