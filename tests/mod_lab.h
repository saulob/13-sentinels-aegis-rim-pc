// Made-up games with texts, textures and fonts, and mods for them, over install_fixture.h. Nothing here comes from the game
// or from a real translation.
#pragma once

#include "install_fixture.h"

#include <array>
#include <memory>

#include "cpk_patch.h"
#include "mods/mod_game.h"
#include "mods/mod_import.h"
#include "mods/mod_manifest.h"
#include "mods/mod_plan.h"
#include "mods/mod_runtime.h"
#include "mods/mod_store.h"
#include "mods/text_table.h"
#include "settings.h"

namespace lab {

using namespace fixture;
using namespace tsr;
using namespace tsr::mods;

inline bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }
inline std::error_code Error(std::errc code) { return std::make_error_code(code); }

// On a difference, both lists one item to a line.
inline bool SameItems(const std::vector<std::string>& actual, const std::vector<std::string>& expected) {
    if (actual == expected) {
        return true;
    }
    for (size_t i = 0; i < std::max(actual.size(), expected.size()); ++i) {
        const std::string want = i < expected.size() ? "\"" + expected[i] + "\"" : "nothing", have = i < actual.size() ? "\"" + actual[i] + "\"" : "nothing";
        std::printf("  item %zu: expected %s, received %s%s\n", i, want.c_str(), have.c_str(), want == have ? "" : "  <-");
    }
    return false;
}

inline std::string Told(const InstallMessage& message) { return message.title + ": " + message.text; }
// For About: what an import did.
inline std::string StateOfImport(const ImportResult& result) {
    std::string text = "status " + std::to_string(int(result.status)) + ", message \"" + Told(DescribeImport(result)) + "\"\n";
    for (const std::string& line : result.log) {
        text += line + "\n";
    }
    return text;
}

inline std::vector<uint8_t> Bytes(std::string_view text) { return {text.begin(), text.end()}; }
inline std::string Text(std::span<const uint8_t> bytes) { return {bytes.begin(), bytes.end()}; }

// --------------------------------------------------------- texts, textures ---

inline std::string Table(const std::vector<std::string>& records) { return Text(BuildTextTable(records)); }
inline std::vector<std::string> Records(std::string_view table) {
    std::string why;
    const auto records = ParseTextTable(Bytes(table), &why);
    if (!records) {
        throw std::runtime_error("not a text table: " + why);
    }
    return *records;
}

// The texture header's magic and a picture named by `art`.
inline std::string Texture(const std::string& art, size_t size = 4096) {
    std::string out = "FTEX";
    while (out.size() < size) {
        out += art + "|";
    }
    out.resize(size);
    return out;
}
inline std::string FontFile(const std::string& name) { return "OTTO made-up font " + name + std::string(300, 'f'); }

constexpr size_t kMessages100 = 878, kMessages101 = 879; // records of sysmsg.fms, which the port renumbers
constexpr char kMessages[] = "fms/sysmsg.fms", kTips[] = "fms/tips.fms", kStory[] = "fms/scripttext.fms";
constexpr char kLetters[] = "other/font.ftx", kFontFile[] = "other/made-up.otf", kButtons[] = "gui/interface.ftx", kManual[] = "manual/manual01.ftx";

inline std::vector<std::string> Messages(const std::string& language, size_t count = kMessages100) {
    std::vector<std::string> records;
    for (size_t i = 0; i < kMessages100; ++i) {
        records.push_back(language + " message " + std::to_string(i) + (i % 97 == 5 ? " %d of %05d" : ""));
    }
    if (count == kMessages101) {
        records.insert(records.begin() + 45, language + " new message"); // where the update has it
    }
    return records;
}
inline std::vector<std::string> Tips(const std::string& language) {
    return {language + " tip with @c(10)colour@/c", "", language + " tip about %s,\nin two lines", language + " @#(2) opens the map"};
}
inline std::vector<std::string> Story(const std::string& language) {
    std::vector<std::string> records(60, language + " line that is said again");
    records[7] = language + " line said once…";
    return records;
}

// ---------------------------------------------------------------- archives ---

// CRILAYLA as the game's archives hold it: the first 256 bytes stored raw, the rest written backwards.
inline std::string Compress(std::string_view data) {
    if (data.size() <= 0x100) {
        return std::string(data);
    }
    std::vector<bool> bits;
    const auto put = [&](uint32_t value, int count) {
        for (int i = count; i-- > 0;) {
            bits.push_back(value >> i & 1);
        }
    };
    for (size_t at = data.size(); at > 0x100;) {
        size_t best = 0, best_offset = 0;
        for (size_t offset = 3; offset < 0x200 && at - 1 + offset < data.size(); ++offset) {
            size_t length = 0;
            while (at - length > 0x100 && data[at - 1 - length] == data[at - 1 - length + offset]) {
                ++length;
            }
            if (length > best) {
                best = length;
                best_offset = offset;
            }
        }
        if (best < 3) {
            put(0, 1);
            put(uint8_t(data[--at]), 8);
            continue;
        }
        put(1, 1);
        put(uint32_t(best_offset - 3), 13);
        size_t left = best - 3;
        for (int level = 0;; ++level) {
            static constexpr int kLevels[] = {2, 3, 5, 8};
            const int width = level < 4 ? kLevels[level] : 8;
            const size_t most = (size_t(1) << width) - 1, part = std::min(left, most);
            put(uint32_t(part), width);
            left -= part;
            if (part < most) {
                break;
            }
        }
        at -= best;
    }
    std::string packed((bits.size() + 7) / 8, '\0');
    for (size_t i = 0; i < bits.size(); ++i) {
        if (bits[i]) {
            packed[packed.size() - 1 - i / 8] = char(uint8_t(packed[packed.size() - 1 - i / 8]) | 0x80 >> i % 8);
        }
    }
    std::string out = "CRILAYLA";
    AppendLe(out, uint32_t(data.size() - 0x100));
    AppendLe(out, uint32_t(packed.size()));
    return out + packed + std::string(data.substr(0, 0x100));
}

struct ArchiveEntry {
    std::string path; // DirName/FileName
    std::string data;
    bool compressed = false;
    uint32_t stored_of = 0; // when set, `data` is already what an archive stores of this many bytes
};

// As fixture::Cpk, with any number of entries, compressed or not.
inline std::string Archive(const std::vector<ArchiveEntry>& entries) {
    constexpr size_t kBlock = 0x800;
    const auto aligned = [](size_t size) { return (size + kBlock - 1) / kBlock * kBlock; };
    std::string data;
    std::vector<std::vector<std::variant<uint64_t, std::string>>> rows;
    for (const ArchiveEntry& entry : entries) {
        const std::string stored = entry.compressed && !entry.stored_of ? Compress(entry.data) : entry.data;
        data.resize(aligned(data.size()));
        const size_t slash = entry.path.rfind('/');
        rows.push_back({entry.path.substr(0, slash), entry.path.substr(slash + 1), uint64_t(stored.size()),
                        uint64_t(entry.stored_of ? entry.stored_of : entry.data.size()), uint64_t(data.size())});
        data += stored;
    }
    const auto toc = [&] {
        return CpkSection("TOC ", UtfTable("CpkTocInfo",
                                           {{"DirName", 'S'}, {"FileName", 'S'}, {"FileSize", '4'}, {"ExtractSize", '4'}, {"FileOffset", '8'}}, rows));
    };
    const size_t content = kBlock + aligned(toc().size()); // the numbers' width does not depend on their values
    for (auto& row : rows) {
        row[4] = std::get<uint64_t>(row[4]) + content - kBlock;
    }
    std::string out = CpkSection("CPK ", UtfTable("CpkHeader", {{"TocOffset", '8'}, {"ContentOffset", '8'}, {"Align", '4'}},
                                                  {{uint64_t(kBlock), uint64_t(content), uint64_t(kBlock)}}));
    out.resize(kBlock);
    out += toc();
    out.resize(content);
    return out + data;
}

inline std::vector<ArchiveEntry> TextEntries(const std::string& language, size_t messages = kMessages100) {
    return {{"FMS/sysmsg.fms", Table(Messages(language, messages)), true},
            {"FMS/tips.fms", Table(Tips(language))},
            {"FMS/scripttext.fms", Table(Story(language)), true},
            {"GUI/Interface.ftx", Texture("buttons"), true},
            {"Manual/Manual01.ftx", Texture("manual in " + language)},
            {"Other/Font.ftx", Texture("letters"), true},
            {"Other/made-up.otf", FontFile("game")},
            {"Script/start.bin", "code of the game"}};
}

// A complete made-up game whose archives hold texts, in English and French.
inline Files TextGame(const GameBuild& build) {
    Files files = CompleteGame(build);
    const auto put = [&](const std::string& name, const std::vector<ArchiveEntry>& entries) {
        if (files.contains(name)) {
            files[name] = Archive(entries);
        }
    };
    put("ROBO_US.CPK", TextEntries("English"));
    put("ROBO_FR.CPK", {{"FMS/sysmsg.fms", Table(Messages("French")), true}, {"FMS/tips.fms", Table(Tips("French"))}, {"FMS/scripttext.fms", Table(Story("French"))}});
    put("ROBO.CPK", TextEntries("Japanese"));
    put("ROBO_PATCH_US.CPK", {{"FMS/sysmsg.fms", Table(Messages("English", kMessages101))}, {"Manual/Manual01.ftx", Texture("newer manual")}});
    return files;
}

// The entries of a made-up translation, as a package's archive holds them.
inline std::vector<ArchiveEntry> TranslatedEntries(const std::string& language = "Synthetic") {
    return {{"FMS/sysmsg.fms", Table(Messages(language, kMessages101)), true},
            {"FMS/tips.fms", Table(Tips(language))},
            {"FMS/scripttext.fms", Table(Story("English")), true}, // the game's own
            {"Other/Font.ftx", Texture("more letters"), true},
            {"Other/made-up.otf", FontFile("translation")}};
}

// A made-up translation as an update package's files: the update with its first archive changed, and nothing else.
inline Files TranslationPackage(const std::vector<ArchiveEntry>& entries = TranslatedEntries(), std::string_view key = "CUSA19620-1.01") {
    const GameBuild& build = Build(key);
    Files files = UpdateAlone(build);
    files["sce_sys/param.sfo"] = Sfo({{"APP_VER", FinishedLayer(build).app_ver},
                                      {"CATEGORY", "gp"},
                                      {"CONTENT_ID", build.content_id},
                                      {"PUBTOOLINFO", "c_date=20250102,sdk_ver=07008001"},
                                      {"TITLE", kGameTitle},
                                      {"TITLE_ID", build.title_id},
                                      {"VERSION", FinishedLayer(build).sfo_version}});
    files[files.contains("ROBO_PATCH.CPK") ? "ROBO_PATCH.CPK" : "ROBO_PATCH_US.CPK"] = Archive(entries);
    if (files.contains("ROBO_PATCH2.CPK")) {
        files["ROBO_PATCH2.CPK"] = Archive({{"Script/start.bin", "code of the update"}});
    }
    return files;
}

// -------------------------------------------------------------------- mods ---

struct ModSource {
    ModManifest manifest;
    Files files;
};

inline ModSource EmptyMod(const std::string& id, ModType type = ModType::kResources, std::vector<std::string> builds = {"CUSA19620-1.00"}) {
    ModSource mod;
    mod.manifest.id = id;
    mod.manifest.name = "Mod " + id;
    mod.manifest.version = "1.0";
    mod.manifest.author = "Nobody";
    mod.manifest.type = type;
    mod.manifest.builds = std::move(builds);
    if (type == ModType::kTranslation) {
        mod.manifest.language = "x-made-up";
        mod.manifest.language_name = "Made-up";
        mod.manifest.replaces_language = "english";
    }
    return mod;
}

inline ModResource& AddFile(ModSource& mod, const std::string& path, const std::string& contents, const std::string& source = {}) {
    ModResource resource{path, "resources/" + path, uint32_t(contents.size()), Sha256(contents), {}, {}};
    if (!source.empty()) {
        resource.sources.emplace_back(mod.manifest.builds.front(), Sha256(source));
    }
    mod.files[resource.file] = contents;
    return mod.manifest.resources.emplace_back(std::move(resource));
}

inline ModSource MadeUpTranslation(const std::string& id = "made-up-translation", const std::string& language = "Synthetic") {
    ModSource mod = EmptyMod(id, ModType::kTranslation);
    AddFile(mod, kMessages, Table(Messages(language)), Table(Messages("English")));
    AddFile(mod, kTips, Table(Tips(language)), Table(Tips("English")));
    return mod;
}

// As the player gets it: the resources and manifest.json.
inline Files ModFiles(const ModSource& mod) { return Overlay(mod.files, {{kManifestFile, WriteManifest(mod.manifest)}}); }

inline fs::path PutMod(const fs::path& mods, const ModSource& mod) {
    WriteTree(mods / mod.manifest.id, ModFiles(mod));
    return mods / mod.manifest.id;
}

// ------------------------------------------------- an installed game and it ---

// The port's folder with a made-up European game and a mods folder.
class ModPort {
public:
    explicit ModPort(std::vector<std::string_view> keys = {"CUSA19620-1.00"}, const fs::path& name = "port") : port(name) {
        for (const std::string_view key : keys) {
            const GameBuild& build = Build(key);
            const InstallResult installed = port.Install(port.Source("game " + std::string(key), TextGame(build)));
            if (!installed.ok()) {
                throw std::runtime_error("the made-up game was not installed: " + installed.detail);
            }
        }
        fs::create_directories(port.folder() / "game");
        mods = port.folder() / "user" / kModsFolder;
        game_ = Take(port.folder() / "game");
        user_ = Player();
    }

    ImportResult Import(const fs::path& source, const ImportHooks& hooks = {}, InstallSource from = InstallSource::kFolder) const {
        return ImportMod(from, source, port.roots(), mods, hooks, All());
    }
    ImportResult ImportFiles(const fs::path& name, const Files& files, const ImportHooks& hooks = {}) const {
        return Import(port.Source(name, files), hooks);
    }
    fs::path WritePackage(const fs::path& name, const Files& files) const {
        const fs::path file = port.temp() / "player" / name;
        Write(file, FakePackage(files));
        return file;
    }
    ImportResult ImportPackage(const fs::path& name, const Files& files, const ImportHooks& hooks = {}) const {
        return Import(WritePackage(name, files), hooks, InstallSource::kPackage);
    }

    std::unique_ptr<ModSession> Session(const std::vector<std::string>& enabled, std::string_view language = "english",
                                        std::string_view key = "CUSA19620-1.00", const ModProgress& progress = {}) const {
        const GameBuild& build = Build(key);
        SessionOptions options;
        options.enabled = enabled;
        options.text_language = language;
        options.image_dir = port.Paths(build).image_dir;
        options.progress = progress;
        return OpenModSession(mods, port.Paths(build).app0, build, options);
    }

    // No game file, save, trophy or setting is another one than when the port was made.
    bool RestIntact() const { return Take(port.folder() / "game") == game_ && Player() == user_; }
    // The mods folder holds the mods and nothing that an operation left behind.
    bool Clean() const {
        for (const char* name : {".staging", ".old", ".removed", kModsLockFile}) {
            if (Exists(mods / name)) {
                std::printf("left behind: %s\n", name);
                return false;
            }
        }
        return true;
    }

    Port port;
    fs::path mods;

private:
    Files Player() const {
        Files files = ReadTree(port.folder() / "user");
        std::erase_if(files, [](const auto& file) { return file.first.starts_with("mods/"); });
        return files;
    }
    Snapshot game_;
    Files user_;
};

inline std::vector<std::string> Ids(const ModPlan& plan) {
    std::vector<std::string> ids;
    for (const InstalledMod* mod : plan.applied) {
        ids.push_back(mod->id);
    }
    return ids;
}
inline std::string ReasonFor(const ModPlan& plan, std::string_view id) {
    for (const SkippedMod& skipped : plan.skipped) {
        if (skipped.id == id) {
            return skipped.reason;
        }
    }
    return {};
}

// ------------------------------------------------------- what the game reads ---

// An archive as the running game reads it: the file on disk, zeros past its end and the pieces laid on top.
class SeenArchive final : public std::streambuf {
public:
    SeenArchive(const fs::path& file, const ArchiveReplacement* replacement)
        : file_(Long(file), std::ios::binary), on_disk_(fs::file_size(Long(file))), replacement_(replacement),
          size_(replacement ? replacement->length : on_disk_) {}

    std::string ReadAt(uint64_t offset, size_t size) {
        std::string out(size, '\0');
        if (offset < on_disk_) {
            file_.clear();
            file_.seekg(std::streamoff(offset));
            file_.read(out.data(), std::streamsize(std::min<uint64_t>(size, on_disk_ - offset)));
        }
        if (!replacement_) {
            return out;
        }
        for (const OverlayPiece& piece : replacement_->pieces) {
            const uint64_t from = std::max(offset, piece.offset), to = std::min(offset + size, piece.offset + piece.size);
            if (from >= to) {
                continue;
            }
            if (piece.data) {
                std::copy_n(piece.data->begin() + std::ptrdiff_t(from - piece.offset), to - from, out.begin() + std::ptrdiff_t(from - offset));
                continue;
            }
            if (piece.generated) {
                if (!piece.generated->Read(from - piece.offset, out.data() + (from - offset), to - from)) throw std::runtime_error("a file cannot be made");
                continue;
            }
            std::ifstream in(Long(piece.file), std::ios::binary);
            in.seekg(std::streamoff(from - piece.offset));
            if (!in.read(out.data() + (from - offset), std::streamsize(to - from))) {
                throw std::runtime_error("a mod's file is shorter than its piece");
            }
        }
        return out;
    }

    bool Open() {
        std::istream stream(this);
        return archive_.OpenStream(stream);
    }
    const CpkArchive& archive() const { return archive_; }
    uint64_t size() const { return size_; }
    std::optional<std::string> Entry(std::string_view path) {
        const CpkEntry* entry = archive_.Find(path);
        if (!entry || entry->offset + entry->size > size_) {
            return std::nullopt;
        }
        const std::vector<uint8_t> bytes = CpkArchive::Decode(*entry, Bytes(ReadAt(entry->offset, entry->size)));
        return bytes.empty() ? std::nullopt : std::optional(Text(bytes));
    }

protected:
    int_type underflow() override {
        const uint64_t next = at_ + uint64_t(egptr() - eback());
        if (next >= size_) {
            return traits_type::eof();
        }
        block_ = ReadAt(next, size_t(std::min<uint64_t>(64u << 10, size_ - next)));
        at_ = next;
        setg(block_.data(), block_.data(), block_.data() + block_.size());
        return traits_type::to_int_type(*gptr());
    }
    pos_type seekoff(off_type offset, std::ios_base::seekdir from, std::ios_base::openmode) override {
        const off_type base = from == std::ios_base::beg ? 0 : from == std::ios_base::cur ? off_type(at_) + (gptr() - eback()) : off_type(size_);
        at_ = uint64_t(base + offset);
        setg(nullptr, nullptr, nullptr);
        return pos_type(base + offset);
    }
    pos_type seekpos(pos_type position, std::ios_base::openmode which) override { return seekoff(off_type(position), std::ios_base::beg, which); }

private:
    std::ifstream file_;
    uint64_t on_disk_;
    const ArchiveReplacement* replacement_;
    uint64_t size_, at_ = 0;
    std::string block_;
    CpkArchive archive_;
};

class SeenGame {
public:
    SeenGame(const ModSession& session, const GameBuild& build) {
        if (!ComposeOverlay(session.plan.applied, build, session.game, overlay, &error)) {
            return;
        }
        for (const LanguageArchive& archive : session.game.archives()) {
            const auto replacement = std::find_if(overlay.archives.begin(), overlay.archives.end(), [&](const auto& r) { return r.archive == archive.name; });
            archives_.push_back(std::make_unique<SeenArchive>(archive.file, replacement == overlay.archives.end() ? nullptr : &*replacement));
            if (!archives_.back()->Open()) {
                error = archive.name + " cannot be read with its mods";
            }
        }
    }
    // The entry the game gets: of the last archive that has it.
    std::string Entry(std::string_view path) const {
        for (auto archive = archives_.rbegin(); archive != archives_.rend(); ++archive) {
            if ((*archive)->archive().Find(path)) {
                return (*archive)->Entry(path).value_or("unreadable");
            }
        }
        return "missing";
    }
    std::string EntryOf(size_t archive, std::string_view path) const { return archives_.at(archive)->Entry(path).value_or("missing"); }
    const SeenArchive& at(size_t archive) const { return *archives_.at(archive); }
    SeenArchive& at(size_t archive) { return *archives_.at(archive); }

    ModOverlay overlay;
    std::string error;

private:
    std::vector<std::unique_ptr<SeenArchive>> archives_;
};

} // namespace lab
