// The installed game a mod is used with: the archives of one of its languages, whether a mod's files fit them, and what
// the running game reads instead. The archives themselves are only read.
#pragma once

#include <deque>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cpk_patch.h"
#include "mods/generated_file.h"
#include "mods/mod_store.h"

namespace tsr::mods {

struct LanguageArchive {
    std::string name; // ROBO_US.CPK
    std::filesystem::path file;
    CpkArchive installed;             // as it is on disk, with the controller icons in it
    CpkArchive original;              // without them
    std::vector<std::string> patched; // the entries the controller icons rewrote
};

// Names of the archives a build reads in a language, in the order they are laid over each other.
std::vector<std::string> LanguageArchiveNames(const GameBuild& build, const TextLanguage& language);
// The language a build's archive holds, nullptr when it is not one of the build's archives.
const TextLanguage* LanguageOfArchive(const GameBuild& build, std::string_view archive);
// The build's language of a key, nullptr when it has none.
const TextLanguage* LanguageNamed(const GameBuild& build, std::string_view key);

class LanguageArchives {
public:
    bool Open(const std::filesystem::path& app0, const GameBuild& build, const TextLanguage& language, std::string* error);

    struct Entry {
        const LanguageArchive* archive = nullptr;
        const CpkEntry* entry = nullptr; // of `archive->original`
        explicit operator bool() const { return entry != nullptr; }
    };
    // The game's own entry of the last archive that holds the path.
    Entry Find(std::string_view path) const;
    const std::vector<LanguageArchive>& archives() const { return archives_; }
    // Changes when any of the game's own archives does; switching the controller icons does not change it.
    std::string Fingerprint() const;

private:
    std::vector<LanguageArchive> archives_;
};

// Why the mod's files cannot take the place of the game's, empty when they can: every entry exists, textures have the
// same size, text tables the same number of records. Reads only a few bytes of each file.
std::string FitProblem(const InstalledMod& mod, const GameBuild& build, const LanguageArchives& game);
// Why a text of the mod's tables would not take what the game fills in, empty when every one does. Reads the tables.
std::string TextProblem(const InstalledMod& mod, const GameBuild& build, const LanguageArchives& game);
// Why the mod was made for other game files, empty when they are the ones its manifest names, or its TextProblem. Reads every one of them.
std::string SourceProblem(const InstalledMod& mod, const GameBuild& build, const LanguageArchives& game,
                          const ModProgress& progress = {});

// A range of an archive and where its bytes come from: memory, a file made when it is read, or a file of a mod.
struct OverlayPiece {
    uint64_t offset = 0, size = 0;
    const std::vector<uint8_t>* data = nullptr;
    std::filesystem::path file;
    std::string path; // the entry it holds, empty for the archive's own tables
    const GeneratedFile* generated = nullptr;
};
struct ArchiveReplacement {
    std::string archive;
    uint64_t length = 0;
    std::vector<OverlayPiece> pieces;
};
struct ModOverlay {
    std::vector<ArchiveReplacement> archives;
    std::vector<GlyphRecord> glyphs;
    std::vector<std::string> notes; // for the log and the player
    size_t painted = 0;             // textures of the mods the Xbox icons were painted on
    std::deque<std::vector<uint8_t>> memory;
    std::vector<std::shared_ptr<const GeneratedFile>> generated;
};

// A file made in memory, or when it is read, that takes an entry's place as a mod's file does, and the place of a mod's file.
// One made when it is read already has the controller icons it is to have.
struct MemoryEntry {
    std::string path;
    std::vector<uint8_t> data;
    std::shared_ptr<const GeneratedFile> generated;
};

struct MadeFiles {
    std::vector<MemoryEntry> entries;
    std::vector<std::string> left_out; // the fonts the game keeps: the mods' files and letter records for them are not used
};

// What the game reads with these mods, and the files made in memory, in use. Where the Xbox icons are installed they are
// painted on the replaced textures too; a texture whose own art is where an icon goes keeps its art, with a note. False
// when a file cannot be read.
bool ComposeOverlay(std::span<const InstalledMod* const> mods, const GameBuild& build, const LanguageArchives& game,
                    ModOverlay& out, std::string* error, MadeFiles made = {});

} // namespace tsr::mods
