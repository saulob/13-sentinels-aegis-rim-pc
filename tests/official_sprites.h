// The game's files out of the player's own official archives, read in place from a prepared game or from packages. A build's
// update lies over its base, a later archive over an earlier one; only archives with a published table count, so a mod
// beside the packages is never read as the game. Nothing is written.
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <istream>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "cpk_patch.h"
#include "feature_lab.h"
#include "game_files.h"
#include "mods/official_archives.h"
#include "pkg_extract.h"
#include "source_stream.h"

namespace official {

using namespace lab;

inline std::string Upper(std::string_view text) {
    std::string upper(text);
    for (char& c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
    return upper;
}
inline bool IsOfficial(std::string_view name, const CpkArchive& archive) {
    const std::string toc = Sha256Hex(std::span<const uint8_t>(archive.StoredToc()));
    return std::ranges::any_of(tsr::mods::kOfficialArchives,
                               [&](const tsr::mods::OfficialArchive& each) { return each.toc_sha256 == toc && Upper(each.name) == Upper(name); });
}
// The archives a build reads with a text language, the one that wins first; without one, with its regional archive's.
inline std::vector<std::string> Archives(const GameBuild& build, std::string_view text_language = {}) {
    const auto language = [](std::string_view name) {
        const std::string_view stem = name.substr(0, name.size() - 4);
        return stem.size() > 3 && stem[stem.size() - 3] == '_' ? stem.substr(stem.size() - 2) : std::string_view();
    };
    std::string_view own = language(build.regional_archive);
    for (const TextLanguage& each : build.text_languages) {
        if (each.key == text_language) own = language(each.archive);
    }
    std::vector<std::string> names{build.regional_archive};
    for (const std::string_view extra : build.extra_files) {
        if (extra.ends_with(".CPK") && (language(extra).empty() || language(extra) == own)) names.emplace_back(extra);
    }
    std::ranges::reverse(names);
    return names;
}

class ArchiveStream final : public std::istream {
public:
    ArchiveStream(const GameSource& source, std::string path, uint64_t size) : std::istream(nullptr), buffer_(source, std::move(path), size) { rdbuf(&buffer_); }

private:
    SourceStreamBuffer buffer_;
};

class Package {
public:
    explicit Package(const fs::path& path) {
        if (!package_.Open(path).ok()) return;
        const std::string& sfo = package_.sfo();
        title_ = SfoString(sfo, "TITLE_ID");
        app_ = SfoString(sfo, "APP_VER");
        version_ = SfoString(sfo, "VERSION");
        update_ = SfoString(sfo, "CATEGORY") == "gp";
    }
    bool Is(const GameBuild& build, const PackageLayer& layer) const {
        return title_ == build.title_id && app_ == layer.app_ver && version_ == layer.sfo_version && update_ == layer.update;
    }
    bool Readable() const { return !title_.empty(); }
    std::string Version() const { return version_; }
    std::string Name() const { return title_ + " APP_VER " + app_ + (update_ ? " (update)" : " (base)"); }
    bool Update() const { return update_; }
    bool Official(const std::string& name) {
        const auto [entry, fresh] = official_.try_emplace(Upper(name));
        if (fresh) {
            const CpkArchive* const archive = Archive(name);
            entry->second = archive && IsOfficial(name, *archive);
        }
        return entry->second;
    }
    // Nothing where the package has no archive of this name.
    const CpkArchive* Archive(const std::string& name) {
        const auto [entry, fresh] = archives_.try_emplace(Upper(name));
        if (fresh && Source()) {
            for (const SourceEntry& file : source_->Files()) {
                if (Upper(file.path) != Upper(name)) continue;
                SourceStreamBuffer buffer(*source_, file.path, file.size);
                std::istream stream(&buffer);
                auto archive = std::make_unique<CpkArchive>();
                if (archive->OpenStream(stream)) {
                    entry->second = std::move(archive);
                    paths_[Upper(name)] = file.path;
                }
            }
        }
        return entry->second.get();
    }
    // Bytes of an archive as they are stored; `Archive` has found it before.
    bool ReadStored(const std::string& name, uint64_t offset, uint64_t size, std::vector<uint8_t>& bytes) {
        return source_->ReadRange(paths_[Upper(name)], offset, size, bytes);
    }
    // The archive as a stream over the package, for as long as the package lives; `Archive` has found it before.
    std::unique_ptr<std::istream> Stream(const std::string& name) {
        const std::string& path = paths_[Upper(name)];
        for (const SourceEntry& file : source_->Files()) {
            if (file.path == path) return std::make_unique<ArchiveStream>(*source_, path, file.size);
        }
        return nullptr;
    }
    std::vector<uint8_t> Read(const std::string& name, const CpkEntry& entry) {
        std::vector<uint8_t> stored;
        if (!source_->ReadRange(paths_[Upper(name)], entry.offset, entry.size, stored)) return {};
        return CpkArchive::Decode(entry, std::move(stored));
    }

private:
    const GameSource* Source() {
        if (!source_ && package_.LoadFiles().ok()) source_ = OpenPackageSource(package_);
        return source_.get();
    }
    tsr::Package package_;
    std::unique_ptr<GameSource> source_;
    std::string title_, app_, version_;
    bool update_ = false;
    std::map<std::string, std::unique_ptr<CpkArchive>> archives_;
    std::map<std::string, std::string> paths_;
    std::map<std::string, bool> official_;
};

inline fs::path PackagesFolder() {
    const char* named = std::getenv("TSR_TEST_PACKAGES");
    return named && *named ? PathFromUtf8(named) : fs::path();
}
// Every package of the folder, opened once; their file lists are read when first asked for.
inline std::vector<std::unique_ptr<Package>>& Packages() {
    static std::vector<std::unique_ptr<Package>> all = [] {
        std::vector<std::unique_ptr<Package>> found;
        std::vector<fs::path> files;
        std::error_code ec;
        const fs::path folder = PackagesFolder();
        for (const fs::directory_entry& entry : folder.empty() ? fs::directory_iterator() : fs::directory_iterator(folder, ec)) {
            if (Upper(Utf8(entry.path().extension())) == ".PKG") files.push_back(entry.path());
        }
        std::ranges::sort(files);
        for (const fs::path& file : files) found.push_back(std::make_unique<Package>(file));
        return found;
    }();
    return all;
}
// A package of one layer whose archives of these names are all official ones.
inline Package* LayerOf(const GameBuild& build, const PackageLayer& layer, const std::vector<std::string>& names) {
    for (const std::unique_ptr<Package>& package : Packages()) {
        if (!package->Is(build, layer)) continue;
        size_t here = 0, official = 0;
        for (const std::string& name : names) {
            if (package->Archive(name)) {
                ++here;
                official += package->Official(name);
            }
        }
        if (here && here == official) return package.get();
    }
    return nullptr;
}

// A file as a build reads it, and where it came from.
struct Found {
    std::vector<uint8_t> bytes;
    std::string archive;       // the one that won
    std::string layer;         // the package it is in, or the prepared game
    bool update = false;       // the winning archive comes with the build's update
    bool inherited = false;    // the build has an update and the file is still its base's
    std::string why;           // it is not here
};
struct Asked {
    std::string_view language; // empty: the regional archive's
    bool without_update = false; // as a reader that forgets the update; only for counterproofs
};
// Archives an update adds have names of their own.
inline bool FromUpdate(std::string_view archive) { return Upper(archive).find("_PATCH") != std::string::npos; }

inline Found Find(const GameBuild& build, std::string_view path, const Asked& asked = {}) {
    Found found;
    std::vector<std::string> names = Archives(build, asked.language);
    if (asked.without_update) std::erase_if(names, FromUpdate);
    const bool updated = std::ranges::any_of(build.layers, [](const PackageLayer& layer) { return layer.update; });
    if (const fs::path folder = RealGame(build); !folder.empty()) {
        for (const std::string& name : names) {
            CpkArchive archive;
            if (!archive.OpenOriginal(folder / name) || !IsOfficial(name, archive)) continue;
            if (const CpkEntry* const entry = archive.Find(path)) {
                found = {archive.Read(*entry), name, "prepared game", FromUpdate(name), updated && !FromUpdate(name), {}};
                return found;
            }
        }
    }
    if (PackagesFolder().empty()) {
        found.why = "no prepared game, and TSR_TEST_PACKAGES is not set";
        return found;
    }
    std::vector<Package*> layers;
    for (const PackageLayer& layer : build.layers) {
        if (layer.update && asked.without_update) continue;
        Package* const package = LayerOf(build, layer, names);
        // An update without an archive for this language leaves the base's.
        if (!package && layer.update && std::ranges::any_of(Packages(), [&](const auto& each) {
                return each->Is(build, layer) && std::ranges::none_of(names, [&](const std::string& name) { return each->Archive(name) != nullptr; });
            })) {
            continue;
        }
        if (!package) {
            found.why = std::string("no official package of ") + build.title_id + " APP_VER " + layer.app_ver + (layer.update ? " (update)" : " (base)") + " is here";
            return found;
        }
        layers.insert(layers.begin(), package); // the update first
    }
    for (const std::string& name : names) {
        for (Package* const package : layers) {
            const CpkArchive* const archive = package->Archive(name);
            if (!archive) continue;
            if (const CpkEntry* const entry = archive->Find(path)) {
                found = {package->Read(name, *entry), name, package->Name(), package->Update(), updated && !package->Update(), {}};
                if (found.bytes.empty()) found.why = name + " could not be read";
                return found;
            }
            break; // the update's archive stands for the base's of the same name
        }
    }
    found.why = "no archive of the build holds it";
    return found;
}

// Empty with the reason in `why`.
inline std::vector<uint8_t> File(const GameBuild& build, std::string_view path, std::string& why) {
    Found found = Find(build, path);
    why = found.why;
    return std::move(found.bytes);
}

} // namespace official
