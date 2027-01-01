#include "ptbr_real_files.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>

#include "json_lite.h"
#include "official_sprites.h"

namespace real_files {

using namespace lab;

PackCounts pack_counts;

namespace {

// Sizes and dates of the packages, never their names.
std::string PackagesStamp() {
    std::vector<std::string> held;
    std::error_code ec;
    const fs::path folder = official::PackagesFolder();
    for (const fs::directory_entry& entry : folder.empty() ? fs::directory_iterator() : fs::directory_iterator(folder, ec)) {
        if (Lower(Utf8(entry.path().extension())) == ".pkg") held.push_back(std::to_string(entry.file_size(ec)));
    }
    std::ranges::sort(held);
    std::string stamp;
    for (const std::string& one : held) stamp += one + "\n";
    for (const tsr::mods::OfficialArchive& archive : tsr::mods::kOfficialArchives) stamp += std::string(archive.toc_sha256) + "\n";
    return Sha256(stamp);
}

const GameBuild& BaseOf(const GameBuild& build) {
    return *std::ranges::find_if(SupportedBuilds(), [&](const GameBuild& other) { return std::string_view(other.title_id) == build.title_id; });
}

// The version's archives that no installed game has.
std::vector<std::string> NeededPacks(const GameBuild& build) {
    if (!PreparedGame(build).empty()) return {};
    std::vector<std::string> names = ArchivesOf(build);
    if (!PreparedGame(BaseOf(build)).empty()) std::erase_if(names, [](const std::string& name) { return !official::FromUpdate(name); });
    return names;
}

// A pack is read once in a run to see that it is whole.
const virtual_archive::Archive* PackOf(const GameBuild& build, const std::string& name) {
    static std::map<std::string, std::optional<virtual_archive::Archive>> opened;
    const std::string id = packs::Referred(packs::ReferenceTo(Updates(), BuildKey(build), name));
    if (id.empty()) return nullptr;
    auto held = opened.find(id);
    if (held == opened.end() || !held->second) held = opened.insert_or_assign(id, packs::Open(Updates() / "archives", id)).first;
    return held->second ? &*held->second : nullptr;
}

std::optional<virtual_archive::Archive> ArchiveOf(const GameBuild& build, const std::string& name) {
    if (const virtual_archive::Archive* pack = PackOf(build, name)) return *pack;
    const fs::path base = PreparedGame(BaseOf(build));
    if (base.empty() || official::FromUpdate(name)) return std::nullopt;
    return virtual_archive::OfInstalled(base / name);
}

// Why each package is used or not, without its name.
struct Verdict {
    std::string package, why;
    std::vector<std::string> builds;
};
std::vector<Verdict> JudgePackages() {
    std::vector<Verdict> all;
    for (const std::unique_ptr<official::Package>& package : official::Packages()) {
        Verdict& one = all.emplace_back();
        if (!package->Readable()) {
            one = {"a package", "it cannot be read as a PS4 package", {}};
            continue;
        }
        one.package = package->Name() + " VERSION " + package->Version();
        bool known = false, changed = false;
        for (const GameBuild& build : SupportedBuilds()) {
            for (const PackageLayer& layer : build.layers) {
                if (!package->Is(build, layer)) continue;
                known = true;
                size_t here = 0, official = 0;
                for (const std::string& name : ArchivesOf(build)) {
                    if (package->Archive(name)) ++here, official += package->Official(name);
                }
                changed = changed || official < here;
                if (here && official == here) one.builds.push_back(BuildKey(build));
            }
        }
        one.why = !known ? "no supported version has these numbers" : !one.builds.empty() ? "official" : changed ? "its archives are not the official ones" : "it has no archive of the game";
    }
    return all;
}

fs::path VerdictsFile() { return Updates() / "packages.json"; }
std::optional<std::vector<Verdict>> KnownVerdicts(const std::string& stamp) {
    const auto held = Exists(VerdictsFile()) ? json::Parse(Read(VerdictsFile())) : std::nullopt;
    if (!held || held->NumberOr("format") != 2 || held->StringOr("stamp") != stamp || !held->Find("packages")) return std::nullopt;
    std::vector<Verdict> all;
    for (const json::Value& row : held->Find("packages")->array) {
        Verdict& one = all.emplace_back(Verdict{row.StringOr("package"), row.StringOr("why"), {}});
        if (const json::Value* builds = row.Find("for")) {
            for (const json::Value& key : builds->array) one.builds.push_back(key.string);
        }
    }
    return all;
}
void KeepVerdicts(const std::vector<Verdict>& verdicts, const std::string& stamp) {
    std::string rows;
    for (const Verdict& one : verdicts) {
        std::string builds;
        for (const std::string& key : one.builds) builds += (builds.empty() ? "" : ", ") + json::Quote(key);
        rows += (rows.empty() ? "" : ",\n ") + ("{\"package\": " + json::Quote(one.package)) + ", \"why\": " + json::Quote(one.why) + ", \"for\": [" + builds + "]}";
    }
    CacheGuard().Write(VerdictsFile(), "{\"format\": 2, \"stamp\": \"" + stamp + "\", \"packages\": [\n " + rows + "]}\n", "judging the packages", "text packs");
}

// The package that has one of the version's archives, an update's before the base game's.
official::Package* PackageWith(const GameBuild& build, const std::string& name) {
    if (official::PackagesFolder().empty()) return nullptr;
    for (const bool update : {true, false}) {
        for (const PackageLayer& layer : build.layers) {
            official::Package* const package = layer.update == update ? official::LayerOf(build, layer, {name}) : nullptr;
            if (package) return package;
        }
    }
    return nullptr;
}

void TakePack(const GameBuild& build, const std::string& name, official::Package& package) {
    const std::string id = packs::Make(CacheGuard(), Updates() / "archives", name, *package.Archive(name), [&](uint64_t offset, uint64_t size, std::vector<uint8_t>& bytes) {
        pack_counts.read_from_packages += size;
        return package.ReadStored(name, offset, size, bytes);
    });
    packs::Refer(CacheGuard(), packs::ReferenceTo(Updates(), BuildKey(build), name), id);
    ++pack_counts.made;
    CHECK(PackOf(build, name) != nullptr);
}

// Two versions of one archive share its pack.
bool AlreadyTaken(const GameBuild& build, const std::string& name, official::Package& package) {
    const std::string id = packs::IdOf(name, Sha256Hex(std::span<const uint8_t>(package.Archive(name)->StoredToc())));
    if (!packs::Open(Updates() / "archives", id)) return false;
    packs::Refer(CacheGuard(), packs::ReferenceTo(Updates(), BuildKey(build), name), id);
    return true;
}

// What format 2 left unpacked for a version whose packs are whole.
void RemoveUnpacked(const GameBuild& build, const std::vector<std::string>& names) {
    for (const fs::path& cache : OwnCache() == SharedCache() ? std::vector{OwnCache()} : std::vector{OwnCache(), SharedCache()}) {
        for (const std::string& name : names) pack_counts.old_folders_removed += packs::RemoveFormat2(cache / "updates" / BuildKey(build) / name);
        const fs::path stamp = cache / "updates" / BuildKey(build) / "source.txt";
        std::error_code ec;
        if (installfs::KindOf(stamp) == installfs::EntryKind::kFile && Read(stamp).starts_with("format 2\n")) fs::remove(stamp, ec);
    }
}

} // namespace

void Each(const std::string& name, const std::function<void()>& work) {
    const About about(name);
    try {
        work();
    } catch (const std::exception& error) {
        const About why(error.what());
        const bool ended_early = true;
        CHECK(!ended_early);
    }
}

fs::path Repository() { return SourceFolder(); }
fs::path OwnCache() { return SourceFolder() / "cache" / "localization"; }
fs::path SharedCache() {
    const char* named = std::getenv("TSR_TEST_LOCALIZATION");
    return named && *named ? PathFromUtf8(named) : OwnCache();
}
fs::path Updates() { return SharedCache() / "updates"; }
fs::path Reports() { return OwnCache() / "pt-BR"; }
fs::path ImagesFolder() { return RealImages(); }
storage::Guard& CacheGuard() {
    static storage::Guard guard(SharedCache());
    return guard;
}

std::vector<std::string> ArchivesOf(const GameBuild& build) {
    std::vector<std::string> names{build.regional_archive};
    for (const std::string_view name : build.extra_files) {
        if (name.ends_with(".CPK")) names.emplace_back(name);
    }
    return names;
}
fs::path PreparedGame(const GameBuild& build) {
    // A folder with the program alone, as a work folder leaves one, is no game.
    const fs::path folder = RealGame(build);
    return !folder.empty() && std::ranges::all_of(ArchivesOf(build), [&](const std::string& name) { return Exists(folder / name); }) ? folder : fs::path();
}
bool IsReadable(const GameBuild& build) {
    return std::ranges::all_of(NeededPacks(build), [&](const std::string& name) { return PackOf(build, name) != nullptr; });
}

std::optional<Playable> Play(const GameBuild& build, const fs::path& work) {
    if (const fs::path prepared = PreparedGame(build); !prepared.empty()) return Playable{prepared, nullptr};
    if (!IsReadable(build)) return std::nullopt;
    std::map<std::string, virtual_archive::Archive> archives;
    for (const std::string& name : ArchivesOf(build)) {
        auto archive = ArchiveOf(build, name);
        REQUIRE(archive.has_value());
        archives.emplace(name, std::move(*archive));
    }
    auto made = std::make_unique<virtual_archive::Folder>(work / "app0", std::move(archives));
    const fs::path root = made->root();
    return Playable{root, std::move(made)};
}

std::optional<Boot> BootOf(const GameBuild& build) {
    auto guest = OpenGuest(ReadWhole(RealImages() / BuildKey(build) / "boot.bin"));
    if (!guest) return std::nullopt;
    return Boot{std::move(guest->bytes), guest->size};
}

FoundFile FileOf(const GameBuild& build, std::string_view path, std::string_view language) {
    if (PreparedGame(build).empty() && IsReadable(build)) {
        for (const std::string& name : official::Archives(build, language)) {
            const auto parts = ArchiveOf(build, name);
            REQUIRE(parts.has_value());
            CpkArchive archive;
            virtual_archive::Stream stream(std::make_shared<const virtual_archive::Archive>(*parts));
            REQUIRE(archive.OpenStream(stream));
            const CpkEntry* const entry = archive.Find(path);
            if (!entry) continue;
            std::vector<uint8_t> stored(entry->size);
            if (!parts->Read(entry->offset, stored.data(), stored.size())) return {{}, std::string(path) + " was left in its package"};
            return {CpkArchive::Decode(*entry, std::move(stored)), {}};
        }
        return {{}, "no archive of the version has it"};
    }
    official::Found found = official::Find(build, path, {language});
    return {std::move(found.bytes), std::move(found.why)};
}

void PacksFromPackages() {
    const std::string stamp = PackagesStamp();
    auto known = KnownVerdicts(stamp);
    const std::vector<Verdict> verdicts = known ? *known : JudgePackages();
    if (!known && !official::PackagesFolder().empty()) KeepVerdicts(verdicts, stamp);
    for (size_t i = 0; i < verdicts.size(); ++i) {
        std::string builds;
        for (const std::string& key : verdicts[i].builds) builds += (builds.empty() ? "" : ", ") + key;
        std::printf("note: package %zu of %zu: %s: %s%s%s\n", i + 1, verdicts.size(), verdicts[i].package.c_str(), verdicts[i].why.c_str(), builds.empty() ? "" : ", for ", builds.c_str());
        CHECK(!verdicts[i].why.empty());
    }
    for (const GameBuild& build : SupportedBuilds()) {
        const std::vector<std::string> names = NeededPacks(build);
        const std::string key = BuildKey(build);
        Each(key, [&] {
            size_t whole = 0;
            for (const std::string& name : names) {
                if (PackOf(build, name)) {
                    ++whole, ++pack_counts.reused;
                    continue;
                }
                official::Package* const package = PackageWith(build, name);
                const bool named = std::ranges::any_of(verdicts, [&](const Verdict& one) {
                    return std::ranges::count(one.builds, key) && one.package.find("(update)") != std::string::npos == official::FromUpdate(name);
                });
                CHECK(package || !named);
                if (!package) {
                    Skip(key + ": " + name + " is neither installed nor in an official package of TSR_TEST_PACKAGES");
                    continue;
                }
                if (!AlreadyTaken(build, name, *package)) TakePack(build, name, *package);
                ++whole;
            }
            CHECK(IsReadable(build) == (whole == names.size()));
            if (!names.empty() && whole == names.size()) RemoveUnpacked(build, names);
        });
    }
    std::printf("note: packs: %zu reused, %zu made, %zu folders of unpacked files removed\n", pack_counts.reused, pack_counts.made, pack_counts.old_folders_removed);
}

size_t EachFileOfUpdates(const std::function<bool(const std::string& path)>& wanted,
                         const std::function<void(const std::string& archive, const std::string& path, const std::vector<uint8_t>& bytes)>& use) {
    size_t archives = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        for (const std::string& name : ArchivesOf(build)) {
            official::Package* const package = official::FromUpdate(name) ? PackageWith(build, name) : nullptr;
            const CpkArchive* const archive = package ? package->Archive(name) : nullptr;
            if (!archive) {
                if (official::FromUpdate(name)) Skip("the pictures of " + BuildKey(build) + ": " + name + " is in no official update of TSR_TEST_PACKAGES");
                continue;
            }
            ++archives;
            for (const CpkEntry& entry : archive->entries()) {
                if (wanted(Lower(entry.path))) use(BuildKey(build) + "/" + name, Lower(entry.path), package->Read(name, entry));
            }
        }
    }
    return archives;
}

} // namespace real_files
