// The player's own copies of the game, only read: the packages in TSR_TEST_PACKAGES, opened in place, and the prepared games.
#pragma once

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <istream>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build_diagnostics.h"
#include "cpk_patch.h"
#include "game_files.h"
#include "game_profile.h"
#include "mods/official_archives.h"
#include "pkg_extract.h"
#include "source_stream.h"
#include "utf8.h"

namespace realfiles {

namespace fs = std::filesystem;

// Where the tests run elsewhere than the checkout, as in UbuntuBuild, TSR_TEST_GAMES names its prepared games.
inline fs::path PreparedGames() {
    const char* const given = std::getenv("TSR_TEST_GAMES");
    fs::path folder = given && *given ? tsr::PathFromUtf8(given) : tsr::PathFromUtf8(TSR_SOURCE_DIR) / "game" / "prepared";
    return folder.has_filename() ? folder : folder.parent_path();
}

// The boot image the port made beside that prepared game, wherever this checkout keeps them.
inline fs::path ImageOf(const tsr::GameBuild& build) {
    const fs::path root = PreparedGames().parent_path().parent_path();
    for (const fs::path& folder : {root / "game" / "image" / build.folder, root / "build" / "image" / build.folder}) {
        std::error_code ec;
        if (fs::exists(folder / "boot.bin", ec)) return folder;
    }
    return {};
}

struct RealPackage {
    fs::path path;
    const tsr::GameBuild* build = nullptr; // whose last package it is
};

enum class ArchiveTables { kOfficial, kChanged, kUnreadable };
// Whether every archive has a published table of contents. A translation has the numbers of an update around tables of its own.
inline ArchiveTables TablesOf(tsr::Package& package) {
    if (!package.LoadFiles().ok()) return ArchiveTables::kUnreadable;
    const std::unique_ptr<tsr::GameSource> source = tsr::OpenPackageSource(package);
    bool official = true;
    for (const tsr::PackageFile& file : package.Files()) {
        if (!file.path.ends_with(".CPK")) continue;
        tsr::SourceStreamBuffer buffer(*source, file.path, file.size);
        std::istream stream(&buffer);
        tsr::CpkArchive archive;
        if (!archive.OpenStream(stream)) return ArchiveTables::kUnreadable;
        const std::string toc = tsr::Sha256Hex(std::span<const uint8_t>(archive.StoredToc()));
        official = official && std::ranges::any_of(tsr::mods::kOfficialArchives, [&](const tsr::mods::OfficialArchive& each) {
            return each.name == file.path && each.toc_sha256 == toc;
        });
    }
    return official ? ArchiveTables::kOfficial : ArchiveTables::kChanged;
}

// The official packages, told apart by param.sfo and tables, never by file name. One with a supported identity that cannot be
// read is in `broken`, one with archives of its own in `changed`.
inline std::vector<RealPackage> Packages(std::vector<std::string>* broken = nullptr, std::vector<RealPackage>* changed = nullptr) {
    std::vector<RealPackage> found;
    const char* const folder = std::getenv("TSR_TEST_PACKAGES");
    std::error_code ec;
    for (fs::directory_iterator it(folder && *folder ? tsr::PathFromUtf8(folder) : fs::path(), ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".pkg") continue;
        tsr::Package package;
        if (const tsr::PackageResult opened = package.Open(it->path()); !opened.ok()) {
            if (broken) broken->push_back(tsr::Utf8(it->path().filename()) + ": " + opened.detail);
            continue;
        }
        for (const tsr::GameBuild& build : tsr::SupportedBuilds()) {
            const tsr::PackageLayer& last = tsr::FinishedLayer(build);
            if (tsr::SfoString(package.sfo(), "TITLE_ID") == build.title_id && tsr::SfoString(package.sfo(), "APP_VER") == last.app_ver &&
                tsr::SfoString(package.sfo(), "VERSION") == last.sfo_version && (tsr::SfoString(package.sfo(), "CATEGORY") == "gp") == last.update) {
                const ArchiveTables tables = TablesOf(package);
                if (tables == ArchiveTables::kOfficial) found.push_back({it->path(), &build});
                else if (tables == ArchiveTables::kChanged && changed) changed->push_back({it->path(), &build});
                else if (tables == ArchiveTables::kUnreadable && broken) broken->push_back(tsr::Utf8(it->path().filename()) + ": an archive cannot be read");
            }
        }
    }
    std::ranges::sort(found, {}, &RealPackage::path);
    return found;
}

// The packages one version is installed from, as the one folder they become: a later package's file lies over an earlier one's.
// Everything is read in place.
class LayeredSource final : public tsr::GameSource {
public:
    bool Add(const fs::path& path) {
        auto package = std::make_unique<tsr::Package>();
        if (!package->Open(path).ok() || !package->LoadFiles().ok()) return false;
        sources_.push_back(tsr::OpenPackageSource(*package));
        packages_.push_back(std::move(package));
        for (const tsr::SourceEntry& file : sources_.back()->Files()) files_[file.path] = {file.size, sources_.size() - 1};
        return true;
    }
    const std::string& Sfo() const { return packages_.back()->sfo(); }
    std::string Kind() const override { return "package"; }
    std::vector<tsr::SourceEntry> Files() const override {
        std::vector<tsr::SourceEntry> files;
        for (const auto& [path, at] : files_) files.push_back({path, at.first});
        return files;
    }
    bool Read(const std::string& path, uint64_t max_bytes, std::vector<uint8_t>& out) const override {
        const auto at = files_.find(path);
        return at != files_.end() && sources_[at->second.second]->Read(path, max_bytes, out);
    }
    bool ReadRange(const std::string& path, uint64_t offset, size_t length, std::vector<uint8_t>& out) const override {
        const auto at = files_.find(path);
        return at != files_.end() && sources_[at->second.second]->ReadRange(path, offset, length, out);
    }

private:
    std::vector<std::unique_ptr<tsr::Package>> packages_;
    std::vector<std::unique_ptr<tsr::GameSource>> sources_;
    std::map<std::string, std::pair<uint64_t, size_t>> files_;
};

// The version out of its official packages, once for each package that can finish it (Europe 1.01 has two). Empty when a layer
// is not here.
inline std::vector<std::unique_ptr<LayeredSource>> LayeredGames(const tsr::GameBuild& build) {
    static const std::vector<RealPackage> packages = Packages();
    const auto of = [&](const tsr::PackageLayer& layer) {
        std::vector<fs::path> found;
        for (const RealPackage& each : packages) {
            const tsr::PackageLayer& last = tsr::FinishedLayer(*each.build);
            if (std::string_view(each.build->title_id) == build.title_id && std::string_view(last.app_ver) == layer.app_ver &&
                std::string_view(last.sfo_version) == layer.sfo_version && last.update == layer.update) {
                found.push_back(each.path);
            }
        }
        return found;
    };
    std::vector<std::unique_ptr<LayeredSource>> games;
    for (const fs::path& last : of(tsr::FinishedLayer(build))) {
        auto game = std::make_unique<LayeredSource>();
        bool whole = true;
        for (const tsr::PackageLayer& layer : build.layers.first(build.layers.size() - 1)) {
            const std::vector<fs::path> under = of(layer);
            whole = whole && !under.empty() && game->Add(under.front());
        }
        if (whole && game->Add(last)) games.push_back(std::move(game));
    }
    return games;
}

// Every package that is here, supported or not, by what is in it.
struct PackageFacts {
    fs::path path;
    std::string title_id, app_ver, sfo_version, eboot_sha256;
};
inline const std::vector<PackageFacts>& EveryPackage() {
    static const std::vector<PackageFacts> all = [] {
        std::vector<PackageFacts> found;
        const char* const folder = std::getenv("TSR_TEST_PACKAGES");
        std::error_code ec;
        for (fs::directory_iterator it(folder && *folder ? tsr::PathFromUtf8(folder) : fs::path(), ec), end; !ec && it != end; it.increment(ec)) {
            tsr::Package package;
            if (it->path().extension() != ".pkg" || !package.Open(it->path()).ok()) continue;
            PackageFacts facts{it->path(), tsr::SfoString(package.sfo(), "TITLE_ID"), tsr::SfoString(package.sfo(), "APP_VER"), tsr::SfoString(package.sfo(), "VERSION"), {}};
            std::vector<uint8_t> eboot;
            if (package.LoadFiles().ok() && package.ReadFile("eboot.bin", 256u << 20, eboot).ok()) facts.eboot_sha256 = tsr::Sha256Hex(std::span<const uint8_t>(eboot));
            found.push_back(std::move(facts));
        }
        return found;
    }();
    return all;
}

using SmallFiles = std::map<std::string, std::string>;

// Everything a boot image is made of, without the archives. Nothing when the package has no executable that can be read.
inline std::optional<SmallFiles> FromPackage(const fs::path& path) {
    tsr::Package package;
    if (!package.Open(path).ok() || !package.LoadFiles().ok()) return std::nullopt;
    SmallFiles files{{"sce_sys/param.sfo", package.sfo()}};
    for (const tsr::PackageFile& file : package.Files()) {
        if (file.path != "eboot.bin" && !file.path.ends_with(".plt") && !file.path.starts_with("sce_module/")) continue;
        std::vector<uint8_t> bytes;
        if (!package.ReadFile(file.path, 64u << 20, bytes).ok()) return std::nullopt;
        files[file.path].assign(bytes.begin(), bytes.end());
    }
    return files.contains("eboot.bin") ? std::optional(std::move(files)) : std::nullopt;
}

} // namespace realfiles
