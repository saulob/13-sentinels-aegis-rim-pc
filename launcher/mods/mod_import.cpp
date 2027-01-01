#include "mods/mod_import.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <istream>
#include <map>
#include <memory>
#include <optional>

#include "boot_image.h"
#include "install_lock.h"
#include "localization/ui_text.h"
#include "mods/mod_game.h"
#include "mods/official_archives.h"
#include "mods/text_table.h"
#include "pkg_extract.h"
#include "source_stream.h"
#include "utf8.h"

namespace tsr::mods {
namespace {

namespace fs = std::filesystem;
using installfs::FsError;
using installfs::FsProblem;
using Bytes = std::vector<uint8_t>;

constexpr uint64_t kMostExecutable = 512u << 20;
constexpr uint64_t kSpareSpace = 16u << 20;
constexpr uint32_t kLoadSegment = 1; // PT_LOAD

// Shown by its name; any other translation gets one from its digest (NameTranslation).
struct KnownTranslation {
    std::string_view content_sha256;
    std::string_view id, name, language, language_name;
};
constexpr KnownTranslation kKnownTranslations[] = {
    {"892f6f96be2de6c3aab287243cd7172707dec869cbfdfac1c458ac4cd610770e", "russian-translation", "Russian translation", "ru", "Russian"},
};

std::string Lower(std::string text) {
    for (char& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::span<const uint8_t> BytesOf(const std::string& text) {
    return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
}

std::string JoinLabels(const std::vector<std::string>& labels) {
    std::string text;
    for (size_t i = 0; i < labels.size(); ++i) text += (i == 0 ? "" : i + 1 < labels.size() ? ", " : Tr(" and ")) + labels[i];
    return text;
}

bool Inside(const fs::path& path, const fs::path& folder) {
    std::error_code ec;
    const fs::path relative = fs::weakly_canonical(path, ec).lexically_relative(fs::weakly_canonical(folder, ec));
    return !relative.empty() && *relative.begin() != "..";
}

// The date the package was made, from PUBTOOLINFO's c_date=YYYYMMDD: the only version of its own a package carries.
std::string PackageDate(const std::string& sfo) {
    const std::string info = SfoString(sfo, "PUBTOOLINFO");
    const size_t at = info.find("c_date=");
    if (at == std::string::npos || info.size() < at + 15) return {};
    const std::string date = info.substr(at + 7, 8);
    if (!std::all_of(date.begin(), date.end(), [](unsigned char c) { return std::isdigit(c); })) return {};
    return date.substr(0, 4) + "-" + date.substr(4, 2) + "-" + date.substr(6, 2);
}

// The place of a glyph page in an executable's ELF image, nothing when no loaded segment holds all of it.
std::optional<size_t> PageInElf(const SelfImage& image, uint64_t address) {
    for (size_t i = 0; i < image.headers.size(); ++i) {
        const ProgramHeader& p = image.headers[i];
        if (p.type != kLoadSegment || !image.present[i] || address < p.vaddr || address - p.vaddr > p.filesz ||
            p.filesz - (address - p.vaddr) < kGlyphPageSize) {
            continue;
        }
        const uint64_t offset = p.offset + (address - p.vaddr);
        if (offset + kGlyphPageSize <= image.elf.size()) return size_t(offset);
    }
    return std::nullopt;
}

struct InstalledBuild {
    const GameBuild* build = nullptr;
    LanguageArchives game;
};

struct PackageArchive {
    std::string name;
    CpkArchive contents;
};

struct Candidate {
    const PackageArchive* archive;
    CpkEntry entry;
    std::string path; // lower case
};

class Importer {
public:
    Importer(InstallSource source, const fs::path& path, const GameRoots& roots, const fs::path& mods, const ImportHooks& hooks,
             std::span<const GameBuild> builds)
        : path_(path), roots_(roots), mods_(mods), hooks_(hooks), builds_(builds) {
        result_.source = source;
    }

    ImportResult Run() {
        try {
            if (Import()) result_.status = already_ ? ImportStatus::kAlreadyInstalled : ImportStatus::kInstalled;
        } catch (const std::exception& e) {
            Fail(ImportStatus::kReadFailed, "", std::string("unexpected error: ") + e.what());
        }
        if (!result_.ok() && !staging_.empty()) {
            FsError ignored;
            installfs::RemoveTree(staging_, ignored);
        }
        if (lock_ && lock_->held()) {
            std::error_code ec;
            fs::remove(installfs::Extended(StagingFolder(mods_, "import").parent_path()), ec); // only when it is empty
        }
        return std::move(result_);
    }

private:
    bool Fail(ImportStatus status, std::string reason, std::string detail = {}) {
        result_.status = status;
        result_.reason = std::move(reason);
        if (!detail.empty()) result_.log.push_back(std::move(detail));
        return false;
    }

    bool FailFile(const FsError& error) {
        const FsProblem problem = error.problem();
        const ImportStatus status = problem == FsProblem::kDiskFull      ? ImportStatus::kNoSpace
                                    : problem == FsProblem::kPathTooLong ? ImportStatus::kPathTooLong
                                    : error.operation == "read"          ? ImportStatus::kReadFailed
                                                                         : ImportStatus::kWriteFailed;
        return Fail(status, problem == FsProblem::kInUse ? "A file is in use by another program." : "", error.Describe());
    }

    bool Cancelled() { return Fail(ImportStatus::kCancelled, "", "cancelled"); }
    bool Go(uint64_t done, uint64_t total) const { return !hooks_.progress || hooks_.progress(done, total); }
    void Phase(const char* text) const {
        if (hooks_.phase) hooks_.phase(text);
    }

    bool Import() {
        lock_ = std::make_unique<FileLock>(mods_ / kModsLockFile);
        if (!lock_->held()) return Fail(ImportStatus::kBusy, "");
        FinishInterruptedMods(mods_);
        Phase("Checking the mod...");
        if (!OpenSource()) return false;
        return native_ ? ImportNative() : ImportPackage();
    }

    // ------------------------------------------------------------- the source ---

    bool OpenSource() {
        if (result_.source == InstallSource::kPackage) {
            PackageResult opened = package_.Open(path_);
            if (opened.ok()) opened = package_.LoadFiles();
            if (!opened.ok()) {
                const ImportStatus status = opened.code == PackageResult::kNotPackage    ? ImportStatus::kNotAMod
                                            : opened.code == PackageResult::kIncomplete  ? ImportStatus::kIncomplete
                                            : opened.code == PackageResult::kUnsupported ? ImportStatus::kNotAMod
                                                                                         : ImportStatus::kReadFailed;
                return Fail(status, "", opened.detail);
            }
            source_ = OpenPackageSource(package_);
            sfo_ = package_.sfo();
            return true;
        }
        std::error_code ec;
        if (!fs::is_directory(installfs::Extended(path_), ec)) return Fail(ImportStatus::kNotAMod, "", "not a folder");
        if (Inside(path_, mods_) || Inside(mods_, path_) || Inside(path_, roots_.prepared)) {
            return Fail(ImportStatus::kUnsafe, "The folder is one the game uses. Choose a folder outside of it.", "overlapping folders");
        }
        const installfs::TreeListing tree = installfs::ListTree(path_, {});
        if (tree.problem == installfs::TreeProblem::kUnreadable) return Fail(ImportStatus::kReadFailed, "", tree.error.Describe());
        if (tree.problem != installfs::TreeProblem::kNone) {
            return Fail(ImportStatus::kUnsafe, "It has links or special files: " + Utf8(tree.where), "not a plain folder");
        }
        native_ = fs::is_regular_file(installfs::Extended(path_ / kManifestFile), ec);
        if (native_) return true;
        source_ = OpenFolderSource(path_);
        Bytes sfo;
        if (!source_->Read("sce_sys/param.sfo", 1u << 20, sfo)) return Fail(ImportStatus::kNotAMod, "", "no manifest.json and no sce_sys/param.sfo");
        sfo_.assign(sfo.begin(), sfo.end());
        return true;
    }

    // The installed builds of the edition the mod is for, and their archives in the language it replaces.
    bool FindInstalled(const std::function<bool(const GameBuild&)>& wanted) {
        const std::vector<const GameBuild*> prepared = PreparedBuilds(roots_, builds_);
        for (const GameBuild* build : prepared) {
            if (!wanted(*build)) continue;
            installed_.push_back({build, {}});
            result_.installed.push_back(build->label);
        }
        if (!installed_.empty()) return true;
        for (const GameBuild* build : prepared) result_.installed.push_back(build->label);
        return false;
    }

    bool OpenInstalled(std::string_view language_key) {
        std::string error;
        for (InstalledBuild& installed : installed_) {
            const TextLanguage* language = LanguageNamed(*installed.build, language_key);
            if (!language) return Fail(ImportStatus::kIncompatible, std::string(installed.build->label) + " does not have the language it replaces.");
            if (!installed.game.Open(BuildPaths(roots_, *installed.build).app0, *installed.build, *language, &error)) {
                return Fail(ImportStatus::kReadFailed, "The installed game's archives cannot be read.", std::string(installed.build->label) + ": " + error);
            }
        }
        return true;
    }

    // ------------------------------------------------- a package or its folder ---

    bool ImportPackage() {
        const GameCheck identity = CheckPackageIdentity(sfo_, builds_);
        const std::string title_id = SfoString(sfo_, "TITLE_ID"), app_ver = SfoString(sfo_, "APP_VER");
        result_.log.push_back("package " + SfoString(sfo_, "CONTENT_ID") + ", " + title_id + ", APP_VER " + app_ver + ", VERSION " +
                              SfoString(sfo_, "VERSION") + ", CATEGORY " + SfoString(sfo_, "CATEGORY"));
        if (identity.state != GameFileState::kValid) {
            const bool known_title = std::any_of(builds_.begin(), builds_.end(), [&](const GameBuild& b) { return title_id == b.title_id; });
            return known_title ? Fail(ImportStatus::kUnknownVersion, title_id + " " + app_ver, identity.detail)
                               : Fail(ImportStatus::kWrongGame, "", identity.detail);
        }
        named_ = identity.build;
        result_.made_for = named_->label;
        result_.region = named_->region;
        if (!OpenArchives()) return false;
        const bool official = IsOfficial();
        if (!FindInstalled([&](const GameBuild& build) { return SameEdition(build, *named_); })) {
            if (official && ReadExecutable() && identity_.accepted()) return FailOfficial();
            return Fail(result_.installed.empty() ? ImportStatus::kBaseMissing : ImportStatus::kOtherRegion, "");
        }
        if (!CheckExecutable()) return false;
        if (official) return identity_.accepted() ? FailOfficial() : Fail(ImportStatus::kNothingToImport, "", "the official archives with a changed executable");
        return ChooseLanguage() && OpenInstalled(language_->key) && FindChanges() && Extract() && NameTranslation() && Finish();
    }

    bool OpenArchives() {
        for (const SourceEntry& file : source_->Files()) {
            if (!LanguageOfArchive(*named_, file.path)) continue;
            auto archive = std::make_unique<PackageArchive>();
            archive->name = file.path;
            SourceStreamBuffer buffer(*source_, file.path, file.size);
            std::istream stream(&buffer);
            std::string error;
            if (!archive->contents.OpenStream(stream, &error)) return Fail(ImportStatus::kDamaged, file.path + " cannot be read.", file.path + ": " + error);
            for (const CpkEntry& entry : archive->contents.entries()) {
                if (entry.offset > file.size || entry.size > file.size - entry.offset) {
                    return Fail(ImportStatus::kDamaged, file.path + " is cut off.", file.path + ": " + entry.path + " is outside the archive");
                }
            }
            archives_.push_back(std::move(archive));
        }
        if (archives_.empty()) return Fail(ImportStatus::kNothingToImport, "", "no archive of the game in it");
        const std::vector<const char*> order = [&] {
            std::vector<const char*> names{named_->regional_archive};
            names.insert(names.end(), named_->extra_files.begin(), named_->extra_files.end());
            return names;
        }();
        const auto rank = [&](const std::string& name) {
            return std::find_if(order.begin(), order.end(), [&](const char* n) { return Lower(n) == Lower(name); }) - order.begin();
        };
        std::sort(archives_.begin(), archives_.end(), [&](const auto& a, const auto& b) { return rank(a->name) < rank(b->name); });
        return true;
    }

    bool IsOfficial() const {
        return std::all_of(archives_.begin(), archives_.end(), [](const auto& archive) {
            const std::string toc = Sha256Hex(std::span<const uint8_t>(archive->contents.StoredToc()));
            return std::any_of(std::begin(kOfficialArchives), std::end(kOfficialArchives), [&](const OfficialArchive& official) {
                return official.toc_sha256 == toc && Lower(std::string(official.name)) == Lower(archive->name);
            });
        });
    }

    bool FailOfficial() {
        if (!FinishedLayer(*named_).update) return Fail(ImportStatus::kOfficialPackage, "");
        return Fail(ImportStatus::kOfficialUpdate, installed_.empty() ? "Install the " + result_.region + " game first." : "");
    }

    bool ReadExecutable() {
        if (!source_->Read("eboot.bin", kMostExecutable, executable_)) return Fail(ImportStatus::kIncomplete, "eboot.bin is missing.", "eboot.bin cannot be read");
        identity_ = IdentifyExecutable(executable_, named_, named_->title_id, builds_);
        result_.log.push_back("eboot.bin SHA-256 " + identity_.sha256 + ", canonical " +
                              (identity_.canonical_sha256.empty() ? "none" : identity_.canonical_sha256) + ": " + FileKindName(identity_.kind));
        return true;
    }

    // The package's executable is never installed, but it says what the package is: the build's own one, or that one with
    // other letter records. Anything else is refused.
    bool CheckExecutable() {
        if (!ReadExecutable()) return false;
        if (identity_.accepted()) return true;
        if (identity_.kind == FileKind::kIncomplete || identity_.kind == FileKind::kCorrupted) {
            return Fail(ImportStatus::kDamaged, "eboot.bin is damaged.", identity_.problem);
        }
        if (identity_.kind != FileKind::kUnknown) return Fail(ImportStatus::kUnknownExecutable, "", identity_.problem);
        SelfImage image = ReadSelf(executable_);
        for (const TextLanguage& language : named_->text_languages) {
            std::vector<Bytes> original;
            for (const InstalledBuild& installed : installed_) {
                original = ReadGlyphPages(BuildPaths(roots_, *installed.build).image_dir, *installed.build, language.key);
                if (!original.empty()) break;
            }
            for (size_t font = 0; font < original.size(); ++font) {
                const std::optional<uint64_t> address = GlyphPageAddress(*named_, font, language.key);
                const std::optional<size_t> at = address ? PageInElf(image, *address) : std::nullopt;
                if (!at) return Fail(ImportStatus::kUnknownExecutable, "", "the font tables are not where the build has them");
                const std::span<uint8_t> page(image.elf.data() + *at, kGlyphPageSize);
                // Empty when another language shares the page: it is restored already.
                const std::vector<GlyphRecord> changed = ChangedGlyphs(font, original[font], page);
                if (!changed.empty()) glyph_pages_.push_back(*address);
                glyphs_.insert(glyphs_.end(), changed.begin(), changed.end());
                std::copy(original[font].begin(), original[font].end(), page.begin());
            }
        }
        const CanonicalIdentity restored = CanonicalIdentityOf(executable_, image);
        if (glyphs_.empty() || !IsBuildCanonical(*named_, restored.sha256)) {
            return Fail(ImportStatus::kUnknownExecutable, "", "with the game's own letters in it the executable is still no known one");
        }
        if (std::any_of(glyphs_.begin(), glyphs_.end(), [](const GlyphRecord& g) { return g.code < 0x20; })) {
            return Fail(ImportStatus::kUnknownExecutable, "", "it changes letter records of control characters");
        }
        result_.log.push_back("the executable is " + std::string(named_->label) + "'s with " + std::to_string(glyphs_.size()) + " letter records changed");
        return true;
    }

    bool ChooseLanguage() {
        for (const auto& archive : archives_) {
            const std::string toc = Sha256Hex(std::span<const uint8_t>(archive->contents.StoredToc()));
            const bool official = std::any_of(std::begin(kOfficialArchives), std::end(kOfficialArchives), [&](const OfficialArchive& a) { return a.toc_sha256 == toc; });
            if (official) continue;
            const TextLanguage* language = LanguageOfArchive(*named_, archive->name);
            if (language_ && language_ != language) return Fail(ImportStatus::kIncompatible, "It changes more than one language of the game.");
            language_ = language;
        }
        if (!language_) language_ = LanguageOfArchive(*named_, archives_.front()->name);
        for (const uint64_t page : glyph_pages_) {
            bool shown = false;
            for (size_t font = 0; font < GlyphFonts().size(); ++font) shown = shown || GlyphPageAddress(*named_, font, language_->key) == page;
            if (!shown) return Fail(ImportStatus::kIncompatible, "It changes the letters of more than one language of the game.");
        }
        return true;
    }

    bool ReadStored(const PackageArchive& archive, const CpkEntry& entry, Bytes& out) const {
        return source_->ReadRange(archive.name, entry.offset, entry.size, out);
    }

    bool FindChanges() {
        Phase("Comparing with the installed game...");
        const LanguageArchives& own = installed_.back().game;
        std::map<std::string, Candidate> last; // the archive laid over the others decides
        size_t unknown = 0;
        for (const auto& archive : archives_) {
            if (LanguageOfArchive(*named_, archive->name) != language_) continue;
            for (const CpkEntry& entry : archive->contents.entries()) {
                std::string path = Lower(entry.path);
                if (!IsReplaceablePath(path)) continue;
                if (!own.Find(path)) {
                    ++unknown;
                    continue;
                }
                last.insert_or_assign(path, Candidate{archive.get(), entry, path});
            }
        }
        size_t done = 0;
        for (auto& [path, candidate] : last) {
            if (!Go(done++, last.size())) return Cancelled();
            const LanguageArchives::Entry mine = own.Find(path);
            Bytes theirs, ours;
            if (candidate.entry.size == mine.entry->size && candidate.entry.extract_size == mine.entry->extract_size) {
                std::ifstream in(installfs::Extended(mine.archive->file), std::ios::binary);
                ours.resize(mine.entry->size);
                in.seekg(std::streamoff(mine.entry->offset));
                in.read(reinterpret_cast<char*>(ours.data()), std::streamsize(ours.size()));
                if (!in) return Fail(ImportStatus::kReadFailed, "The installed game's archives cannot be read.", mine.archive->name + ": " + path);
                if (!ReadStored(*candidate.archive, candidate.entry, theirs)) return Fail(ImportStatus::kReadFailed, "", candidate.archive->name + ": " + path);
                if (ours == theirs) continue;
            }
            if (candidate.entry.extract_size == 0 || candidate.entry.extract_size > kMostResourceBytes) return Fail(ImportStatus::kDamaged, path + " has an impossible size.");
            changes_.push_back(candidate);
        }
        result_.log.push_back(std::to_string(changes_.size()) + " changed entries, " + std::to_string(last.size() - changes_.size()) + " the same as the installed " +
                              installed_.back().build->label + ", " + std::to_string(unknown) + " it does not have");
        return !changes_.empty() || Fail(ImportStatus::kNothingToImport, "");
    }

    bool PrepareStaging(uint64_t bytes, const std::string& id, size_t longest) {
        FsError error;
        staging_ = StagingFolder(mods_, id);
        if (!installfs::OpensWithoutPrefix(mods_ / ".staging" / id / std::string(longest, 'x'))) return Fail(ImportStatus::kPathTooLong, "");
        result_.space_needed = bytes + kSpareSpace;
        if (!installfs::CreateDirectories(mods_, error) || !installfs::SpaceAvailable(mods_, result_.space_available, error)) return FailFile(error);
        if (result_.space_available < result_.space_needed) return Fail(ImportStatus::kNoSpace, "");
        return (installfs::RemoveTree(staging_, error) && installfs::CreateDirectories(staging_, error)) || FailFile(error);
    }

    bool WriteResource(const std::string& file, std::span<const uint8_t> bytes) {
        FsError error;
        const fs::path to = staging_ / PathFromUtf8(file);
        if (!installfs::CreateDirectories(to.parent_path(), error) || !installfs::WriteNewFile(to, bytes.data(), bytes.size(), error)) return FailFile(error);
        result_.files++;
        result_.bytes += bytes.size();
        return true;
    }

    // Adds one file of the mod, or two where the builds number a text table differently.
    bool AddResource(const Candidate& change, const Bytes& bytes) {
        if (const std::string why = ContentProblem(change.path, bytes); !why.empty()) return Fail(ImportStatus::kDamaged, change.path + ": " + why + ".");
        const bool is_text = change.path.ends_with(".fms");
        const bool is_texture = change.path.ends_with(".ftx");
        std::optional<std::vector<std::string>> table;
        if (is_text) table = ParseTextTable(bytes);
        ModResource whole{change.path, "resources/" + change.path, uint32_t(bytes.size()), Sha256Hex(bytes), {}, {}};
        whole.builds.push_back(BuildKey(*named_));
        std::map<size_t, ModResource> renumbered;
        bool changed = false;
        for (InstalledBuild& installed : installed_) {
            const std::string key = BuildKey(*installed.build);
            const LanguageArchives::Entry own = installed.game.Find(change.path);
            const Bytes original = own ? own.archive->original.Read(*own.entry) : Bytes();
            if (original.empty()) {
                Exclude(installed, "it has no " + change.path);
                continue;
            }
            changed = changed || original != bytes;
            const std::string source = Sha256Hex(original);
            ModResource* use = &whole;
            if (is_texture && original.size() != bytes.size()) {
                Exclude(installed, change.path + " has another size");
                continue;
            }
            if (is_text) {
                const std::optional<std::vector<std::string>> theirs = ParseTextTable(original);
                const std::optional<std::vector<std::string>> fitted = theirs ? TableForRecordCount(change.path, *table, theirs->size()) : std::nullopt;
                if (!fitted) {
                    Exclude(installed, change.path + " has " + std::to_string(table->size()) + " texts, the installed game's " + std::to_string(theirs ? theirs->size() : 0));
                    continue;
                }
                if (const std::optional<size_t> record = FirstFormatMismatch(*theirs, *fitted)) {
                    Exclude(installed, "text " + std::to_string(*record) + " of " + change.path + " does not have the values the game fills in");
                    continue;
                }
                if (fitted->size() != table->size()) {
                    const auto [variant, added] = renumbered.try_emplace(fitted->size());
                    if (added) {
                        const Bytes rebuilt = BuildTextTable(*fitted);
                        const std::string file = "resources/" + key + "/" + change.path;
                        variant->second = {change.path, file, uint32_t(rebuilt.size()), Sha256Hex(rebuilt), {}, {}};
                        if (!WriteResource(file, rebuilt)) return false;
                    }
                    use = &variant->second;
                }
            }
            if (std::find(use->builds.begin(), use->builds.end(), key) == use->builds.end()) use->builds.push_back(key);
            use->sources.emplace_back(key, source);
        }
        content_.push_back(change.path + " " + std::to_string(whole.size) + " " + whole.sha256 + "\n");
        if (!changed) return true;
        if (!WriteResource(whole.file, bytes)) return false;
        manifest_.resources.push_back(std::move(whole));
        for (auto& [records, resource] : renumbered) manifest_.resources.push_back(std::move(resource));
        return true;
    }

    void Exclude(InstalledBuild& installed, const std::string& why) {
        const std::string key = BuildKey(*installed.build);
        if (excluded_.contains(key)) return;
        excluded_[key] = why;
        result_.log.push_back(std::string(installed.build->label) + " cannot use it: " + why);
    }

    bool Extract() {
        uint64_t total = 0, done = 0;
        size_t longest = std::strlen(kManifestFile);
        for (const Candidate& change : changes_) {
            total += change.entry.extract_size;
            longest = std::max(longest, std::strlen("resources/CUSA00000-0.00-edition/") + change.path.size());
        }
        if (!PrepareStaging(total, "import", longest)) return false;
        Phase("Extracting the mod...");
        for (const Candidate& change : changes_) {
            if (!Go(done, total * 2)) return Cancelled();
            Bytes stored;
            std::string error;
            if (!ReadStored(*change.archive, change.entry, stored)) return Fail(ImportStatus::kReadFailed, "", change.archive->name + ": cannot read " + change.path);
            const Bytes bytes = CpkArchive::Decode(change.entry, std::move(stored), &error);
            if (bytes.empty() || bytes.size() != change.entry.extract_size) {
                return Fail(ImportStatus::kDamaged, change.path + " cannot be unpacked.", change.archive->name + ": " + change.path + ": " + error);
            }
            if (!AddResource(change, bytes)) return false;
            done += bytes.size();
        }
        extracted_ = total;
        if (manifest_.resources.empty()) return Fail(ImportStatus::kNothingToImport, "");
        return FinishBuilds();
    }

    // The builds the mod can be used with: those installed whose files it fits, and the one the package was made for.
    bool FinishBuilds() {
        std::vector<std::string> keys;
        std::string why;
        size_t usable = 0;
        for (const InstalledBuild& installed : installed_) {
            const auto excluded = excluded_.find(BuildKey(*installed.build));
            if (excluded != excluded_.end()) {
                why = std::string(installed.build->label) + ": " + excluded->second + ".";
                continue;
            }
            ++usable;
            keys.push_back(BuildKey(*installed.build));
            result_.builds.push_back(installed.build->label);
        }
        if (!usable) return Fail(ImportStatus::kIncompatible, why);
        const std::string named = BuildKey(*named_);
        if (!excluded_.contains(named) && std::find(keys.begin(), keys.end(), named) == keys.end()) {
            keys.push_back(named);
            result_.builds.push_back(named_->label);
        }
        manifest_.builds = keys;
        for (ModResource& resource : manifest_.resources) {
            std::erase_if(resource.builds, [&](const std::string& key) { return std::find(keys.begin(), keys.end(), key) == keys.end(); });
            std::erase_if(resource.sources, [&](const auto& source) { return std::find(keys.begin(), keys.end(), source.first) == keys.end(); });
        }
        std::erase_if(manifest_.resources, [](const ModResource& resource) { return resource.builds.empty(); });
        for (ModResource& resource : manifest_.resources) {
            if (resource.builds.size() == keys.size()) resource.builds.clear();
        }
        return true;
    }

    bool NameTranslation() {
        std::sort(content_.begin(), content_.end());
        std::string content;
        for (const std::string& line : content_) content += line;
        for (const GlyphRecord& glyph : glyphs_) {
            char line[64];
            std::snprintf(line, sizeof(line), "%s %u ", std::string(GlyphFonts()[glyph.font].name).c_str(), unsigned(glyph.code));
            content += line;
            for (const uint8_t b : glyph.data) {
                std::snprintf(line, sizeof(line), "%02x", unsigned(b));
                content += line;
            }
            content += '\n';
        }
        const std::string digest = Sha256Hex(BytesOf(content));
        result_.log.push_back("content digest " + digest);
        manifest_.type = ModType::kTranslation;
        manifest_.replaces_language = std::string(language_->key);
        manifest_.glyphs = glyphs_;
        manifest_.version = PackageDate(sfo_);
        if (manifest_.version.empty()) manifest_.version = "1";
        manifest_.id = "translation-" + Lower(named_->title_id) + "-" + digest.substr(0, 8);
        manifest_.name = "Translation " + digest.substr(0, 8) + " for " + named_->region;
        manifest_.language = "und";
        manifest_.language_name = "Unknown language";
        for (const KnownTranslation& known : kKnownTranslations) {
            if (known.content_sha256 != digest) continue;
            manifest_.id = std::string(known.id);
            manifest_.name = std::string(known.name);
            manifest_.language = std::string(known.language);
            manifest_.language_name = std::string(known.language_name);
        }
        manifest_.description = "Imported from a package made for " + result_.made_for + ".";
        manifest_text_ = WriteManifest(manifest_);
        return true;
    }

    // --------------------------------------------------- a folder with a manifest ---

    bool ImportNative() {
        InstalledMod mod = ReadModFolder(path_);
        if (!mod.usable()) return Fail(ImportStatus::kNotAMod, mod.problem);
        manifest_ = mod.manifest;
        result_.log.push_back("mod " + manifest_.id + " " + manifest_.version + ", " + std::to_string(manifest_.resources.size()) + " files");
        for (const GameBuild& build : builds_) {
            if (manifest_.Supports(build)) result_.builds.push_back(build.label);
        }
        if (!FindInstalled([&](const GameBuild& build) { return manifest_.Supports(build); })) {
            return Fail(result_.builds.empty()      ? ImportStatus::kUnknownVersion
                        : result_.installed.empty() ? ImportStatus::kBaseMissing
                                                    : ImportStatus::kOtherBuild, "");
        }
        uint64_t total = 0, done = 0;
        size_t longest = std::strlen(kManifestFile);
        for (const ModResource& resource : manifest_.resources) {
            total += resource.size;
            longest = std::max(longest, resource.file.size());
        }
        const ModFilesCheck files = CheckModFiles(mod, [&](uint64_t at, uint64_t) { return Go(at, total * 3); });
        if (files.cancelled) return Cancelled();
        if (!files.problem.empty()) return Fail(files.unreadable ? ImportStatus::kReadFailed : ImportStatus::kDamaged, files.problem + ".");
        const std::string language = manifest_.replaces_language;
        for (InstalledBuild& installed : installed_) {
            if (!OpenOne(installed, language)) return false;
            std::string problem = FitProblem(mod, *installed.build, installed.game);
            if (problem.empty()) problem = TextProblem(mod, *installed.build, installed.game);
            if (!problem.empty()) Exclude(installed, problem);
        }
        std::erase_if(installed_, [&](const InstalledBuild& installed) { return excluded_.contains(BuildKey(*installed.build)); });
        if (installed_.empty()) return Fail(ImportStatus::kIncompatible, "Its files do not fit the installed game: " + excluded_.begin()->second + ".");
        if (!PrepareStaging(total, "import", longest)) return false;
        Phase("Copying the mod...");
        for (const ModResource& resource : manifest_.resources) {
            FsError error;
            const fs::path to = staging_ / PathFromUtf8(resource.file);
            if (!installfs::CreateDirectories(to.parent_path(), error)) return FailFile(error);
            const installfs::CopyOutcome copied = installfs::CopyFileTo(mod.FileOf(resource), to, resource.size, [&](uint64_t part) {
                return Go(total + done + part, total * 3);
            }, error);
            if (copied == installfs::CopyOutcome::kCancelled) return Cancelled();
            if (copied != installfs::CopyOutcome::kCopied) return FailFile(error);
            done += resource.size;
            result_.files++;
        }
        result_.bytes = total;
        extracted_ = total * 2;
        // The bytes that were checked, not a second reading of the file.
        manifest_text_ = WriteManifest(manifest_);
        return Finish();
    }

    bool OpenOne(InstalledBuild& installed, const std::string& language_key) {
        const TextLanguage* language = language_key.empty() ? &installed.build->text_languages.front() : LanguageNamed(*installed.build, language_key);
        std::string error;
        if (!language) return Fail(ImportStatus::kIncompatible, std::string(installed.build->label) + " does not have the language it replaces.");
        return installed.game.Open(BuildPaths(roots_, *installed.build).app0, *installed.build, *language, &error) ||
               Fail(ImportStatus::kReadFailed, "The installed game's archives cannot be read.", std::string(installed.build->label) + ": " + error);
    }

    // ------------------------------------------------------------ the activation ---

    bool Finish() {
        result_.id = manifest_.id;
        result_.name = manifest_.name;
        result_.version = manifest_.version;
        result_.language_name = manifest_.language_name;
        FsError error;
        const std::vector<InstalledMod> installed = ListMods(mods_);
        const InstalledMod* same = FindMod(installed, manifest_.id);
        Phase("Checking the files...");
        if (same && same->usable() && same->manifest_sha256 == Sha256Hex(BytesOf(manifest_text_)) && CheckModFiles(*same).problem.empty()) {
            already_ = true;
            installfs::RemoveTree(staging_, error);
            return true;
        }
        if (!installfs::WriteNewFile(staging_ / kManifestFile, manifest_text_.data(), manifest_text_.size(), error)) return FailFile(error);
        const InstalledMod staged = ReadModFolder(staging_);
        if (!staged.usable()) return Fail(ImportStatus::kDamaged, "Its manifest is not valid: " + staged.problem + ".");
        const uint64_t total = extracted_ + std::max<uint64_t>(result_.bytes, 1);
        const ModFilesCheck check = CheckModFiles(staged, [&](uint64_t at, uint64_t) { return Go(extracted_ + at, total); });
        if (check.cancelled) return Cancelled();
        if (!check.problem.empty()) return Fail(ImportStatus::kWriteFailed, "", "read back: " + check.problem);
        const fs::path ready = StagingFolder(mods_, manifest_.id);
        if (ready != staging_ && (!installfs::RemoveTree(ready, error) || !installfs::RenameWithRetry(staging_, ready, error))) return FailFile(error);
        staging_ = ready;
        if (!ActivateStagedMod(mods_, manifest_.id, error)) return FailFile(error);
        staging_.clear();
        const std::vector<InstalledMod> now = ListMods(mods_);
        if (const InstalledMod* active = FindMod(now, manifest_.id)) {
            ModCache cache(mods_, *active);
            cache.SetFilesVerified();
            for (const InstalledBuild& build : installed_) {
                if (!native_ && !excluded_.contains(BuildKey(*build.build))) cache.SetGameVerified(BuildKey(*build.build), build.game.Fingerprint());
            }
        }
        return true;
    }

    fs::path path_;
    GameRoots roots_;
    fs::path mods_;
    const ImportHooks& hooks_;
    std::span<const GameBuild> builds_;
    ImportResult result_;
    std::unique_ptr<FileLock> lock_;
    Package package_;
    std::unique_ptr<GameSource> source_;
    std::string sfo_;
    bool native_ = false, already_ = false;
    const GameBuild* named_ = nullptr;
    Bytes executable_;
    FileIdentity identity_;
    const TextLanguage* language_ = nullptr;
    std::vector<InstalledBuild> installed_;
    std::vector<std::unique_ptr<PackageArchive>> archives_;
    std::vector<Candidate> changes_;
    std::vector<GlyphRecord> glyphs_;
    std::vector<uint64_t> glyph_pages_; // addresses of the pages those records change
    std::map<std::string, std::string> excluded_; // build key: why it cannot use the mod
    std::vector<std::string> content_;
    ModManifest manifest_;
    std::string manifest_text_;
    fs::path staging_;
    uint64_t extracted_ = 0;
};

} // namespace

Bytes ReadBootImage(const fs::path& image_dir, uint64_t address, size_t size) {
    std::ifstream in(installfs::Extended(image_dir / "boot.bin"), std::ios::binary | std::ios::ate);
    const std::streamoff file_size = in ? std::streamoff(in.tellg()) : 0;
    uint8_t head[16];
    in.seekg(0);
    if (file_size < 16 || !in.read(reinterpret_cast<char*>(head), sizeof(head)) ||
        std::memcmp(head, kBootImageMagic.data(), kBootImageMagic.size()) != 0) {
        return {};
    }
    uint64_t image_size = 0;
    for (int i = 7; i >= 0; --i) image_size = image_size << 8 | head[8 + i];
    if (image_size > uint64_t(file_size) - sizeof(head) || address > image_size || image_size - address < size) return {};
    Bytes bytes(size);
    in.seekg(file_size - std::streamoff(image_size) + std::streamoff(address));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size))) return {};
    return bytes;
}

std::vector<Bytes> ReadGlyphPages(const fs::path& image_dir, const GameBuild& build, std::string_view language) {
    std::vector<Bytes> pages;
    for (size_t font = 0; font < GlyphFonts().size(); ++font) {
        const std::optional<uint64_t> address = GlyphPageAddress(build, font, language);
        if (!address) continue;
        Bytes page = ReadBootImage(image_dir, *address, kGlyphPageSize);
        if (!IsOriginalGlyphPage(page, build, font, language)) return {};
        pages.push_back(std::move(page));
    }
    return pages;
}

ImportResult ImportMod(InstallSource source, const fs::path& path, const GameRoots& roots, const fs::path& mods, const ImportHooks& hooks,
                       std::span<const GameBuild> builds) {
    return Importer(source, path, roots, mods, hooks, builds).Run();
}

InstallMessage DescribeImport(const ImportResult& r) {
    const char* what = r.source == InstallSource::kPackage ? "package" : "folder";
    const std::string installed = JoinLabels(r.installed);
    const auto because = [&](std::string text) { return r.reason.empty() ? text : text + "\n\n" + r.reason; };
    const std::string kept = " Nothing was changed.";
    switch (r.status) {
    case ImportStatus::kInstalled:
        return {"Mod installed", r.name + " " + r.version + " can be used with " + JoinLabels(r.builds) + "."};
    case ImportStatus::kAlreadyInstalled:
        return {"Already installed", r.name + " " + r.version + " is already installed and its files are complete."};
    case ImportStatus::kCancelled: return {"Cancelled", "The mod was not installed." + kept};
    case ImportStatus::kBusy: return {"Mods in use", "Another window of the launcher is changing the mods. Try again when it is done."};
    case ImportStatus::kNotAMod:
        return {"Not a mod", because(std::string("The ") + what + " is no mod the port can read. Choose the translation's .pkg file, the folder it was "
                                     "extracted to, or a mod folder with a manifest.json.")};
    case ImportStatus::kWrongGame: return {"Another game", std::string("The ") + what + " is not for 13 Sentinels: Aegis Rim." + kept};
    case ImportStatus::kUnknownVersion:
        return {"Unknown game version", because(std::string("The ") + what + " is for a version of the game the port does not support." + kept)};
    case ImportStatus::kOfficialPackage:
        return {"Official game", std::string("The ") + what + " is the official " + r.made_for + " game, not a mod. Use Install game on the Play page."};
    case ImportStatus::kOfficialUpdate:
        return {"Official update", because(std::string("The ") + what + " is the official " + r.made_for + " update, not a mod. Use Install update on the Play page.")};
    case ImportStatus::kBaseMissing:
        return {"Game not installed", "The mod is for " + (r.made_for.empty() ? JoinLabels(r.builds) : r.made_for) + ". Install the " +
                                          (r.region.empty() ? "" : r.region + " ") + "game first, then install the mod."};
    case ImportStatus::kOtherRegion:
        return {"Mod for another region", "The mod is for " + r.made_for + " and the installed game is " + installed + ". Install the " + r.region + " game to use it."};
    case ImportStatus::kOtherBuild:
        return {"Mod for another version", "The mod is for " + JoinLabels(r.builds) + " and the installed game is " + installed + "."};
    case ImportStatus::kUnknownExecutable:
        return {"Unknown game executable", std::string("The ") + what + " has a game executable the port does not know, changed in more than its letters. "
                                           "It is not safe to say what it needs, so nothing was installed."};
    case ImportStatus::kIncomplete: return {"Incomplete mod", because(std::string("The ") + what + " is not complete. Download it again." + kept)};
    case ImportStatus::kDamaged: return {"Damaged mod", because(std::string("The ") + what + " has damaged files." + kept)};
    case ImportStatus::kIncompatible: return {"Mod does not fit", because("The mod's files do not fit the installed game (" + installed + ")." + kept)};
    case ImportStatus::kNothingToImport:
        return {"Nothing to install", std::string("The ") + what + " has no texts, textures or fonts that differ from the installed game's."};
    case ImportStatus::kUnsafe: return {"Folder refused", because("The folder cannot be installed as a mod.")};
    case ImportStatus::kNoSpace: {
        std::string text = "There is not enough free space for the mod.";
        if (r.space_needed > r.space_available && r.space_needed) {
            text += " It needs " + std::to_string((r.space_needed >> 20) + 1) + " MB and " + std::to_string(r.space_available >> 20) + " MB are free.";
        }
        return {"Not enough space", text + kept};
    }
    case ImportStatus::kReadFailed: return {"Could not read the mod", because(std::string("A file of the ") + what + " or of the game could not be read." + kept)};
    case ImportStatus::kWriteFailed: return {"Could not install the mod", because("The mods folder could not be written." + kept)};
    case ImportStatus::kPathTooLong: return {"Path too long", "The port's folder is too deep for Windows. Move it to a shorter path, such as C:\\Games, and try again."};
    }
    return {"Could not install the mod", kept};
}

} // namespace tsr::mods
