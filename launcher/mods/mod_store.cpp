#include "mods/mod_store.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>

#include "game_files.h"
#include "install_lock.h"
#include "mods/text_table.h"
#include "utf8.h"

namespace tsr::mods {
namespace {

namespace fs = std::filesystem;
using installfs::FsError;

constexpr char kStaging[] = ".staging", kOld[] = ".old", kRemoved[] = ".removed", kCache[] = ".cache";
constexpr char kCacheVersion[] = "13S-MOD-CACHE-2";

bool ReadFile(const fs::path& file, uint64_t most, std::vector<uint8_t>& out) {
    installfs::FsError ignored;
    return installfs::ReadWholeFile(file, most, out, ignored);
}

std::span<const uint8_t> BytesOf(const std::string& text) {
    return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
}

// Whether `file` and every folder between it and `root` are plain ones.
bool IsPlainFileInside(const fs::path& root, const fs::path& relative) {
    fs::path at = root;
    for (const fs::path& part : relative) {
        at /= part;
        if (installfs::IsLink(at)) return false;
    }
    std::error_code ec;
    return !installfs::IsLink(root) && fs::is_regular_file(installfs::Extended(at), ec);
}

std::vector<fs::path> FoldersIn(const fs::path& folder) {
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::directory_iterator it(installfs::Extended(folder), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code item_ec;
        if (it->is_directory(item_ec) || installfs::IsLink(it->path())) found.push_back(folder / it->path().filename());
    }
    return found;
}

std::string FilesFingerprint(const InstalledMod& mod) {
    std::ostringstream text;
    text << mod.manifest_sha256;
    for (const ModResource& resource : mod.manifest.resources) {
        std::error_code size_ec, time_ec;
        const fs::path file = installfs::Extended(mod.FileOf(resource));
        const uint64_t size = fs::file_size(file, size_ec);
        const auto time = fs::last_write_time(file, time_ec);
        if (size_ec || time_ec || !IsPlainFileInside(mod.folder, PathFromUtf8(resource.file))) return {};
        text << '\n' << resource.file << ' ' << size << ' ' << (long long)time.time_since_epoch().count();
    }
    return Sha256Hex(BytesOf(text.str()));
}

} // namespace

fs::path InstalledMod::FileOf(const ModResource& resource) const {
    return folder / PathFromUtf8(resource.file);
}

InstalledMod ReadModFolder(const fs::path& folder) {
    InstalledMod mod;
    mod.id = Utf8(folder.filename());
    mod.folder = folder;
    std::vector<uint8_t> bytes;
    if (!IsPlainFileInside(folder, kManifestFile)) {
        mod.problem = "it has no manifest.json";
    } else if (!ReadFile(folder / kManifestFile, kMostManifestBytes, bytes)) {
        mod.problem = "manifest.json cannot be read";
    } else if (std::optional<ModManifest> manifest = ParseManifest({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, &mod.problem)) {
        mod.manifest = std::move(*manifest);
        mod.manifest_sha256 = Sha256Hex(bytes);
    }
    return mod;
}

std::vector<InstalledMod> ListMods(const fs::path& mods) {
    std::vector<InstalledMod> found;
    for (const fs::path& folder : FoldersIn(mods)) {
        if (Utf8(folder.filename()).starts_with('.')) continue;
        InstalledMod& mod = found.emplace_back(ReadModFolder(folder));
        if (mod.usable() && mod.manifest.id != mod.id) {
            mod.problem = "its folder is not named \"" + mod.manifest.id + "\", the id in its manifest";
            mod.manifest = {};
        }
    }
    std::sort(found.begin(), found.end(), [](const InstalledMod& a, const InstalledMod& b) { return a.id < b.id; });
    return found;
}

const InstalledMod* FindMod(const std::vector<InstalledMod>& mods, std::string_view id) {
    const auto mod = std::find_if(mods.begin(), mods.end(), [&](const InstalledMod& m) { return m.id == id; });
    return mod == mods.end() ? nullptr : &*mod;
}

std::string ContentProblem(std::string_view path, const std::vector<uint8_t>& bytes) {
    const auto starts = [&](const char* magic, size_t size) { return bytes.size() > size && std::memcmp(bytes.data(), magic, size) == 0; };
    std::string why;
    if (path.ends_with(".fms")) {
        ParseTextTable(bytes, &why);
        return why;
    }
    if (path.ends_with(".ftx")) return starts("FTEX", 4) ? "" : "not a texture of the game";
    const bool font = starts("OTTO", 4) || starts("\0\1\0\0", 4) || starts("ttcf", 4);
    return font ? "" : "not a font file";
}

ModFilesCheck CheckModFiles(const InstalledMod& mod, const ModProgress& progress) {
    ModFilesCheck check;
    uint64_t total = 0, done = 0;
    for (const ModResource& resource : mod.manifest.resources) total += resource.size;
    for (const ModResource& resource : mod.manifest.resources) {
        std::vector<uint8_t> bytes;
        if (progress && !progress(done, total)) {
            check.cancelled = true;
            check.problem = "cancelled";
            return check;
        }
        if (!IsPlainFileInside(mod.folder, PathFromUtf8(resource.file))) {
            check.problem = resource.file + " is missing";
        } else if (!ReadFile(mod.FileOf(resource), kMostResourceBytes, bytes)) {
            check.problem = resource.file + " cannot be read";
            check.unreadable = true;
        } else if (bytes.size() != resource.size || Sha256Hex(bytes) != resource.sha256) {
            check.problem = resource.file + " is not the file the mod was installed with";
        } else if (const std::string why = ContentProblem(resource.path, bytes); !why.empty()) {
            check.problem = resource.file + ": " + why;
        }
        if (!check.problem.empty()) return check;
        done += resource.size;
    }
    if (progress && !progress(total, total)) {
        check.cancelled = true;
        check.problem = "cancelled";
    }
    return check;
}

ModCache::ModCache(const fs::path& mods, const InstalledMod& mod) : file_(mods / kCache / (mod.id + ".txt")), files_(FilesFingerprint(mod)) {
    std::vector<uint8_t> bytes;
    if (installfs::IsLink(file_) || !ReadFile(file_, 64u << 10, bytes)) return;
    std::istringstream in(std::string(bytes.begin(), bytes.end()));
    std::string word, build, hash;
    if (!std::getline(in, word) || word != kCacheVersion) return;
    while (in >> word) {
        if (word == "files" && in >> hash) verified_files_ = hash;
        else if (word == "game" && in >> build >> hash) games_.emplace_back(build, hash);
        else break;
    }
}

bool ModCache::files_verified() const {
    return !files_.empty() && files_ == verified_files_;
}

bool ModCache::game_verified(std::string_view build, std::string_view fingerprint) const {
    return files_verified() && !fingerprint.empty() && std::any_of(games_.begin(), games_.end(), [&](const auto& game) {
        return game.first == build && game.second == fingerprint;
    });
}

void ModCache::SetFilesVerified() {
    if (files_ != verified_files_) games_.clear();
    verified_files_ = files_;
    Write();
}

void ModCache::SetGameVerified(std::string_view build, std::string_view fingerprint) {
    std::erase_if(games_, [&](const auto& game) { return game.first == build; });
    games_.emplace_back(build, fingerprint);
    Write();
}

void ModCache::Write() const {
    FsError error;
    if (!installfs::CreateDirectories(file_.parent_path(), error)) return;
    fs::path next = file_;
    next += ".new";
    {
        std::ofstream out(installfs::Extended(next), std::ios::binary | std::ios::trunc);
        out << kCacheVersion << "\nfiles " << verified_files_ << '\n';
        for (const auto& [build, fingerprint] : games_) out << "game " << build << ' ' << fingerprint << '\n';
        if (!out.flush()) return;
    }
    installfs::Rename(next, file_, error);
}

void ModCache::Forget(const fs::path& mods, std::string_view id) {
    std::error_code ec;
    fs::remove(installfs::Extended(mods / kCache / (std::string(id) + ".txt")), ec);
}

fs::path StagingFolder(const fs::path& mods, std::string_view id) {
    return mods / kStaging / std::string(id);
}

namespace {

// Of a change that failed: the folder made for it goes, and one that still holds a mod stays for the recovery.
bool GiveUp(const fs::path& folder) {
    std::error_code ec;
    fs::remove(installfs::Extended(folder), ec);
    return false;
}

} // namespace

bool ActivateStagedMod(const fs::path& mods, std::string_view id, FsError& error) {
    const std::string name(id);
    const fs::path live = mods / name, old = mods / kOld / name;
    std::error_code ec;
    const bool replaces = fs::exists(fs::symlink_status(installfs::Extended(live), ec));
    if (replaces && (!installfs::CreateDirectories(old.parent_path(), error) || !installfs::RemoveTree(old, error) ||
                     !installfs::RenameWithRetry(live, old, error))) {
        return GiveUp(old.parent_path());
    }
    if (!installfs::RenameWithRetry(StagingFolder(mods, id), live, error)) {
        FsError ignored;
        if (replaces) installfs::Rename(old, live, ignored);
        return GiveUp(old.parent_path());
    }
    ModCache::Forget(mods, id);
    FsError ignored;
    installfs::RemoveTree(mods / kOld, ignored);
    return true;
}

bool RemoveMod(const fs::path& mods, std::string_view id, FsError& error) {
    const fs::path aside = mods / kRemoved / std::string(id);
    if (!installfs::CreateDirectories(aside.parent_path(), error) || !installfs::RemoveTree(aside, error) ||
        !installfs::Rename(mods / std::string(id), aside, error)) {
        return GiveUp(aside.parent_path());
    }
    ModCache::Forget(mods, id);
    FsError ignored;
    installfs::RemoveTree(mods / kRemoved, ignored);
    return true;
}

bool FinishInterruptedMods(const fs::path& mods) {
    bool found = false;
    FsError error;
    std::error_code ec;
    for (const fs::path& old : FoldersIn(mods / kOld)) {
        found = true;
        const fs::path live = mods / old.filename();
        if (!fs::exists(fs::symlink_status(installfs::Extended(live), ec))) installfs::Rename(old, live, error);
    }
    for (const char* folder : {kStaging, kOld, kRemoved}) {
        if (!fs::exists(fs::symlink_status(installfs::Extended(mods / folder), ec))) continue;
        found = true;
        // A version that could not be put back is kept.
        if (folder == kOld && error.failed()) continue;
        installfs::RemoveTree(mods / folder, error);
    }
    return found;
}

bool RecoverMods(const fs::path& mods) {
    std::error_code ec;
    if (!fs::is_directory(installfs::Extended(mods), ec)) return false;
    const FileLock lock(mods / kModsLockFile);
    return lock.held() && FinishInterruptedMods(mods);
}

} // namespace tsr::mods
