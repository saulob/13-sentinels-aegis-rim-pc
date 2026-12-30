// What the translation's tests keep of the game: small packs instead of archives, read as if the archives were there, and a guard
// that refuses a copy before it is made. Everything here is made up and small; no size of a real archive is ever written.
#include "ptbr_lab.h"

#include "announced.h"
#include "ptbr_real_files.h"
#include "storage_guard.h"
#include "text_packs.h"
#include "virtual_archive.h"

using namespace ptbr;

extern "C" {
uintptr_t runtime_lookup(const void*, size_t, const char*) { return 0; }
int32_t runtime_guest_errno(int error) { return error; }
int32_t* runtime_errno(void) {
    static thread_local int32_t value;
    return &value;
}
}

namespace {

constexpr uint64_t kRealArchive = 3860292400; // only ever a number here

std::string Refusal(const std::function<void()>& attempt) {
    try {
        attempt();
    } catch (const storage::Refused& refused) {
        return refused.what();
    }
    return {};
}

// ------------------------------------------------------------------- guard ---

void WholeArchives() {
    const TempFolder temp;
    storage::Guard guard(temp.path());
    for (const char* name : {"updates/CUSA19610-1.02/ROBO_US.CPK", "updates/notes.bin", "pt-BR/ROBO_US", "build/ROBO_US.dat"}) {
        const About about(name);
        const std::string why = Refusal([&] { guard.Allow(temp.path() / name, kRealArchive, "taking texts", "packs"); });
        CHECK(Has(why, fs::path(name).filename().string()) && Has(why, std::to_string(kRealArchive)) && Has(why, "stage taking texts") && Has(why, "component packs"));
    }
    // A small one is one as well, whatever its name.
    for (const std::string& bytes : {std::string("CPK \0\0\0\0", 8), std::string("\x7F" "CNT\0\0\0\0", 8)}) {
        for (const char* name : {"ROBO_US.CPK", "texts.bin", "picture.png", "none"}) {
            CHECK(!Refusal([&] { guard.Write(temp.path() / name, bytes, "a copy", "tests"); }).empty());
        }
    }
    CHECK(ReadTree(temp.path()).empty() && guard.written == 0 && guard.refused == 12);
}

void OtherPlaces() {
    const TempFolder temp;
    const fs::path cache = temp.path() / "localization";
    storage::Guard guard(cache);
    for (const fs::path& file : {cache / "games" / "CUSA19610-1.02" / "ROBO_US.CPK", cache / "games" / "small.txt", cache / ".." / "elsewhere.bin", temp.path() / "copies.bin", cache}) {
        const About about(Utf8(file.lexically_relative(temp.path())));
        CHECK(!Refusal([&] { guard.Write(file, "x", "another place", "tests"); }).empty());
    }
    CHECK(ReadTree(temp.path()).empty());
    guard.Write(cache / "updates" / "a.json", "{}", "a report", "tests");
    CHECK(Read(cache / "updates" / "a.json") == "{}" && guard.files == 1);
}

void Growth() {
    const TempFolder temp;
    storage::Guard guard(temp.path(), {.file = 1000, .run = 2500});
    const std::string kilobyte(1000, 'x');
    guard.Write(temp.path() / "1", kilobyte, "growing", "tests");
    guard.Write(temp.path() / "2", kilobyte, "growing", "tests");
    CHECK(Has(Refusal([&] { guard.Write(temp.path() / "3", kilobyte, "growing", "tests"); }), "2500 bytes a run"));
    CHECK(Has(Refusal([&] { guard.Write(temp.path() / "4", kilobyte + "x", "growing", "tests"); }), "1000 bytes a file"));
    CHECK(ReadTree(temp.path()).size() == 2 && guard.written == 2000 && guard.largest == 1000);
}

void LinksAreNotFollowed() {
    const TempFolder temp;
    const fs::path cache = temp.path() / "cache", outside = temp.path() / "player";
    Write(outside / "ROBO_US.CPK", "the player's archive");
    Write(outside / "save.dat", "the player's save");
    fs::create_directories(cache);
    LinkFolder(outside, cache / "updates");
    storage::Guard guard(cache);
    CHECK(Has(Refusal([&] { guard.Write(cache / "updates" / "save.dat", "x", "through a link", "tests"); }), "link"));
    CHECK(Has(Refusal([&] { guard.Write(cache / "updates" / "new.json", "x", "through a link", "tests"); }), "link"));
    CHECK(!packs::RemoveFormat2(cache / "updates"));
    installfs::FsError error;
    CHECK(installfs::RemoveTree(cache / "updates", error)); // the link alone
    CHECK(Read(outside / "save.dat") == "the player's save" && Read(outside / "ROBO_US.CPK") == "the player's archive");

    // Another name of the player's file: writing would change both.
    CHECK(installfs::HardLink(outside / "save.dat", cache / "known.json", error));
    CHECK(Has(Refusal([&] { guard.Write(cache / "known.json", "x", "through a second name", "tests"); }), "shares its contents"));
    CHECK(Read(outside / "save.dat") == "the player's save" && guard.written == 0);
}

void CutWrites() {
    const TempFolder temp;
    storage::Guard guard(temp.path());
    const fs::path file = temp.path() / "index.json";
    guard.Write(file, "the one before", "a report", "tests");
    for (const std::string_view stop : {"create file", "write", "flush", "rename"}) {
        const About about{std::string(stop)};
        installfs::SetFaultHookForTesting([&](std::string_view operation, const fs::path&) { return operation == stop ? std::make_error_code(std::errc::no_space_on_device) : std::error_code(); });
        bool failed = false;
        try {
            guard.Write(file, "the next one", "a report", "tests");
        } catch (const std::runtime_error&) {
            failed = true;
        }
        installfs::SetFaultHookForTesting({});
        CHECK(failed && ReadTree(temp.path()) == Files({{"index.json", "the one before"}}));
    }
}

// The same operations by a writer that asks nobody: what they leave is found, so a guard that let them pass would be too.
void UnguardedCopiesAreFound() {
    const storage::Limits small{.file = 4096, .run = 8192};
    const auto problems = [&](const std::function<void(const fs::path&)>& leave) {
        const TempFolder temp;
        const fs::path cache = temp.path() / "cache";
        Write(cache / "pt-BR" / "report.md", "a report");
        CHECK(storage::UsageOf(cache, small).problems.empty());
        leave(cache);
        return storage::UsageOf(cache, small).problems.size();
    };
    CHECK(problems([](const fs::path& cache) { Write(cache / "updates" / "ROBO_US.dat", "CPK and the rest"); }) == 1);
    CHECK(problems([](const fs::path& cache) { Write(cache / "games" / "empty.txt", ""); }) == 1);
    CHECK(problems([](const fs::path& cache) { Write(cache / "large.bin", std::string(4097, 'x')); }) == 1);
    CHECK(problems([](const fs::path& cache) {
        for (const char* name : {"1", "2", "3"}) Write(cache / name, std::string(4000, 'x'));
    }) == 1);
    CHECK(problems([](const fs::path& cache) {
        installfs::FsError error;
        Write(cache.parent_path() / "original.bin", "the player's");
        CHECK(installfs::HardLink(cache.parent_path() / "original.bin", cache / "copy.bin", error));
    }) == 1);
    CHECK(problems([](const fs::path& cache) {
        fs::create_directories(cache.parent_path() / "player");
        LinkFolder(cache.parent_path() / "player", cache / "elsewhere");
    }) == 1);
}

// ------------------------------------------------------------------- packs ---

// An archive with texts, small files and one that no tool reads, larger than all of them.
struct MadeArchive {
    MadeArchive(const std::string& archive_name, const std::string& language, size_t left = 400000) : name(archive_name) {
        std::vector<ArchiveEntry> entries = TextEntries(language);
        entries.push_back({"Sound/music.awb", std::string(left, 'm')});
        bytes = Archive(entries);
        std::istringstream in(bytes);
        REQUIRE(read.OpenStream(in));
    }
    packs::ReadStored Reader() const {
        return [this](uint64_t offset, uint64_t size, std::vector<uint8_t>& out) {
            ++reads;
            const std::string part = bytes.substr(size_t(offset), size_t(size));
            out.assign(part.begin(), part.end());
            return part.size() == size;
        };
    }
    std::string name, bytes;
    CpkArchive read;
    mutable int reads = 0;
};

void PacksReadAsTheirArchives() {
    const TempFolder temp;
    const MadeArchive made("ROBO_US.CPK", "English");
    Write(temp.path() / "game" / made.name, made.bytes);
    storage::Guard guard(temp.path() / "cache");
    const std::string id = packs::Make(guard, temp.path() / "cache", made.name, made.read, made.Reader());
    const auto pack = packs::Open(temp.path() / "cache", id);
    REQUIRE(pack.has_value());
    CHECK(pack->length == made.bytes.size() && guard.written < made.bytes.size() / 2);

    const virtual_archive::Archive installed = virtual_archive::OfInstalled(temp.path() / "game" / made.name);
    for (const bool from_pack : {true, false}) {
        const About about(from_pack ? "out of a pack" : "out of an installed game");
        const auto archive = std::make_shared<const virtual_archive::Archive>(from_pack ? *pack : installed);
        CpkArchive again;
        virtual_archive::Stream stream(archive);
        REQUIRE(again.OpenStream(stream));
        CHECK(again.StoredToc() == made.read.StoredToc() && again.entries().size() == made.read.entries().size() && again.length() == made.bytes.size());
        size_t same = 0;
        for (const CpkEntry& entry : made.read.entries()) {
            std::vector<uint8_t> stored(entry.size);
            const bool taken = !from_pack || entry.path != "Sound/music.awb";
            CHECK(archive->Read(entry.offset, stored.data(), stored.size()) == taken);
            same += taken && Text(stored) == made.bytes.substr(size_t(entry.offset), entry.size);
        }
        CHECK(same == made.read.entries().size() - from_pack);
        // A stream ends at a hole instead of giving zeros for it.
        const CpkEntry& left = *made.read.Find("Sound/music.awb");
        stream.clear();
        stream.seekg(std::streamoff(left.offset));
        std::string part(16, '?');
        stream.read(part.data(), 16);
        CHECK(stream.gcount() == (from_pack ? 0 : 16));
    }
}

void BrokenPacks() {
    const TempFolder temp;
    storage::Guard guard(temp.path());
    const MadeArchive made("ROBO_US.CPK", "English");
    const std::string id = packs::Make(guard, temp.path(), made.name, made.read, made.Reader());
    const std::string bytes = Read(temp.path() / (id + ".bin")), index = Read(temp.path() / (id + ".json"));
    const auto is_whole = [&](const std::optional<std::string>& data, const std::optional<std::string>& rows) {
        for (const auto& [name, contents] : {std::pair(id + ".bin", data), std::pair(id + ".json", rows)}) {
            if (contents) Write(temp.path() / name, *contents);
            else fs::remove(temp.path() / name);
        }
        return packs::Open(temp.path(), id).has_value();
    };
    const auto with = [](std::string text, const std::string& before, const std::string& after) {
        REQUIRE(text.find(before) != std::string::npos);
        return text.replace(text.find(before), before.size(), after);
    };
    std::string changed = bytes;
    changed[changed.size() / 2] = char(changed[changed.size() / 2] ^ 1);
    CHECK(is_whole(bytes, index));
    CHECK(!is_whole(bytes, std::nullopt)); // cut short before the index, which is written last
    CHECK(!is_whole(std::nullopt, index) && !is_whole(bytes.substr(0, bytes.size() - 1), index) && !is_whole(bytes + "x", index) && !is_whole(changed, index));
    CHECK(!is_whole(bytes, index.substr(0, index.size() / 2)) && !is_whole(bytes, "") && !is_whole(bytes, "[]"));
    CHECK(!is_whole(bytes, with(index, "\"format\": 3", "\"format\": 2")) && !is_whole(bytes, with(index, "ROBO_US.CPK", "ROBO_FR.CPK")));
    CHECK(!is_whole(bytes, with(index, "\"toc_sha256\": \"", "\"toc_sha256\": \"0")));
    CHECK(is_whole(bytes, index) && !packs::Open(temp.path(), "ROBO_US-0000000000000000").has_value() && !packs::Open(temp.path(), "").has_value());
}

// Two versions with one archive share its pack; what is whole is not written again, and what is not is made alone.
void PacksAreMadeOnce() {
    const TempFolder temp;
    const fs::path archives = temp.path() / "updates" / "archives", updates = temp.path() / "updates";
    storage::Guard guard(temp.path());
    const MadeArchive shared("ROBO_PATCH_US.CPK", "English"), other("ROBO_PATCH2_US.CPK", "French");
    const auto prepare = [&] {
        int made = 0;
        for (const auto& [key, archive] : {std::pair("CUSA19610-1.01", &shared), std::pair("CUSA19620-1.01", &shared), std::pair("CUSA19610-1.02", &shared), std::pair("CUSA19610-1.02", &other)}) {
            const fs::path reference = packs::ReferenceTo(updates, key, archive->name);
            const std::string id = packs::IdOf(archive->name, Sha256Hex(std::span<const uint8_t>(archive->read.StoredToc())));
            if (!packs::Open(archives, id)) CHECK(packs::Make(guard, archives, archive->name, archive->read, archive->Reader()) == id), ++made;
            if (packs::Referred(reference) != id) packs::Refer(guard, reference, id);
            CHECK(packs::Referred(reference) == id);
        }
        return made;
    };
    CHECK(prepare() == 2);
    const Files first = ReadTree(temp.path());
    const uint64_t written = guard.written;
    CHECK(first.size() == 2 * 2 + 4 && storage::UsageOf(temp.path()).problems.empty());
    const int reads = shared.reads;
    CHECK(prepare() == 0 && guard.written == written && shared.reads == reads && ReadTree(temp.path()) == first);

    const std::string broken = packs::IdOf(other.name, Sha256Hex(std::span<const uint8_t>(other.read.StoredToc())));
    Write(archives / (broken + ".bin"), "cut");
    CHECK(prepare() == 1 && shared.reads == reads && ReadTree(temp.path()) == first);
}

void LargePacksAreRefused() {
    const TempFolder temp;
    storage::Guard guard(temp.path(), {.file = 2000});
    const MadeArchive made("ROBO_US.CPK", "English");
    CHECK(Has(Refusal([&] { packs::Make(guard, temp.path(), made.name, made.read, made.Reader()); }), "text packs"));
    CHECK(made.reads == 0 && ReadTree(temp.path()).empty()); // told by the archive's table, before anything is read
}

// ------------------------------------------------- an update without copies ---

// The port on a base game that is installed and an update that is only packed, against the same version whole on the disk.
void UpdateOverItsBase() {
    Game whole("CUSA19620-1.01");
    const fs::path app0 = whole.port.Paths(whole.build).app0;
    const GameBuild& real = RealBuild(whole.build);
    const TextLanguage& english = *LanguageNamed(real, "english");
    const TempFolder temp;
    storage::Guard guard(temp.path() / "cache");
    std::map<std::string, virtual_archive::Archive> archives;
    std::map<std::string, std::string> on_disk;
    size_t packed = 0;
    for (const std::string& name : LanguageArchiveNames(real, english)) {
        on_disk[name] = Read(app0 / name);
        if (!Has(name, "_PATCH")) {
            archives[name] = virtual_archive::OfInstalled(app0 / name);
            continue;
        }
        CpkArchive archive;
        std::istringstream in(on_disk[name]);
        REQUIRE(archive.OpenStream(in));
        const std::string id = packs::Make(guard, temp.path() / "cache", name, archive, [&](uint64_t offset, uint64_t size, std::vector<uint8_t>& bytes) {
            const std::string part = on_disk[name].substr(size_t(offset), size_t(size));
            bytes.assign(part.begin(), part.end());
            return part.size() == size;
        });
        const auto pack = packs::Open(temp.path() / "cache", id);
        REQUIRE(pack.has_value());
        archives[name] = *pack;
        ++packed;
    }
    REQUIRE(packed > 0 && packed < on_disk.size());
    const Files before = ReadTree(app0);
    {
        const virtual_archive::Folder folder(temp.path() / "app0", archives);
        LanguageArchives made, own;
        std::string error;
        REQUIRE(made.Open(folder.root(), real, english, &error) && own.Open(app0, real, english, &error));
        CHECK(made.Fingerprint() == own.Fingerprint());
        for (const char* path : {kMessages, kTips, kStory}) {
            const LanguageArchives::Entry theirs = made.Find(path), ours = own.Find(path);
            REQUIRE(theirs && ours);
            CHECK(theirs.archive->name == ours.archive->name && theirs.archive->original.Read(*theirs.entry) == ours.archive->original.Read(*ours.entry));
            CHECK(theirs.archive->original.ReadHead(*theirs.entry) == ours.archive->original.ReadHead(*ours.entry));
        }
        // Through the game's own file calls, with a patch over a part of them.
        runtime_file_clear_overlays();
        runtime_file_configure(Utf8(folder.root()).c_str(), Utf8(temp.path()).c_str());
        const std::string patch = "over the archive's own bytes";
        for (const auto& [name, bytes] : on_disk) {
            const About about(name);
            const RuntimeFilePatch over{bytes.size() - 8, patch.size(), patch.data(), nullptr, 0, nullptr, nullptr};
            CHECK(folder.Lay(name, bytes.size() + patch.size(), &over, 1) == 0);
            const std::string seen = Game::Guest(name);
            CHECK(seen.size() == bytes.size() + patch.size() && seen.substr(bytes.size() - 8, patch.size()) == patch);
            CpkArchive archive;
            std::istringstream in(bytes);
            REQUIRE(archive.OpenStream(in));
            for (const CpkEntry& entry : archive.entries()) {
                if (entry.offset + entry.size > bytes.size() - 8 || !archives.at(name).Covers(entry.offset, entry.size)) continue;
                CHECK(seen.compare(size_t(entry.offset), entry.size, bytes, size_t(entry.offset), entry.size) == 0);
            }
        }
        runtime_file_clear_overlays();
        for (const auto& [name, archive] : archives) CHECK(fs::file_size(folder.root() / name) == 0);
    }
    // Once the folder is gone the archives are read from the disk again.
    CpkArchive back;
    CHECK(back.Open(app0 / on_disk.begin()->first) && !back.Open(temp.path() / "app0" / on_disk.begin()->first));
    CHECK(ReadTree(app0) == before && storage::UsageOf(temp.path()).problems.empty());
}

// ------------------------------------------------ what older tests left ---

void UnpackedFolders() {
    const std::string index = "{\"format\": 2, \"entries\": [[\"FMS/a.fms\", 4, 4, \"00000.bin\", \"x\"], [\"Shader/b.bin\", 9, 9, null, null]]}";
    const Files ours = {{"index.json", index}, {"00000.bin", "four"}};
    const auto after = [](const Files& files, bool& removed) {
        const TempFolder temp;
        WriteTree(temp.path() / "ROBO.CPK", files);
        removed = packs::RemoveFormat2(temp.path() / "ROBO.CPK");
        return Exists(temp.path() / "ROBO.CPK") ? ReadTree(temp.path() / "ROBO.CPK") : Files();
    };
    bool removed = false;
    CHECK(after(ours, removed).empty() && removed);
    for (const Files& others : {fixture::Overlay(ours, {{"my notes.txt", "mine"}}), fixture::Overlay(ours, {{"00001.bin", "not in the index"}}), fixture::Overlay(ours, {{"saves/one.dat", "mine"}}),
                                fixture::Overlay(ours, {{"index.json", "{\"format\": 3}"}}), Files{{"00000.bin", "four"}}}) {
        CHECK(after(others, removed) == others && !removed);
    }
    // One of its files is a second name of another file.
    const TempFolder temp;
    WriteTree(temp.path() / "ROBO.CPK", {{"index.json", index}});
    Write(temp.path() / "original.bin", "the player's");
    installfs::FsError error;
    CHECK(installfs::HardLink(temp.path() / "original.bin", temp.path() / "ROBO.CPK" / "00000.bin", error));
    CHECK(!packs::RemoveFormat2(temp.path() / "ROBO.CPK") && Read(temp.path() / "original.bin") == "the player's");
}

constexpr Scenario kScenarios[] = {
    {501, "whole archives are refused before they exist, under any name", WholeArchives},
    {502, "copies in the games folder or outside of the cache", OtherPlaces},
    {503, "a file or a run that grows too large", Growth},
    {504, "links and second names of the player's files", LinksAreNotFollowed},
    {505, "a write that is cut short", CutWrites},
    {506, "counterproof: the same copies without the guard are found", UnguardedCopiesAreFound},
    {507, "a pack reads as its archive, and what it lacks is no zeros", PacksReadAsTheirArchives},
    {508, "cut, changed and older packs", BrokenPacks},
    {509, "one pack per archive, made once and alone", PacksAreMadeOnce},
    {510, "a pack that would be too large", LargePacksAreRefused},
    {511, "an update over its installed base, without a copy of either", UpdateOverItsBase},
    {512, "the unpacked files of older tests", UnpackedFolders},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("ptbr storage", argc, argv); }
