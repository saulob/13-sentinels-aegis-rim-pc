#include "mods/mod_game.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>

#include "controller_prompts.h"
#include "crypto.h"
#include "game_files.h"
#include "mods/mod_prompts.h"
#include "mods/text_table.h"
#include "utf8.h"

namespace tsr::mods {
namespace {

namespace fs = std::filesystem;

// "US" of ROBO_PATCH_US.CPK, empty for an archive without a language.
std::string_view LanguageSuffix(std::string_view archive) {
    const std::string_view stem = archive.substr(0, archive.size() - std::min<size_t>(archive.size(), 4));
    return stem.size() >= 7 && stem[stem.size() - 3] == '_' ? stem.substr(stem.size() - 2) : std::string_view();
}

bool SameName(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

std::vector<uint8_t> ReadStart(const fs::path& file, size_t size) {
    std::ifstream in(installfs::Extended(file), std::ios::binary);
    std::vector<uint8_t> bytes(size);
    in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size));
    bytes.resize(size_t(std::max<std::streamsize>(in.gcount(), 0)));
    return bytes;
}

std::string EntryProblem(const InstalledMod& mod, const ModResource& resource, const LanguageArchives& game) {
    const LanguageArchives::Entry own = game.Find(resource.path);
    if (!own) return "the installed game has no " + resource.path;
    if (resource.path.ends_with(".ftx") && resource.size != own.entry->extract_size) {
        return resource.path + " has another size than the installed game's";
    }
    if (resource.path.ends_with(".fms")) {
        const auto mine = TextTableRecords(ReadStart(mod.FileOf(resource), 0x20));
        const auto theirs = TextTableRecords(own.archive->original.ReadHead(*own.entry));
        if (!mine) return resource.path + " cannot be read";
        if (!theirs) return "the installed game's " + resource.path + " cannot be read";
        if (*mine != *theirs) {
            return resource.path + " has " + std::to_string(*mine) + " texts and the installed game's has " + std::to_string(*theirs);
        }
    }
    return {};
}

} // namespace

const TextLanguage* LanguageOfArchive(const GameBuild& build, std::string_view archive) {
    if (archive.size() < 4 || !SameName(archive.substr(archive.size() - 4), ".CPK")) return nullptr; // the updates have a .plt too
    const auto named = std::find_if(build.extra_files.begin(), build.extra_files.end(), [&](const char* file) { return SameName(file, archive); });
    if (!SameName(archive, build.regional_archive) && named == build.extra_files.end()) return nullptr;
    for (const TextLanguage& language : build.text_languages) {
        if (SameName(LanguageSuffix(language.archive), LanguageSuffix(archive))) return &language;
    }
    return nullptr;
}

const TextLanguage* LanguageNamed(const GameBuild& build, std::string_view key) {
    const auto language = std::find_if(build.text_languages.begin(), build.text_languages.end(), [&](const TextLanguage& l) { return l.key == key; });
    return language == build.text_languages.end() ? nullptr : &*language;
}

std::vector<std::string> LanguageArchiveNames(const GameBuild& build, const TextLanguage& language) {
    std::vector<std::string> names{build.regional_archive};
    for (const std::string_view file : build.extra_files) {
        if (!file.ends_with(".CPK")) continue;
        const TextLanguage* held = LanguageOfArchive(build, file);
        // The main archive's language is under every other one.
        if (!held || held == &language || SameName(LanguageSuffix(file), LanguageSuffix(build.regional_archive))) names.emplace_back(file);
    }
    return names;
}

bool LanguageArchives::Open(const fs::path& app0, const GameBuild& build, const TextLanguage& language, std::string* error) {
    archives_.clear();
    for (const std::string& name : LanguageArchiveNames(build, language)) {
        LanguageArchive& archive = archives_.emplace_back();
        std::string why;
        archive.name = name;
        archive.file = app0 / name;
        if (!archive.installed.Open(archive.file, &why) || !archive.original.OpenOriginal(archive.file, &why)) {
            if (error) *error = name + " cannot be read (" + why + ")";
            archives_.clear();
            return false;
        }
        archive.patched = PatchedEntries(archive.file);
    }
    return true;
}

LanguageArchives::Entry LanguageArchives::Find(std::string_view path) const {
    for (auto archive = archives_.rbegin(); archive != archives_.rend(); ++archive) {
        if (const CpkEntry* entry = archive->original.Find(path)) return {&*archive, entry};
    }
    return {};
}

std::string LanguageArchives::Fingerprint() const {
    crypto::Sha256Stream hash;
    bool ok = true;
    for (const LanguageArchive& archive : archives_) {
        const std::vector<uint8_t> toc = archive.original.StoredToc();
        const std::string head = archive.name + " " + std::to_string(archive.original.length()) + " " + std::to_string(toc.size()) + "\n";
        ok = ok && hash.Update(head.data(), head.size()) && hash.Update(toc.data(), toc.size());
    }
    uint8_t digest[32];
    if (!ok || !hash.Finish(digest)) return {};
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text;
    for (const uint8_t b : digest) {
        text += kDigits[b >> 4];
        text += kDigits[b & 15];
    }
    return text;
}

std::string FitProblem(const InstalledMod& mod, const GameBuild& build, const LanguageArchives& game) {
    if (!mod.manifest.Supports(build)) return std::string("it is not for ") + build.label;
    const std::vector<const ModResource*> resources = mod.manifest.ResourcesFor(build);
    if (resources.empty()) return std::string("it has nothing for ") + build.label;
    if (std::any_of(mod.manifest.glyphs.begin(), mod.manifest.glyphs.end(),
                    [&](const GlyphRecord& glyph) { return !GlyphPageAddress(build, glyph.font, mod.manifest.replaces_language); })) {
        return std::string("it changes letters of a font that is not in ") + build.label;
    }
    for (const ModResource* resource : resources) {
        if (std::string problem = EntryProblem(mod, *resource, game); !problem.empty()) return problem;
    }
    return {};
}

std::string TextProblem(const InstalledMod& mod, const GameBuild& build, const LanguageArchives& game) {
    for (const ModResource* resource : mod.manifest.ResourcesFor(build)) {
        const LanguageArchives::Entry own = resource->path.ends_with(".fms") ? game.Find(resource->path) : LanguageArchives::Entry();
        if (!own) continue;
        std::vector<uint8_t> bytes;
        installfs::FsError error;
        if (!installfs::ReadWholeFile(mod.FileOf(*resource), resource->size, bytes, error)) return resource->path + " cannot be read";
        const auto mine = ParseTextTable(bytes), theirs = ParseTextTable(own.archive->original.Read(*own.entry));
        if (!mine || !theirs || mine->size() != theirs->size()) return resource->path + " is not a table like the installed game's";
        if (const std::optional<size_t> record = FirstFormatMismatch(*theirs, *mine)) {
            return "text " + std::to_string(*record) + " of " + resource->path + " does not have the values the game fills in";
        }
    }
    return {};
}

std::string SourceProblem(const InstalledMod& mod, const GameBuild& build, const LanguageArchives& game, const ModProgress& progress) {
    const std::string key = BuildKey(build);
    const std::vector<const ModResource*> resources = mod.manifest.ResourcesFor(build);
    uint64_t total = 0, done = 0;
    for (const ModResource* resource : resources) total += resource->size;
    for (const ModResource* resource : resources) {
        if (progress && !progress(done, total)) return "cancelled";
        done += resource->size;
        const auto source = std::find_if(resource->sources.begin(), resource->sources.end(), [&](const auto& s) { return s.first == key; });
        if (source == resource->sources.end()) continue;
        const LanguageArchives::Entry own = game.Find(resource->path);
        const std::vector<uint8_t> bytes = own ? own.archive->original.Read(*own.entry) : std::vector<uint8_t>();
        if (bytes.empty()) return "the installed game's " + resource->path + " cannot be read";
        if (Sha256Hex(std::span<const uint8_t>(bytes)) != source->second) {
            return "the installed game's " + resource->path + " is not the file the mod was made for";
        }
    }
    return TextProblem(mod, build, game);
}

bool ComposeOverlay(std::span<const InstalledMod* const> mods, const GameBuild& build, const LanguageArchives& game, ModOverlay& out,
                    std::string* error, MadeFiles made) {
    struct Replacement {
        std::string path;
        uint32_t size;
        std::string holder;               // the mod's name
        fs::path file;                    // of a mod
        const std::vector<uint8_t>* data; // made in memory
        const GeneratedFile* generated = nullptr;
    };
    const std::optional<BlockPatch> build_patch = ParseBlockPatch(XboxPromptsPatch(build));
    const std::optional<BlockPatch> translated_patch = ParseBlockPatch(TranslatedPromptsPatch());
    std::vector<Replacement> replacements;
    std::set<std::string> taken(made.left_out.begin(), made.left_out.end());
    for (const MemoryEntry& entry : made.entries) taken.insert(entry.path);
    for (const InstalledMod* mod : mods) {
        for (const ModResource* resource : mod->manifest.ResourcesFor(build)) {
            if (taken.contains(resource->path)) continue;
            replacements.push_back({resource->path, resource->size, mod->manifest.name, mod->FileOf(*resource), nullptr});
        }
        std::copy_if(mod->manifest.glyphs.begin(), mod->manifest.glyphs.end(), std::back_inserter(out.glyphs), [&](const GlyphRecord& glyph) {
            return std::find(made.left_out.begin(), made.left_out.end(), GlyphFonts()[glyph.font].texture) == made.left_out.end();
        });
    }
    for (MemoryEntry& entry : made.entries) {
        if (entry.generated) {
            replacements.push_back({entry.path, uint32_t(entry.generated->size()), "the translation", {}, nullptr, entry.generated.get()});
            out.generated.push_back(std::move(entry.generated));
            continue;
        }
        out.memory.push_back(std::move(entry.data));
        replacements.push_back({entry.path, uint32_t(out.memory.back().size()), "the translation", {}, &out.memory.back()});
    }
    for (const LanguageArchive& archive : game.archives()) {
        std::vector<Replacement> here;
        std::vector<EntryReplacement> entries;
        for (const Replacement& replacement : replacements) {
            if (!archive.installed.Find(replacement.path)) continue;
            here.push_back(replacement);
            entries.push_back({replacement.path, replacement.size});
        }
        if (entries.empty()) continue;
        const std::optional<ArchivePlacement> placement = PlaceEntries(archive.installed, entries, error);
        if (!placement) return false;
        ArchiveReplacement& result = out.archives.emplace_back();
        result.archive = archive.name;
        result.length = placement->length;
        for (size_t i = 0; i < here.size(); ++i) {
            const std::string& path = here[i].path;
            OverlayPiece piece{placement->offsets[i], entries[i].size, here[i].data, here[i].file, path, here[i].generated};
            const bool has_icons = std::any_of(archive.patched.begin(), archive.patched.end(), [&](const std::string& name) { return SameName(name, path); });
            if (has_icons && !piece.generated && build_patch && translated_patch) {
                std::vector<uint8_t> texture = piece.data ? *piece.data : ReadStart(piece.file, size_t(piece.size));
                if (texture.size() != piece.size) {
                    if (error) *error = path + " of " + here[i].holder + " cannot be read";
                    return false;
                }
                const PaintResult painted = PaintPrompts(archive.name, path, *build_patch, *translated_patch, [&] {
                    const CpkEntry* own = archive.original.Find(path);
                    return own ? archive.original.Read(*own) : std::vector<uint8_t>();
                }, texture);
                if (painted == PaintResult::kPainted) {
                    ++out.painted;
                    piece.data = &out.memory.emplace_back(std::move(texture));
                } else {
                    out.notes.push_back(path + " in " + archive.name + " keeps the controller icons of " + here[i].holder +
                                        ": the Xbox icons do not fit its picture");
                }
            }
            result.pieces.push_back(std::move(piece));
        }
        for (const auto& [offset, bytes] : placement->tables) {
            out.memory.push_back(bytes);
            result.pieces.push_back({offset, bytes.size(), &out.memory.back(), {}, {}, nullptr});
        }
    }
    return true;
}

} // namespace tsr::mods
