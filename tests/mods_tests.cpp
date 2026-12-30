// Issue 2: mods on made-up games. The manifest, which mods are used together, the archives as the game reads them, the
// controller icons, the start of the game and the report. The game's own files are never written.
#include "mod_lab.h"

#include <set>

#include "incident_report.h"
#include "log_scrubber.h"
#include "mods/glyph_tables.h"
#include "mods/mod_prompts.h"
#include "tsr_mods.h"

using namespace lab;

namespace {

const GameBuild& Europe() { return Build("CUSA19620-1.00"); }

// ---------------------------------------------------------------- archives ---

fs::path WriteArchive(const TempFolder& temp, const std::vector<ArchiveEntry>& entries) {
    const fs::path file = temp.path() / "ROBO_US.CPK";
    Write(file, Archive(entries));
    return file;
}

void ArchiveReading() {
    const TempFolder temp;
    const std::vector<ArchiveEntry> entries = TextEntries("English");
    const fs::path file = WriteArchive(temp, entries);
    const std::string before = Read(file);
    CpkArchive archive;
    REQUIRE(archive.Open(file));
    CHECK(archive.entries().size() == entries.size());
    size_t compressed = 0;
    for (const ArchiveEntry& entry : entries) {
        const About about(entry.path);
        const CpkEntry* found = archive.Find(entry.path);
        REQUIRE(found != nullptr);
        CHECK(found->compressed() == entry.compressed);
        CHECK(Text(archive.Read(*found)) == entry.data);
        CHECK(Text(archive.ReadHead(*found)) == entry.data.substr(0, std::min<size_t>(entry.data.size(), 0x100)));
        compressed += found->compressed();
    }
    CHECK(compressed == 4);
    CHECK(archive.Find("fms/SYSMSG.fms") == archive.Find("FMS/sysmsg.fms"));
    CHECK(!archive.Find("FMS/other.fms"));
    CHECK(Read(file) == before);
}

void ArchiveCompression() {
    std::string noise;
    for (uint32_t i = 0, x = 7; i < 3000; ++i) {
        x = x * 1103515245 + 12345;
        noise += char(x >> 16);
    }
    for (const std::string& data : {std::string(257, 'a'), std::string(9000, 'b'), noise, noise + noise, Table(Messages("English"))}) {
        const About about(std::to_string(data.size()) + " bytes");
        CHECK(Text(CrilaylaDecompress(Bytes(Compress(data)))) == data);
    }
    const std::string whole = Compress(Table(Messages("English")));
    std::string why;
    for (const size_t size : {size_t(0), size_t(15), size_t(200), whole.size() - 1}) {
        CHECK(CrilaylaDecompress(Bytes(whole.substr(0, size)), &why).empty() && !why.empty());
    }
    std::string wrong = whole;
    wrong[8] = char(wrong[8] + 1); // more bytes than the stream holds
    CHECK(CrilaylaDecompress(Bytes(wrong)).empty());
    wrong.replace(8, 4, "\xFF\xFF\xFF\xFF"); // gigabytes, for which no memory is asked
    CHECK(CrilaylaDecompress(Bytes(wrong), &why).empty() && why == "CRILAYLA corrupt");
}

void ArchiveDamage() {
    const TempFolder temp;
    const fs::path file = temp.path() / "ROBO_US.CPK";
    const std::string whole = Archive(TextEntries("English"));
    const auto opens = [&](const std::string& contents, std::string* why = nullptr) {
        Write(file, contents);
        CpkArchive archive;
        return archive.Open(file, why);
    };
    CHECK(opens(whole));
    std::string why;
    CHECK(!opens("", &why) && !why.empty());
    CHECK(!opens(whole.substr(0, 0x900), &why));
    std::string changed = whole;
    changed.replace(0, 4, "ZIP ");
    CHECK(!opens(changed));
    changed = whole;
    changed.replace(0x800, 4, "TOC?");
    CHECK(!opens(changed));
    changed = whole;
    changed.replace(0x810, 4, "@UT?");
    CHECK(!opens(changed));
    // An entry past the end of a cut file cannot be read.
    CHECK(opens(whole.substr(0, whole.size() - 8)));
    CpkArchive cut;
    REQUIRE(cut.Open(file));
    CHECK(cut.Read(cut.entries().back()).empty());
    CHECK(cut.Read(cut.entries().front()).size() == cut.entries().front().extract_size);
}

void ArchiveReplacement() {
    const TempFolder temp;
    const std::vector<ArchiveEntry> entries = TextEntries("English");
    const fs::path file = WriteArchive(temp, entries);
    const std::string before = Read(file);
    CpkArchive archive;
    REQUIRE(archive.Open(file));
    struct Case {
        const char* what;
        std::vector<std::pair<std::string, std::string>> with;
    };
    const Case cases[] = {
        {"smaller", {{"fms/sysmsg.fms", "short"}}},
        {"the same size", {{"FMS/tips.fms", std::string(Table(Tips("English")).size(), 't')}}},
        {"larger", {{"other/font.ftx", std::string(70000, 'L')}}},
        {"several", {{"script/start.bin", std::string(10, 's')}, {"fms/tips.fms", std::string(5000, 'm')}, {"gui/interface.ftx", std::string(1, 'i')}}},
    };
    for (const Case& test : cases) {
        const About about(test.what);
        std::vector<EntryReplacement> wanted;
        for (const auto& [path, contents] : test.with) {
            wanted.push_back({path, uint32_t(contents.size())});
        }
        const std::optional<ArchivePlacement> placed = PlaceEntries(archive, wanted);
        REQUIRE(placed.has_value());
        CHECK(placed->length > before.size() && placed->offsets.size() == wanted.size());
        std::string built = before;
        built.resize(placed->length);
        for (size_t i = 0; i < wanted.size(); ++i) {
            CHECK(placed->offsets[i] >= before.size() && placed->offsets[i] % archive.align() == 0);
            CHECK(placed->offsets[i] + wanted[i].size <= placed->length);
            built.replace(placed->offsets[i], wanted[i].size, test.with[i].second);
        }
        for (const auto& [offset, bytes] : placed->tables) {
            built.replace(offset, bytes.size(), Text(bytes));
        }
        const fs::path rebuilt = temp.path() / "rebuilt.cpk";
        Write(rebuilt, built);
        CpkArchive again;
        REQUIRE(again.Open(rebuilt));
        CHECK(again.entries().size() == entries.size());
        for (const ArchiveEntry& entry : entries) {
            const auto replaced = std::find_if(test.with.begin(), test.with.end(), [&](const auto& r) {
                return std::equal(r.first.begin(), r.first.end(), entry.path.begin(), entry.path.end(),
                                  [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
            });
            const CpkEntry* found = again.Find(entry.path);
            CHECK(found && Text(again.Read(*found)) == (replaced == test.with.end() ? entry.data : replaced->second));
        }
    }
    const EntryReplacement absent[] = {{"fms/other.fms", 10}};
    std::string why;
    CHECK(!PlaceEntries(archive, absent, &why) && Has(why, "fms/other.fms"));
    CHECK(Read(file) == before);
}

void TextTables() {
    for (const std::vector<std::string>& records : {std::vector<std::string>{}, {""}, {"one"}, Tips("English"), Messages("English"), {"São Paulo", "", "…"}}) {
        const std::vector<uint8_t> built = BuildTextTable(records);
        CHECK(Records(Text(built)) == records);
        CHECK(TextTableRecords(built) == records.size());
    }
    const std::string whole = Table(Tips("English"));
    std::string why;
    std::vector<std::string> broken = {"", whole.substr(0, 0x1F), whole.substr(0, whole.size() - 1), whole + "x", "FMSC" + whole.substr(4)};
    broken.push_back(whole);
    broken.back()[0x14] = char(broken.back()[0x14] + 1); // one record more than there is
    broken.push_back(whole);
    broken.back()[0x14] = char(broken.back()[0x14] - 1);
    for (const std::string& bytes : broken) {
        why.clear();
        CHECK(!ParseTextTable(Bytes(bytes), &why) && !why.empty());
    }
    using Found = std::vector<std::string_view>;
    CHECK((FormatSpecifiers("100%% of %d, %05d and %.1f%%") == Found{"%%", "%d", "%05d", "%.1f", "%%"}));
    CHECK(FormatSpecifiers("50% off, % d").empty());
    const std::vector<std::string> own = {"%d of %d", "plain"}, kept = {"de %d a %d", "simples"}, lost = {"%d", "plain"}, other = {"%d of %s", "plain"};
    CHECK(!FirstFormatMismatch(own, kept));
    CHECK(FirstFormatMismatch(own, lost) == 0u && FirstFormatMismatch(own, other) == 0u);

    std::vector<std::string> newer = Messages("English", kMessages101);
    const auto older = TableForRecordCount(kMessages, newer, kMessages100);
    newer.erase(newer.begin() + 45);
    CHECK(older && *older == newer);
    CHECK(!TableForRecordCount(kTips, newer, kMessages100 - 5));
    CHECK(!TableForRecordCount(kTips, Messages("English", kMessages101), kMessages100));
}

// --------------------------------------------------------------- manifests ---

void ManifestRoundTrip() {
    ModSource mod = MadeUpTranslation();
    mod.manifest.name = "Tradução \"de teste\" \\ 1";
    mod.manifest.description = "Two\u2026 words";
    mod.manifest.priority = -7;
    mod.manifest.requires_mods = {"fonts"};
    mod.manifest.conflicts = {"other-1", "other-2"};
    mod.manifest.builds = {"CUSA19620-1.00", "CUSA19620-1.01"};
    mod.manifest.resources[0].builds = {"CUSA19620-1.00"};
    mod.manifest.glyphs = {{0, 0xE3, {1, 2, 3, 4, 5, 6, 7, 255}}, {2, 0x20, {}}};
    std::string why;
    const std::optional<ModManifest> read = ParseManifest(WriteManifest(mod.manifest), &why);
    REQUIRE(read.has_value());
    const ModManifest& wanted = mod.manifest;
    CHECK(read->id == wanted.id && read->name == wanted.name && read->version == wanted.version && read->author == wanted.author);
    CHECK(read->description == wanted.description && read->type == wanted.type && read->language == wanted.language);
    CHECK(read->language_name == wanted.language_name && read->replaces_language == wanted.replaces_language);
    CHECK(read->builds == wanted.builds && read->priority == -7 && read->requires_mods == wanted.requires_mods && read->conflicts == wanted.conflicts);
    CHECK(read->glyphs == wanted.glyphs);
    REQUIRE(read->resources.size() == wanted.resources.size());
    for (size_t i = 0; i < wanted.resources.size(); ++i) {
        const ModResource &a = read->resources[i], &b = wanted.resources[i];
        CHECK(a.path == b.path && a.file == b.file && a.size == b.size && a.sha256 == b.sha256 && a.builds == b.builds && a.sources == b.sources);
    }
    CHECK(WriteManifest(*read) == WriteManifest(wanted));
    CHECK(read->ResourcesFor(Europe()).size() == 2 && read->ResourcesFor(Build("CUSA19620-1.01")).size() == 1);
    CHECK(read->Supports(Europe()) && !read->Supports(Build("CUSA19610-1.00")));
}

std::string Replaced(std::string text, const std::string& from, const std::string& to) {
    const size_t at = text.find(from);
    if (at == std::string::npos) {
        throw std::runtime_error("the manifest has no " + from);
    }
    return text.replace(at, from.size(), to);
}

void ManifestRefusals() {
    const std::string valid = WriteManifest(MadeUpTranslation().manifest);
    REQUIRE(ParseManifest(valid).has_value());
    const auto with = [&](const std::string& from, const std::string& to) { return Replaced(valid, from, to); };
    const std::string sha = MadeUpTranslation().manifest.resources[0].sha256;
    const std::pair<const char*, std::string> cases[] = {
        {"empty", ""},
        {"not JSON", valid.substr(0, valid.size() / 2)},
        {"a list", "[]"},
        {"no format", with("\"format\": 1,", "")},
        {"a newer format", with("\"format\": 1", "\"format\": 2")},
        {"format 0", with("\"format\": 1", "\"format\": 0")},
        {"no id", with("\"made-up-translation\"", "\"\"")},
        {"an id with a path", with("\"made-up-translation\"", "\"../mods\"")},
        {"an id in capitals", with("\"made-up-translation\"", "\"Made-Up\"")},
        {"a device as id", with("\"made-up-translation\"", "\"nul\"")},
        {"no version", with("\"version\": \"1.0\",", "")},
        {"control characters", with("\"Nobody\"", "\"No\\u0007body\"")},
        {"a name that fits no window", with("\"Mod made-up-translation\"", "\"" + std::string(61, 'n') + "\"")},
        {"an unknown type", with("\"type\": \"translation\"", "\"type\": \"program\"")},
        {"a translation of nothing", with("\"replaces_language\": \"english\",", "")},
        {"no builds", with("\"builds\": [\"CUSA19620-1.00\"]", "\"builds\": []")},
        {"a priority out of range", with("\"priority\": 0", "\"priority\": 99999999")},
        {"a folder outside", with("\"resources/fms/sysmsg.fms\"", "\"resources/../../user/tsr.ini\"")},
        {"an absolute path", with("\"resources/fms/sysmsg.fms\"", "\"C:/Windows/x.fms\"")},
        {"a root path", with("\"resources/fms/sysmsg.fms\"", "\"/etc/x.fms\"")},
        {"a backslash", with("\"resources/fms/sysmsg.fms\"", "\"resources\\\\..\\\\x.fms\"")},
        {"a file outside resources", with("\"resources/fms/sysmsg.fms\"", "\"manifest.json\"")},
        {"a stream", with("\"resources/fms/sysmsg.fms\"", "\"resources/fms/sysmsg.fms:x\"")},
        {"the same file twice", with("\"resources/fms/tips.fms\"", "\"resources/FMS/SYSMSG.fms\"")},
        {"the same target twice", with("\"path\": \"fms/tips.fms\"", "\"path\": \"fms/sysmsg.fms\"")},
        {"a script as target", with("\"path\": \"fms/tips.fms\"", "\"path\": \"script/start.bin\"")},
        {"an executable as target", with("\"path\": \"fms/tips.fms\"", "\"path\": \"eboot.bin\"")},
        {"a library as target", with("\"path\": \"fms/tips.fms\"", "\"path\": \"plugin/mod.dll\"")},
        {"a short hash", with(sha, sha.substr(1))},
        {"a hash in capitals", with(sha, std::string(64, 'A'))},
        {"an impossible size", with("\"size\": ", "\"size\": -")},
        {"no resources", valid.substr(0, valid.find("\"resources\"")) + "\"resources\": []}"},
    };
    for (const auto& [what, text] : cases) {
        const About about(what);
        std::string why;
        CHECK(!ParseManifest(text, &why));
        CHECK(!why.empty());
    }
    std::string why;
    CHECK(!ParseManifest(with("\"format\": 1", "\"format\": 2"), &why) && Has(why, "format 2"));
}

void Paths() {
    for (const char* path : {"fms/a.fms", "manual/ch02/x-1_b.ftx", "font/a.otf", "font/a.ttf"}) {
        CHECK(IsReplaceablePath(path));
    }
    for (const char* path : {"a.fms", "FMS/a.fms", "fms/../a.fms", "/fms/a.fms", "fms//a.fms", "fms/a.fms/", "fms/con.fms", "fms/a b.fms", "fms/a.exe",
                             "fms/a.fms.", "fms/.a.fms", "c:/a.fms", "fms\\a.fms", "", "movie/a.usm", "script/a.lua", "sce_module/libc.prx"}) {
        const About about(path);
        CHECK(!IsReplaceablePath(path));
    }
    CHECK(!IsSafeRelativePath(std::string(201, 'a')));
    CHECK(SameItems(ParseModList(" , russian-translation,NUL,a--b,russian-translation,../x,b1"), {"russian-translation", "a--b", "b1"}));
}

void ModIds() {
    const std::string longest(64, 'a');
    for (const std::string& id : {std::string("a"), std::string("7"), std::string("b1"), std::string("a--b"), std::string("a---b"), longest,
                                  std::string("russian-translation"), std::string("com"), std::string("com10"), std::string("nul-1"), std::string("my-con")}) {
        const About about("valid id " + id);
        CHECK(IsModId(id));
        CHECK(SameItems(ParseModList(id), {id}));
        CHECK(IsValidSetting(kEnabledModsKey, id));
    }
    std::vector<std::string> invalid = {"-a", "a-", "-", "Russian", "a b", "a.", "a.b", "a/b", "/a", "a\\b", "..", "../a", "a/../b", "c:", "a_b", "\xC3\xA7",
                                        "a\nb", longest + "a", "nul", "con", "aux", "prn", "NUL", "nul.txt"};
    for (char digit = '0'; digit <= '9'; ++digit) {
        invalid.push_back(std::string("com") + digit);
        invalid.push_back(std::string("lpt") + digit);
    }
    for (const std::string& id : invalid) {
        const About about("invalid id " + id);
        CHECK(!IsModId(id));
        CHECK(SameItems(ParseModList("a," + id + ",b"), {"a", "b"}));
        CHECK(!IsValidSetting(kEnabledModsKey, "a," + id));
    }
    CHECK(!IsModId("") && !IsModId(" a") && !IsModId("a "));

    // One reading for a list the launcher wrote and for one a player wrote: the order is kept, and spaces are no part of an id.
    const std::pair<const char*, std::vector<std::string>> lists[] = {
        {"", {}},        {" ", {}},          {",", {}},          {"b,a", {"b", "a"}},       {"b, a", {"b", "a"}}, {"\tb\t ,  a ", {"b", "a"}},
        {"b,,a", {"b", "a"}}, {"b,a,b", {"b", "a"}}, {"b,a,", {"b", "a"}}, {"b , b,b", {"b"}}};
    for (const auto& [text, ids] : lists) {
        const About about("list \"" + std::string(text) + "\"");
        CHECK(SameItems(ParseModList(text), ids));
        CHECK(IsValidSetting(kEnabledModsKey, text));
        CHECK(SameItems(ParseModList(FormatModList(ids)), ids));
    }
    const TempFolder temp;
    const fs::path ini = temp.path() / "tsr.ini";
    Write(ini, "enabled_mods = second, first\nlauncher=0\n");
    LauncherSettings settings(ini);
    CHECK(SameItems(ParseModList(settings.Get(kEnabledModsKey)), {"second", "first"}));
    CHECK(settings.SaveNow({{"launcher", "1"}}));
    CHECK(SameItems(ParseModList(LauncherSettings(ini).Get(kEnabledModsKey)), {"second", "first"}));
}

// ------------------------------------------------------------- the mods folder ---

void FolderStates() {
    const TempFolder temp;
    const fs::path mods = temp.path() / "mods";
    CHECK(ListMods(mods).empty());
    PutMod(mods, MadeUpTranslation());
    Write(mods / "no-manifest" / "readme.txt", "text");
    Write(mods / "broken" / kManifestFile, "{");
    WriteTree(mods / "another-name", ModFiles(MadeUpTranslation("its-id")));
    Write(mods / ".staging" / "import" / kManifestFile, "{");
    Write(mods / "a-file.txt", "text");
    const std::vector<InstalledMod> found = ListMods(mods);
    REQUIRE(found.size() == 4);
    const std::pair<const char*, const char*> problems[] = {
        {"another-name", "its-id"}, {"broken", "not valid JSON"}, {"made-up-translation", ""}, {"no-manifest", "no manifest.json"}};
    for (size_t i = 0; i < found.size(); ++i) {
        const About about(problems[i].first);
        CHECK(found[i].id == problems[i].first);
        CHECK(found[i].usable() == !*problems[i].second && Has(found[i].problem, problems[i].second));
        CHECK(found[i].usable() || found[i].manifest.resources.empty());
    }
    const InstalledMod* mod = FindMod(found, "made-up-translation");
    REQUIRE(mod != nullptr);
    CHECK(CheckModFiles(*mod).problem.empty());
    CHECK(FindMod(found, "absent") == nullptr);

    // Every way a file can be another one than the manifest says.
    const fs::path file = mod->FileOf(mod->manifest.resources[1]);
    const std::string own = Read(file);
    const std::pair<const char*, std::string> changed[] = {{"cut", own.substr(1)}, {"changed", "X" + own.substr(1)}, {"empty", ""}};
    for (const auto& [what, contents] : changed) {
        const About about(what);
        Write(file, contents);
        CHECK(Has(CheckModFiles(*mod).problem, "not the file"));
    }
    CHECK(Remove(file) && Has(CheckModFiles(*mod).problem, "missing"));
    fs::create_directories(file);
    CHECK(Has(CheckModFiles(*mod).problem, "missing"));
    CHECK(Remove(file));
    Write(file, own);
    CHECK(CheckModFiles(*mod).problem.empty());
    int asked = 0;
    const ModFilesCheck stopped = CheckModFiles(*mod, [&](uint64_t, uint64_t) { return ++asked < 2; });
    CHECK(stopped.cancelled && !stopped.problem.empty());
}

void FolderLinks() {
    const TempFolder temp;
    const fs::path mods = temp.path() / "mods", outside = temp.path() / "outside";
    const ModSource mod = MadeUpTranslation();
    WriteTree(outside, ModFiles(mod));
    fs::create_directories(mods);
    LinkFolder(outside, mods / mod.manifest.id);
    CHECK(ListMods(mods).size() == 1 && !ListMods(mods)[0].usable());
    CHECK(Remove(mods / mod.manifest.id) && Exists(outside / kManifestFile));

    Write(mods / mod.manifest.id / kManifestFile, WriteManifest(mod.manifest));
    LinkFolder(outside / "resources", mods / mod.manifest.id / "resources");
    const std::vector<InstalledMod> linked = ListMods(mods);
    REQUIRE(linked.size() == 1 && linked[0].usable());
    CHECK(Has(CheckModFiles(linked[0]).problem, "missing"));
    // Removing the mod removes the link, not what it leads to.
    installfs::FsError error;
    const Files before = ReadTree(outside);
    CHECK(RemoveMod(mods, mod.manifest.id, error) && ListMods(mods).empty() && ReadTree(outside) == before);
}

// -------------------------------------------------------------- which are used ---

InstalledMod Installed(const ModManifest& manifest) {
    InstalledMod mod;
    mod.id = manifest.id;
    mod.manifest = manifest;
    return mod;
}

ModManifest Replacing(const std::string& id, const std::string& path, int priority = 0) {
    ModSource mod = EmptyMod(id);
    AddFile(mod, path, Texture(id));
    mod.manifest.priority = priority;
    return mod.manifest;
}

void PlansOfMods() {
    ModManifest needy = Replacing("needy", "gui/a.ftx"), base = Replacing("base", "gui/b.ftx"), ring1 = Replacing("ring-1", "gui/c.ftx"),
                ring2 = Replacing("ring-2", "gui/d.ftx"), same = Replacing("same", "gui/b.ftx", 5), usa = Replacing("usa", "gui/e.ftx"),
                hostile = Replacing("hostile", "gui/f.ftx");
    needy.requires_mods = {"base"};
    ring1.requires_mods = {"ring-2"};
    ring2.requires_mods = {"ring-1"};
    usa.builds = {"CUSA19610-1.00"};
    hostile.conflicts = {"needy"};
    std::vector<InstalledMod> all;
    for (const ModManifest& manifest : {needy, base, ring1, ring2, same, usa, hostile}) {
        all.push_back(Installed(manifest));
    }
    InstalledMod unusable;
    unusable.id = "unusable";
    unusable.problem = "manifest.json is not valid JSON";
    all.push_back(unusable);

    const auto plan = [&](std::vector<std::string> enabled) { return PlanMods(all, enabled, Europe()); };
    using Set = std::vector<std::string>;
    CHECK(Ids(plan({})) == Set{});
    CHECK((Ids(plan({"needy", "base"})) == Set{"base", "needy"})); // different resources
    CHECK(Has(ReasonFor(plan({"needy"}), "needy"), "requires the mod \"base\""));
    CHECK(Ids(plan({"ring-1", "ring-2"})) == Set{} && Has(ReasonFor(plan({"ring-1", "ring-2"}), "ring-1"), "require it in turn"));
    CHECK(Has(ReasonFor(plan({"gone"}), "gone"), "not installed"));
    CHECK(Has(ReasonFor(plan({"usa"}), "usa"), Europe().label));
    CHECK(ReasonFor(plan({"unusable"}), "unusable") == unusable.problem);
    CHECK(Has(ReasonFor(plan({"hostile", "needy", "base"}), "needy"), "does not work together"));
    // The higher priority stays, and what needed the other one goes with it.
    const ModPlan both = plan({"base", "same", "needy"});
    CHECK(Ids(both) == Set{"same"});
    CHECK(Has(ReasonFor(both, "base"), "both replace gui/b.ftx") && Has(ReasonFor(both, "needy"), "base"));
    CHECK(both.skipped.size() == 2);

    // Whatever the order they are enabled or installed in, the result is the same.
    Set enabled = {"base", "hostile", "needy", "ring-1", "same", "usa"};
    const Set wanted = Ids(plan(enabled));
    int orders = 0;
    do {
        std::vector<InstalledMod> shuffled = all;
        std::rotate(shuffled.begin(), shuffled.begin() + orders % int(all.size()), shuffled.end());
        CHECK(Ids(PlanMods(shuffled, enabled, Europe())) == wanted);
    } while (std::next_permutation(enabled.begin(), enabled.end()) && ++orders < 120);

    const ModPlan unfit = PlanMods(all, Set{"base", "needy"}, Europe(), [](const InstalledMod& mod) { return mod.id == "base" ? "too old" : ""; });
    CHECK(unfit.applied.empty() && ReasonFor(unfit, "base") == "too old");
}

void EnablingAMod() {
    std::vector<InstalledMod> all;
    for (const ModManifest& manifest : {Replacing("a", "gui/a.ftx"), Replacing("b", "gui/a.ftx"), Replacing("c", "gui/a.ftx", 9), Replacing("d", "gui/d.ftx"),
                                        MadeUpTranslation("t1").manifest, MadeUpTranslation("t2").manifest}) {
        all.push_back(Installed(manifest));
    }
    using Set = std::vector<std::string>;
    CHECK(EnableProblem(all, Set{}, "a", Europe()).empty());
    CHECK(EnableProblem(all, Set{"a"}, "a", Europe()).empty()); // repeated
    CHECK(EnableProblem(all, Set{"a"}, "d", Europe()).empty());
    CHECK(Has(EnableProblem(all, Set{"a"}, "b", Europe()), "gui/a.ftx"));
    // One that would win over an enabled mod is refused too: nothing is switched off silently.
    CHECK(Has(EnableProblem(all, Set{"a"}, "c", Europe()), "Mod a would stop working"));
    CHECK(Has(EnableProblem(all, Set{"t1"}, "t2", Europe()), "one translation"));
    CHECK(Has(EnableProblem(all, Set{}, "gone", Europe()), "not installed"));
    ModManifest letters = Replacing("l1", "gui/l1.ftx"), more = Replacing("l2", "gui/l2.ftx");
    letters.glyphs = {{0, 0xE3, {1}}};
    more.glyphs = {{0, 0xE3, {1}}, {1, 0xE3, {2}}};
    CHECK(ConflictBetween(letters, more, Europe()).empty());
    more.glyphs[0].data = {9};
    CHECK(Has(ConflictBetween(letters, more, Europe()), "same letters"));
}

// ------------------------------------------------------------- what the game reads ---

void OverlaidGame() {
    const ModPort port;
    ModSource mod = MadeUpTranslation();
    AddFile(mod, kLetters, Texture("more letters"), Texture("letters"));
    AddFile(mod, kFontFile, FontFile("a much longer font " + std::string(9000, 'n')), FontFile("game"));
    PutMod(port.mods, mod);
    const auto session = port.Session({mod.manifest.id});
    CHECK((Ids(session->plan) == std::vector<std::string>{mod.manifest.id}));
    CHECK(session->plan.translation && session->language->key == "english" && session->read_again == 1);
    const SeenGame seen(*session, Europe());
    REQUIRE(seen.error.empty());
    CHECK(seen.overlay.archives.size() == 1 && seen.overlay.notes.empty() && seen.overlay.painted == 0);
    for (const ModResource& resource : mod.manifest.resources) {
        CHECK(seen.Entry(resource.path) == mod.files.at(resource.file));
    }
    for (const ArchiveEntry& entry : TextEntries("English")) {
        const bool replaced = std::any_of(mod.manifest.resources.begin(), mod.manifest.resources.end(), [&](const ModResource& r) {
            return session->game.Find(r.path).entry == session->game.Find(entry.path).entry;
        });
        CHECK(replaced || seen.Entry(entry.path) == entry.data);
    }
    // The files of the mod are read where they are; only the archive's own tables are kept in memory.
    size_t in_memory = 0;
    for (const auto& piece : seen.overlay.archives[0].pieces) {
        in_memory += piece.data ? piece.data->size() : 0;
    }
    CHECK(in_memory < 8192);

    const auto again = port.Session({mod.manifest.id});
    CHECK(again->read_again == 0 && Ids(again->plan) == Ids(session->plan));
    const auto off = port.Session({});
    CHECK(off->plan.applied.empty() && off->plan.skipped.empty());
    const auto original = port.Session({"absent"});
    const SeenGame own(*original, Europe());
    CHECK(original->plan.applied.empty() && own.overlay.archives.empty() && own.Entry(kTips) == Table(Tips("English")));
    CHECK(port.RestIntact());
}

void SeveralArchives() {
    const ModPort port({"CUSA19620-1.00", "CUSA19620-1.01"});
    ModSource mod = EmptyMod("everything", ModType::kResources, {"CUSA19620-1.01"});
    AddFile(mod, kMessages, Table(Messages("Newer", kMessages101)), Table(Messages("English", kMessages101)));
    AddFile(mod, kTips, Table(Tips("Newer")), Table(Tips("English")));
    AddFile(mod, kManual, Texture("a manual", Texture("newer manual").size()), Texture("newer manual"));
    PutMod(port.mods, mod);
    const auto session = port.Session({"everything"}, "english", "CUSA19620-1.01");
    REQUIRE(session->plan.applied.size() == 1);
    REQUIRE(session->game.archives().size() == 2);
    const SeenGame seen(*session, Build("CUSA19620-1.01"));
    REQUIRE(seen.error.empty());
    // Both archives give the mod's file, so it does not matter which of them the game looks into.
    CHECK(seen.overlay.archives.size() == 2);
    for (const size_t archive : {size_t(0), size_t(1)}) {
        CHECK(seen.EntryOf(archive, kMessages) == Table(Messages("Newer", kMessages101)));
        CHECK(seen.EntryOf(archive, kManual) == Texture("a manual"));
    }
    CHECK(seen.Entry(kTips) == Table(Tips("Newer")));

    // In French the same mod is laid over the French archive as well.
    ModSource french = EmptyMod("in-french");
    AddFile(french, kTips, Table(Tips("Newer")), Table(Tips("French")));
    PutMod(port.mods, french);
    const auto in_french = port.Session({"in-french"}, "french");
    REQUIRE(in_french->plan.applied.size() == 1);
    CHECK(in_french->language->key == "french" && SeenGame(*in_french, Europe()).Entry(kTips) == Table(Tips("Newer")));
    CHECK(Has(ReasonFor(port.Session({"in-french"}, "english")->plan, "in-french"), "not the file the mod was made for"));
    CHECK(port.RestIntact());
}

void UnfitMods() {
    const ModPort port;
    const auto reason = [&](const ModSource& mod, std::string_view language = "english") {
        PutMod(port.mods, mod);
        const auto session = port.Session({mod.manifest.id}, language);
        CHECK(session->plan.applied.empty());
        return ReasonFor(session->plan, mod.manifest.id);
    };
    ModSource mod = EmptyMod("unknown-entry");
    AddFile(mod, "fms/other.fms", Table(Tips("x")));
    CHECK(Has(reason(mod), "has no fms/other.fms"));
    mod = EmptyMod("fewer-records");
    AddFile(mod, kTips, Table({"one"}));
    CHECK(Has(reason(mod), "has 1 texts and the installed game's has 4"));
    mod = EmptyMod("other-size");
    AddFile(mod, kLetters, Texture("letters", 8192));
    CHECK(Has(reason(mod), "another size"));
    mod = EmptyMod("other-source");
    AddFile(mod, kTips, Table(Tips("Synthetic")), Table(Tips("German")));
    CHECK(Has(reason(mod), "not the file the mod was made for"));
    mod = EmptyMod("no-table");
    AddFile(mod, kTips, "no table at all, but a whole file" + std::string(64, '.'));
    CHECK(Has(reason(mod), "resources/fms/tips.fms"));
    mod = MadeUpTranslation("letters-too");
    mod.manifest.glyphs = {{0, 0xE3, {1}}};
    CHECK(Has(reason(mod), "letter tables")); // the made-up boot image has none
    // Japan and Asia draw their texts with two of the three fonts.
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string_view title(build.title_id);
        const bool western = title == "CUSA19610" || title == "CUSA19620";
        for (const TextLanguage& language : build.text_languages) {
            ModSource letters = EmptyMod("letters", ModType::kTranslation, {BuildKey(build)});
            letters.manifest.replaces_language = std::string(language.key);
            AddFile(letters, "fms/other.fms", Table(Tips("x")));
            for (size_t font = 0; font < GlyphFonts().size(); ++font) {
                InstalledMod installed;
                installed.manifest = letters.manifest;
                installed.manifest.glyphs = {{uint8_t(font), 0xE3, {1}}};
                const bool refused = Has(FitProblem(installed, build, LanguageArchives()), "letters of a font that is not in");
                CHECK(refused == (GlyphFonts()[font].name == "fontdigi" && !western));
            }
        }
    }
    mod = EmptyMod("english-only");
    mod.manifest.replaces_language = "english";
    AddFile(mod, kTips, Table(Tips("Synthetic")));
    CHECK(Has(reason(mod, "french"), "the game is in French"));

    // A translation that cannot be used gives way to the player's own language, and the other mods stay.
    ModSource bad = MadeUpTranslation("bad-translation");
    bad.manifest.replaces_language = "french";
    ModSource good = EmptyMod("good");
    AddFile(good, kLetters, Texture("good letters"), Texture("letters"));
    PutMod(port.mods, bad);
    PutMod(port.mods, good);
    const auto session = port.Session({"bad-translation", "good"});
    CHECK((Ids(session->plan) == std::vector<std::string>{"good"}) && !session->plan.translation && session->language->key == "english");
    CHECK(!ReasonFor(session->plan, "bad-translation").empty());
    CHECK(port.RestIntact());
}

void CachedChecks() {
    const ModPort port({"CUSA19620-1.00", "CUSA19620-1.01"});
    ModSource mod = MadeUpTranslation();
    const fs::path folder = PutMod(port.mods, mod);
    const auto used = [&](size_t read_again) {
        const auto session = port.Session({mod.manifest.id});
        CHECK(session->read_again == read_again);
        return !session->plan.applied.empty();
    };
    CHECK(used(1) && used(0));
    // A file changed by hand is seen although its size is the same.
    const fs::path file = folder / "resources" / "fms" / "tips.fms";
    const std::string own = Read(file);
    std::string changed = own;
    changed[0x40] = 'Z';
    Write(file, changed);
    fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(5));
    CHECK(!used(1) && !used(1));
    Write(file, own);
    fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(9));
    CHECK(used(1) && used(0));
    // So is another manifest, a cache of another kind and one that is damaged.
    mod.manifest.description = "Changed.";
    Write(folder / kManifestFile, WriteManifest(mod.manifest));
    CHECK(used(1) && used(0));
    const fs::path cache = port.mods / ".cache" / (mod.manifest.id + ".txt");
    const std::string kept = Read(cache);
    for (const std::string& contents : {std::string(), std::string("13S-MOD-CACHE-0\n") + kept.substr(kept.find('\n') + 1), std::string(5000, 'x')}) {
        Write(cache, contents);
        CHECK(used(1) && used(0));
    }
    // What was verified for one build says nothing of another.
    const std::vector<InstalledMod> installed = ListMods(port.mods);
    ModCache of_mod(port.mods, installed.at(0));
    const std::string fingerprint = port.Session({mod.manifest.id})->game.Fingerprint();
    CHECK(of_mod.files_verified() && of_mod.game_verified("CUSA19620-1.00", fingerprint));
    CHECK(!of_mod.game_verified("CUSA19620-1.01", fingerprint) && !of_mod.game_verified("CUSA19620-1.00", "another") && !of_mod.game_verified("CUSA19620-1.00", ""));
    // A game whose archive changed is compared again, and the mod refused when it is another one.
    const fs::path archive = port.port.Paths(Europe()).app0 / "ROBO_US.CPK";
    std::vector<ArchiveEntry> entries = TextEntries("English");
    entries[1].data = Table(Tips("Patched English"));
    Write(archive, Archive(entries));
    CHECK(!used(0));
    Write(archive, Archive(TextEntries("English")));
    CHECK(used(0));
}

// ----------------------------------------------------------- controller icons ---

BlockPatchTarget IconsFor(const std::string& name, const std::string& before, const std::vector<uint32_t>& offsets, char icon) {
    BlockPatchTarget target{"ROBO_US.CPK", name, uint32_t(before.size()), Crc32(Bytes(before)), 0, {}};
    std::string after = before;
    for (const uint32_t offset : offsets) {
        BlockRun run;
        run.offset = offset;
        run.data.fill(uint8_t(icon));
        after.replace(offset, 16, std::string(16, icon));
        target.runs.push_back(run);
    }
    target.crc_after = Crc32(Bytes(after));
    return target;
}

void PaintedIcons() {
    const std::string own = Texture("buttons");
    const BlockPatch build{{IconsFor("GUI/Interface.ftx", own, {64, 1024}, 'X')}};
    std::string translated = own;
    translated.replace(2048, 16, "translated words");
    const BlockPatch made{{IconsFor("Manual/Manual01.ftx", translated, {512}, 'R')}};
    const auto paint = [&](const std::string& path, std::string& texture, const std::string& game) {
        std::vector<uint8_t> bytes = Bytes(texture);
        const PaintResult result = PaintPrompts("ROBO_US.CPK", path, build, made, [&] { return Bytes(game); }, bytes);
        texture = Text(bytes);
        return result;
    };
    // The game's own picture where the icons go: painted, and the words stay.
    std::string texture = translated;
    CHECK(paint(kButtons, texture, own) == PaintResult::kPainted);
    CHECK(texture.substr(64, 16) == std::string(16, 'X') && texture.substr(1024, 16) == std::string(16, 'X') && texture.substr(2048, 16) == "translated words");
    size_t changed = 0;
    for (size_t i = 0; i < own.size(); ++i) {
        changed += texture[i] != translated[i];
    }
    CHECK(changed <= 32);
    // The mod's own art under an icon is neither painted over nor lost silently.
    std::string art = own;
    art.replace(1030, 3, "ART");
    const std::string kept = art;
    CHECK(paint(kButtons, art, own) == PaintResult::kOwnArt && art == kept);
    // A picture with a patch of its own.
    texture = translated;
    CHECK(paint(kManual, texture, own) == PaintResult::kPainted && texture.substr(512, 16) == std::string(16, 'R'));
    texture = translated + "";
    texture[9] ^= 1;
    CHECK(paint(kManual, texture, own) == PaintResult::kOwnArt);
    // Another game file than the patch was made for, and one that cannot be read.
    texture = translated;
    CHECK(paint(kButtons, texture, translated) == PaintResult::kOwnArt && texture == translated);
    CHECK(paint(kButtons, texture, "") == PaintResult::kUnreadable && texture == translated);
    CHECK(ParseBlockPatch(TranslatedPromptsPatch()).has_value());
}

void IconsUnderAMod() {
    const ModPort port;
    ModSource mod = MadeUpTranslation();
    std::string art = Texture("buttons");
    art.replace(1024, 9, "other art");
    AddFile(mod, kButtons, art, Texture("buttons"));
    PutMod(port.mods, mod);
    const fs::path archive = port.port.Paths(Europe()).app0 / "ROBO_US.CPK";
    const std::string before = Read(archive);
    const std::string fingerprint = port.Session({mod.manifest.id})->game.Fingerprint();
    const BlockPatch icons{{IconsFor("GUI/Interface.ftx", Texture("buttons"), {1024}, 'X')}};

    for (int round = 0; round < 3; ++round) {
        const About about("round " + std::to_string(round));
        REQUIRE(ApplyBlockPatch(archive, icons).ok);
        const auto with_icons = port.Session({mod.manifest.id});
        CHECK(with_icons->read_again == 0 && with_icons->game.Fingerprint() == fingerprint); // switching icons is no other game
        const SeenGame seen(*with_icons, Europe());
        REQUIRE(seen.error.empty());
        CHECK(seen.Entry(kTips) == Table(Tips("Synthetic")) && seen.Entry(kButtons) == art);
        CHECK(seen.overlay.notes.size() == 1 && Has(seen.overlay.notes[0], kButtons)); // said, not dropped silently
        // Without the mod the icons the player chose are there.
        const auto without = port.Session({"absent"});
        CHECK(SeenGame(*without, Europe()).Entry(kButtons).substr(1024, 16) == std::string(16, 'X'));

        REQUIRE(RevertBlockPatch(archive).ok);
        CHECK(Read(archive) == before);
        const auto back = port.Session({mod.manifest.id});
        const SeenGame own(*back, Europe());
        CHECK(own.overlay.notes.empty() && own.Entry(kButtons) == art && own.Entry(kTips) == Table(Tips("Synthetic")));
    }
    CHECK(ReadTree(port.mods / mod.manifest.id) == ModFiles(mod));
}

// ----------------------------------------------------------- the game's start ---

struct Registered {
    std::string guest;
    uint64_t length = 0;
    size_t files = 0, tables = 0;
};
std::vector<Registered> registered;
int cleared = 0, fail_after = -1;

int Register(const char* guest, uint64_t length, const RuntimeFilePatch* patches, size_t count) {
    if (fail_after >= 0 && int(registered.size()) >= fail_after) {
        return -1;
    }
    Registered& archive = registered.emplace_back(Registered{guest, length});
    for (size_t i = 0; i < count; ++i) {
        CHECK(patches[i].offset + patches[i].size <= length && !patches[i].data != !patches[i].file);
        CHECK(patches[i].data || fs::file_size(PathFromUtf8(patches[i].file)) == patches[i].size);
        ++(patches[i].data ? archive.tables : archive.files);
    }
    return 0;
}
void Clear() {
    registered.clear();
    ++cleared;
}

// What the loader calls, with the launcher nowhere in it. The result is the language the game is told.
int StartGame(const ModPort& port, std::vector<unsigned char>& image) {
    registered.clear();
    cleared = 0;
    const GamePaths paths = port.port.Paths(Europe());
    const std::string settings = Utf8(port.port.folder() / "user" / "tsr.ini"), app0 = Utf8(paths.app0), image_dir = Utf8(paths.image_dir);
    const TsrModsStart start{settings.c_str(), app0.c_str(), image_dir.c_str(), image.data(), image.size(), Register, Clear};
    return tsr_mods_start(&start);
}

void StartingTheGame() {
    const ModPort port;
    const GameBuild& real = RealBuild(Europe());
    Write(port.port.Paths(Europe()).image_dir / "image.json",
          std::string("{\"title_id\": \"") + real.title_id + "\", \"app_ver\": \"" + FinishedLayer(real).app_ver + "\", \"eboot_sha256\": \"" + real.eboot_sha256 + "\"}");
    std::vector<unsigned char> image(4096, 0x5A);
    const std::vector<unsigned char> own_image = image;
    LauncherSettings settings(port.port.folder() / "user" / "tsr.ini");
    ModSource mod = MadeUpTranslation();
    mod.manifest.replaces_language = "french"; // French is another number on the console
    mod.manifest.resources[0].sources[0].second = Sha256(Table(Messages("French")));
    mod.manifest.resources[1].sources[0].second = Sha256(Table(Tips("French")));
    PutMod(port.mods, mod);
    CHECK(StartGame(port, image) == -1 && registered.empty()); // installed, none enabled

    REQUIRE(settings.SaveNow({{kEnabledModsKey, mod.manifest.id}, {"launcher", "0"}}));
    const TextLanguage* french = LanguageNamed(Europe(), "french");
    REQUIRE(french != nullptr);
    CHECK(StartGame(port, image) == french->ps4_id);
    REQUIRE(registered.size() == 2);
    CHECK(registered[0].guest == "/app0/ROBO_US.CPK" && registered[1].guest == "/app0/ROBO_FR.CPK");
    CHECK(registered[0].files == 2 && registered[0].tables > 0 && registered[0].length > fs::file_size(port.port.Paths(Europe()).app0 / "ROBO_US.CPK"));
    CHECK(image == own_image && cleared == 0);

    // Whatever goes wrong, the game starts with its own files and without half of a mod.
    fail_after = 1;
    CHECK(StartGame(port, image) == -1 && registered.empty() && cleared == 1);
    fail_after = -1;
    Write(port.mods / mod.manifest.id / "resources" / "fms" / "tips.fms", "damaged");
    CHECK(StartGame(port, image) == -1 && registered.empty());
    CHECK(Remove(port.mods / mod.manifest.id));
    CHECK(StartGame(port, image) == -1 && registered.empty()); // removed by hand while enabled
    CHECK(LauncherSettings(settings.file()).Get(kEnabledModsKey) == mod.manifest.id);
    CHECK(tsr_mods_start(nullptr) == -1);
    CHECK(image == own_image);
}

// ------------------------------------------------------------------ reports ---

void ReportOfMods() {
    const TempFolder temp;
    const std::vector<std::string> lines = {
        "Mods: 3 installed, 2 enabled, 1 in use, 0 checked again",
        "Mods: not used: old-mod: it is not for CUSA19620 1.00 Europe",
        "Mods: not used: other-mod: conflict with Made-up: both replace fms/tips.fms",
        "Mods: in use: made-up-translation 1.0, 2 files, 0 letter records, shown in place of English",
        "Mods: gui/interface.ftx in ROBO_US.CPK keeps the controller icons of Made-up: the Xbox icons do not fit its picture"};
    std::string log = "13 Sentinels: Aegis Rim 0.1.0\nSettings: file C:\\Users\\ana.silva\\Games\\13S\\user\\tsr.ini\n";
    for (const std::string& line : lines) {
        log += line + "\n";
    }
    PrivateFacts facts;
    facts.user_names = {"ana.silva"};
    facts.profile_folders = {"C:\\Users\\ana.silva"};
    facts.install_folders = {"C:\\Users\\ana.silva\\Games\\13S"};
    ReportFacts about_game;
    about_game.launcher_version = "0.1.0";
    about_game.game_build = Europe().label;
    about_game.cusa = "CUSA19620";
    about_game.game_version = "1.00";
    for (const bool long_run : {false, true}) {
        const About about(long_run ? "a long log" : "a short log");
        std::string text = log;
        for (int i = 0; long_run && text.size() < 700 * 1024; ++i) {
            text += "frame " + std::to_string(i) + " presented, nothing unusual here\n";
        }
        const fs::path file = temp.path() / (long_run ? "13_sentinels_aegis_rim_002.log" : "13_sentinels_aegis_rim_001.log");
        Write(file, text);
        GameLog game_log;
        game_log.path = file;
        game_log.name = Utf8(file.filename());
        const auto package = BuildIncidentPackage("The game shows the wrong words on the title screen.", game_log, about_game, facts);
        REQUIRE(package.has_value());
        const std::string& sent = package->Value("log_text");
        for (const std::string& line : lines) {
            CHECK(Has(sent, line + "\n"));
        }
        CHECK(sent.size() <= kMostLogBytes && !Has(sent, "ana.silva"));
        CHECK(sent.find(lines[0]) == sent.rfind(lines[0]));
        CHECK(package->Value("log_clipped") == (long_run ? "yes" : "no"));
    }
}

// The importer's own lines go to the launcher's log: nothing of the player's folders, nothing of the texts.
void PrivacyOfMods() {
    const ModPort port;
    const fs::path source = port.port.Source("Ana Silva", TranslationPackage());
    const ImportResult result = port.Import(source);
    REQUIRE(result.status == ImportStatus::kInstalled);
    std::string all;
    for (const std::string& line : result.log) {
        all += line + "\n";
    }
    const InstallMessage message = DescribeImport(result);
    all += message.title + message.text;
    CHECK(!result.log.empty() && Has(all, "eboot.bin SHA-256") && Has(all, "content digest"));
    CHECK(!Has(all, "Ana Silva") && !Has(all, Utf8(port.port.temp())) && !Has(all, "Synthetic"));
}

constexpr Scenario kScenarios[] = {
    {56, "archives: original, compressed and uncompressed entries, a missing one", ArchiveReading},
    {59, "CRILAYLA: every kind of data, truncated and damaged streams", ArchiveCompression},
    {61, "archives: truncated, damaged tables, entries out of bounds", ArchiveDamage},
    {67, "archives: replacements of any size, every other entry and the original file as before", ArchiveReplacement},
    {68, "text tables: round trip, damage, values the game fills in, renumbering", TextTables},
    {71, "manifest: written and read back", ManifestRoundTrip},
    {73, "manifest: invalid ones, unknown formats, paths outside the mod", ManifestRefusals},
    {74, "paths and ids a mod can use", Paths},
    {201, "mod ids: hyphens, spaces, repeats, names of Windows devices, order", ModIds},
    {75, "the mods folder: missing and invalid manifests, wrong names, changed and missing files", FolderStates},
    {47, "the mods folder: links are refused and never followed", FolderLinks},
    {76, "which mods are used: other builds, dependencies, cycles, conflicts, the same result in any order", PlansOfMods},
    {80, "enabling: repeated, conflicts, letters, nothing switched off silently", EnablingAMod},
    {69, "the game reads the mod's files and its own for the rest", OverlaidGame},
    {85, "another build, an update's archives and another language", SeveralArchives},
    {162, "mods that do not fit the installed game are refused with the reason", UnfitMods},
    {39, "what was verified is not read again, and any change is seen", CachedChecks},
    {87, "Xbox icons painted on a mod's texture, or its own art kept", PaintedIcons},
    {90, "icons switched again and again under a mod", IconsUnderAMod},
    {100, "the game's start without the launcher, and with everything that can fail", StartingTheGame},
    {146, "the bug report names the mods in use, conflicts and reasons", ReportOfMods},
    {149, "logs without personal paths or translated texts", PrivacyOfMods},
};

} // namespace

int main() { return RunScenarios("mods", kScenarios); }
