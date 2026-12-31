// A made-up game with texts and fonts, a made-up Portuguese (Brazil) corpus and the start of the game with both, read back
// through the guest file layer. Nothing here comes from the game or from a real translation.
#pragma once

#include "mod_lab.h"

#include <cstdio>
#include <fcntl.h>
#include <zlib.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include "localization/game_translation.h"
#include "localization/latin_letters.h"
#include "localization/picture_pack.h"
#include "localization/text_corpus.h"
#include "localization/text_rules.h"
#include "localization/translation_log.h"
#include "localization/translation_session.h"
#include "localization/ui_text.h"
#include "tsr_mods.h"
#include "tsr_ptbr.h"

extern "C" {
void runtime_file_configure(const char* app0, const char* user);
void runtime_file_set_read_observer(void (*observe)(const char* guest, uint64_t offset, uint64_t size));
int64_t runtime_file_open(const char* path, int flags, int mode);
int64_t runtime_file_close(int fd);
int64_t runtime_file_read(int fd, void* buffer, uint64_t size);
int64_t runtime_file_pread(int fd, void* buffer, uint64_t size, int64_t offset);
int64_t runtime_file_lseek(int fd, int64_t offset, int whence);
}

namespace ptbr {

using namespace lab;
using namespace tsr::localization;

// ------------------------------------------------------------------- a font ---

constexpr int kAtlasWidth = 2048, kAtlasHeight = 640, kCellWide = 46, kCellHigh = 56, kCellsAcross = 44, kFirstFreeRow = 7;
constexpr size_t kAtlasPixels = 0x190; // where the picture starts in the made-up texture file
constexpr uint64_t kPunctuationPage = 0x2000;

struct Picture {
    std::vector<uint8_t> values = std::vector<uint8_t>(size_t(kAtlasWidth) * kAtlasHeight);
    uint8_t& At(int cell, int x, int y) { return values[Place(cell, x, y)]; }
    uint8_t At(int cell, int x, int y) const { return values[Place(cell, x, y)]; }
    void Fill(int cell, int left, int right, int top, int bottom) {
        for (int y = top; y < bottom; ++y) {
            for (int x = left; x < right; ++x) At(cell, x, y) = 255;
        }
    }
    std::vector<uint8_t> Cell(int cell) const {
        std::vector<uint8_t> held;
        for (int y = 0; y < kCellHigh; ++y) {
            for (int x = 0; x < kCellWide; ++x) held.push_back(At(cell, x, y));
        }
        return held;
    }

private:
    static size_t Place(int cell, int x, int y) {
        const size_t across = size_t(cell % kCellsAcross * kCellWide + x), down = size_t(cell / kCellsAcross * kCellHigh + y);
        if (across >= size_t(kAtlasWidth) || down >= size_t(kAtlasHeight)) throw std::runtime_error("a cell outside of the made-up atlas");
        return down * kAtlasWidth + across;
    }
};

// Where a 4x4 block is stored: rows of 8x8 blocks, each in bit order.
inline size_t StoredAt(int bx, int by) {
    size_t inside = 0;
    for (int bit = 0; bit < 3; ++bit) inside |= size_t(bx >> bit & 1) << (2 * bit) | size_t(by >> bit & 1) << (2 * bit + 1);
    return kAtlasPixels + (size_t(by / 8) * (kAtlasWidth / 32) + size_t(bx / 8)) * 512 + inside * 8;
}

inline std::string AtlasFile(const Picture& picture) {
    std::string out(kAtlasPixels, '\0');
    const auto put = [&](size_t at, uint32_t value) {
        for (int i = 0; i < 4; ++i) out[at + size_t(i)] = char(value >> (8 * i));
    };
    out.replace(0, 4, "FTEX");
    put(8, 0x50);
    put(12, 1);
    out.replace(0x20, 11, "made-up.gnf");
    out.replace(0x50, 4, "FTX0");
    put(0x54, 0x100 + kAtlasWidth * kAtlasHeight / 2);
    put(0x58, 0x40);
    out.replace(0x90, 4, "GNF ");
    put(0xA4, 38u << 20); // BC4
    put(0xA8, uint32_t(kAtlasWidth - 1) | uint32_t(kAtlasHeight - 1) << 14);
    put(0xAC, 13u << 20);
    put(0xB0, uint32_t(kAtlasWidth - 1) << 13);
    out.resize(kAtlasPixels + size_t(kAtlasWidth) * kAtlasHeight / 2);
    for (int by = 0; by < kAtlasHeight / 4; ++by) {
        for (int bx = 0; bx < kAtlasWidth / 4; ++bx) {
            uint64_t bits = 0xFF; // the two ends of the scale: 255 and 0
            for (int i = 0; i < 16; ++i) bits |= uint64_t(picture.values[size_t(by * 4 + i / 4) * kAtlasWidth + size_t(bx * 4 + i % 4)] ? 0 : 1) << (16 + 3 * i);
            const size_t at = StoredAt(bx, by);
            for (size_t i = 0; i < 8; ++i) out[at + i] = char(bits >> (8 * i));
        }
    }
    return out;
}

inline Picture PictureOf(std::span<const uint8_t> file) {
    Picture picture;
    if (file.size() != kAtlasPixels + picture.values.size() / 2) throw std::runtime_error("the atlas has another size");
    for (int by = 0; by < kAtlasHeight / 4; ++by) {
        for (int bx = 0; bx < kAtlasWidth / 4; ++bx) {
            const uint8_t* block = file.data() + StoredAt(bx, by);
            const int a = block[0], b = block[1];
            uint64_t bits = 0;
            for (int i = 0; i < 6; ++i) bits |= uint64_t(block[2 + i]) << (8 * i);
            for (int i = 0; i < 16; ++i) {
                const int k = int(bits >> (3 * i) & 7);
                const int value = k == 0 ? a : k == 1 ? b : a > b ? ((8 - k) * a + (k - 1) * b) / 7 : k == 6 ? 0 : k == 7 ? 255 : ((6 - k) * a + (k - 1) * b) / 5;
                picture.values[size_t(by * 4 + i / 4) * kAtlasWidth + size_t(bx * 4 + i % 4)] = uint8_t(value);
            }
        }
    }
    return picture;
}

struct Record {
    int cell = 0, width = 0, top = 0, height = 0;
};
inline Record RecordAt(std::span<const uint8_t> page, uint32_t code) {
    const uint8_t* r = page.data() + code * kGlyphRecordSize;
    return {r[0] | r[1] << 8, r[2], r[5], r[6]};
}
inline void PutRecord(std::string& page, uint32_t code, Record record) {
    const std::array<int, 8> bytes{record.cell & 255, record.cell >> 8, record.width, 0, 1, record.top, record.height, 0};
    for (size_t i = 0; i < 8; ++i) page[code * 8 + i] = char(bytes[i]);
}

struct Pair {
    char base = 0, mark = 0; // mark: ` ' ^ ~ " o , or 0
};
inline Pair PartsOf(uint32_t code) {
    static constexpr std::string_view kBases = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTs", kMarks = "`'^~\"o.,`'^\"`'^\".~`'^~\"..`'^\"'..";
    if (code < 0xC0) return {code < 0x80 ? char(code) : '?', 0};
    if (code == 0xFF) return {'y', '"'};
    const size_t at = (code - 0xC0) % 32;
    const char mark = kMarks[at] == '.' ? '\0' : kMarks[at];
    return {code >= 0xE0 ? char(std::tolower(kBases[at])) : kBases[at], mark};
}

struct MadeFont {
    std::string texture, page;
    int letters = 0; // cells in use
};
// Draws every Latin-1 letter except these, down to the row `bottom`, and up to `cells` more made-up ones to fill the atlas.
inline MadeFont FontWithout(const std::set<uint32_t>& absent, int more_cells = 0, int bottom = 40) {
    Picture picture;
    MadeFont font;
    font.page.assign(kGlyphPageSize, '\0');
    int cell = 1;
    for (uint32_t code = 0x21; code <= 0xFF; ++code) {
        if ((code >= 0x7F && code <= 0xA0) || absent.contains(code)) continue;
        const auto [base, mark] = PartsOf(code);
        const bool tall = std::isupper(static_cast<unsigned char>(base)) != 0;
        const int top = tall ? 12 : 20, above = tall ? 4 : 14;
        int first = top, last = bottom;
        picture.Fill(cell, 8 + base % 3, 26 - base % 4, top, bottom);
        if (mark == ',') {
            picture.Fill(cell, 15, 19, 42, 46);
            last = 46;
        } else if (mark) {
            const int left = mark == '`' ? 13 : mark == '\'' ? 17 : mark == '^' ? 14 : 12;
            picture.Fill(cell, left, left + (mark == '~' || mark == '"' ? 10 : mark == '^' ? 6 : 4), above, above + 3);
            first = above;
        }
        PutRecord(font.page, code, {cell++, 20, first, last - first});
    }
    for (int i = 0; i < more_cells; ++i) picture.Fill(kFirstFreeRow * kCellsAcross + i, 10, 20, 20, 40);
    font.letters = cell;
    font.texture = AtlasFile(picture);
    PutRecord(font.page, ' ', {0, 10, 0, 0});
    return font;
}

// ã õ Ã Ê Ô Õ as in the western fonts, and ç Ç º ª.
inline const std::set<uint32_t> kWesternAbsent = {0xE3, 0xF5, 0xC3, 0xCA, 0xD4, 0xD5, 0xE7, 0xC7, 0xBA, 0xAA};
inline constexpr char kBrazilian[] = "áàâãéêëíóôõúüçÁÀÂÃÉÊÍÓÔÕÚÜÇºª";
inline std::set<uint32_t> LettersOf(std::string_view text) {
    const auto codes = CodePoints(text);
    if (!codes) throw std::runtime_error("the test's text is not UTF-8");
    return {codes->begin(), codes->end()};
}

// The three fonts of a made-up game, in its memory and archives. The third one has every letter and a picture of no known kind.
struct Fonts {
    explicit Fonts(const std::set<uint32_t>& absent = kWesternAbsent, int more_cells = 0, int bottom = 40) : made(FontWithout(absent, more_cells, bottom)), whole(FontWithout({})) {
        std::string punctuation(kGlyphPageSize, '\0');
        for (const uint32_t code : {0x13u, 0x14u, 0x18u, 0x19u, 0x1Cu, 0x1Du, 0x26u}) PutRecord(punctuation, code, {200, 12, 20, 20});
        image.assign(0x100 + 3 * kStride, 0x5A);
        for (size_t i = 0; i < 3; ++i) {
            const MadeFont& font = i < 2 ? made : whole;
            const uint64_t at = 0x100 + i * kStride;
            std::copy(font.page.begin(), font.page.end(), image.begin() + std::ptrdiff_t(at));
            std::copy(punctuation.begin(), punctuation.end(), image.begin() + std::ptrdiff_t(at + kPunctuationPage));
            places.push_back({kTextures[i], at, Sha256(font.page), {kCellHigh, kFirstFreeRow, i < 2 ? kPunctuationPage : 0}});
        }
    }
    static constexpr const char* kTextures[] = {"other/font.ftx", "other/fontbt.ftx", "other/fontdigi.ftx"};
    static constexpr size_t kStride = 0x7800;

    std::span<const uint8_t> Page(size_t font, std::span<const uint8_t> from) const { return from.subspan(size_t(places[font].address), kGlyphPageSize); }

    MadeFont made, whole;
    std::vector<uint8_t> image;
    std::vector<FontPlace> places;
};

// ----------------------------------------------------------------- a corpus ---

inline std::string Json(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) out += c == '\n' ? "\\n" : c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
    return out + "\"";
}

// The id the tools give a text, made here from the rule and not with the port's code.
inline std::string IdOf(std::string_view table, std::string_view text, int which = 0) {
    table.remove_prefix(table.rfind('/') + 1);
    return std::string(table.substr(0, table.rfind('.'))) + "-" + Sha256(text).substr(0, 10) + "-" + std::to_string(which);
}

class Corpus {
public:
    struct Entry {
        std::string text, state = "translated";
        std::map<std::string, std::string> builds = {};
        std::string kept = {}; // why it stays, in owners.json
        int batch = 0;
    };
    std::map<std::string, std::map<std::string, Entry>> texts;
    std::map<std::string, std::map<std::string, std::map<std::string, std::string>>> sources; // language, table, id, English id
    std::map<std::string, std::map<std::string, std::map<std::string, Entry>>> own;           // language, table, id: English lacks these
    std::map<std::string, std::vector<std::string>> unlinked;                                 // language: ids nobody could link
    bool released = true;
    std::vector<std::pair<std::string, std::string>> more; // files as they are

    Entry& Add(const std::string& table, const std::string& source, const std::string& text, int which = 0) {
        return texts[table][IdOf(table, source, which)] = {text, "translated", {}};
    }

    std::vector<std::pair<std::string, std::string>> Files() const {
        std::vector<std::pair<std::string, std::string>> files = {
            {"language.json", std::string("{\"format\": 1, \"language\": \"pt-BR\", \"released\": ") + (released ? "true" : "false") + ", \"letters\": " + Json(kBrazilian) + "}"}};
        for (const auto& [table, entries] : texts) files.emplace_back(table.substr(table.rfind('/') + 1) + ".json", "{\"format\": 1, \"table\": " + Json(table) + ", \"entries\": " + Entries(entries) + "}");
        for (const auto& [language, tables] : sources) {
            std::string body;
            for (const auto& [table, links] : tables) body += (body.empty() ? "" : ", ") + Json(table) + ": " + Object(links);
            std::string rest;
            if (const auto held = own.find(language); held != own.end()) {
                for (const auto& [table, entries] : held->second) rest += (rest.empty() ? "" : ", ") + Json(table) + ": " + Entries(entries);
                rest = ", \"own\": {" + rest + "}";
            }
            if (const auto held = unlinked.find(language); held != unlinked.end()) {
                std::string ids;
                for (const std::string& id : held->second) ids += (ids.empty() ? "" : ", ") + Json(id);
                rest += ", \"unlinked\": [" + ids + "]";
            }
            files.emplace_back("sources-" + language + ".json", "{\"format\": 1, \"language\": " + Json(language) + ", \"tables\": {" + body + "}" + rest + "}");
        }
        if (const std::string owners = Owners(); !owners.empty()) files.emplace_back("owners.json", owners);
        files.insert(files.end(), more.begin(), more.end());
        return files;
    }
    TextCorpus Load() const {
        const auto files = Files();
        std::vector<EmbeddedFile> embedded;
        for (const auto& [name, contents] : files) embedded.push_back({name.c_str(), reinterpret_cast<const uint8_t*>(contents.data()), contents.size()});
        return LoadTextCorpus(embedded);
    }

private:
    std::string Owners() const {
        std::string tables;
        std::map<std::string, std::string> kept;
        for (const auto& [table, entries] : texts) {
            std::string digits;
            for (const auto& [id, entry] : entries) {
                digits += char('0' + entry.batch);
                if (!entry.kept.empty()) kept[id] = entry.kept;
            }
            if (digits.find_first_not_of('0') != std::string::npos) tables += (tables.empty() ? "" : ", ") + Json(table) + ": " + Json(digits);
        }
        return tables.empty() && kept.empty() ? std::string() : "{\"format\": 1, \"tables\": {" + tables + "}, \"kept\": " + Object(kept) + "}";
    }
    static std::string Entries(const std::map<std::string, Entry>& entries) {
        std::string body;
        for (const auto& [id, entry] : entries) {
            body += (body.empty() ? "" : ", ") + Json(id) + ": {\"text\": " + Json(entry.text) + ", \"state\": " + Json(entry.state);
            if (!entry.builds.empty()) body += ", \"builds\": " + Object(entry.builds);
            if (entry.batch) body += ", \"batch\": " + std::to_string(entry.batch);
            body += "}";
        }
        return "{" + body + "}";
    }
    static std::string Object(const std::map<std::string, std::string>& values) {
        std::string body;
        for (const auto& [name, value] : values) body += (body.empty() ? "" : ", ") + Json(name) + ": " + Json(value);
        return "{" + body + "}";
    }
};

inline std::string LowerCase(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

// One redrawn version of a picture.
struct Redrawn {
    std::string before, after;
    PictureIcons icons = PictureIcons::kOwn;
};

// Any bytes as the packs of tools/localization/picture_pack.py hold them.
inline std::string Packed(const std::string& plain) {
    std::string out = "TSRPIC01";
    AppendLe(out, uint32_t(plain.size()));
    AppendLe(out, Crc32(Bytes(plain)));
    std::string packed(compressBound(uLong(plain.size())), '\0');
    uLongf size = uLongf(packed.size());
    if (compress(reinterpret_cast<Bytef*>(packed.data()), &size, reinterpret_cast<const Bytef*>(plain.data()), uLong(plain.size())) != Z_OK) throw std::runtime_error("the pack cannot be made");
    return out + packed.substr(0, size);
}

inline std::string PlainPictures(const std::string& path, const std::vector<Redrawn>& versions) {
    const auto number = [](std::string& out, uint64_t value) {
        for (; value > 127; value >>= 7) out += char((value & 127) | 128);
        out += char(value);
    };
    std::string pool, targets;
    uint32_t blocks = 0;
    for (const Redrawn& version : versions) {
        std::string runs;
        uint32_t count = 0;
        size_t end = 0;
        for (size_t at = 0; at + 16 <= version.before.size(); at += 16) {
            if (version.before.compare(at, 16, version.after, at, 16) == 0) continue;
            number(runs, at - end);
            number(runs, 1);
            number(runs, count ? 0 : uint64_t(blocks) * 2);
            pool += version.after.substr(at, 16);
            end = at + 16;
            ++blocks;
            ++count;
        }
        targets += char(version.icons);
        for (const uint32_t value : {uint32_t(version.before.size()), Crc32(Bytes(version.before)), Crc32(Bytes(version.after)), count, uint32_t(runs.size())}) AppendLe(targets, value);
        targets += runs;
    }
    std::string out;
    AppendLe(out, uint16_t(path.size()));
    out += path;
    AppendLe(out, blocks);
    AppendLe(out, uint16_t(versions.size()));
    return out + pool + targets;
}

inline std::string PicturePackOf(const std::string& path, const std::vector<Redrawn>& versions) { return Packed(PlainPictures(path, versions)); }

// -------------------------------------------------- what the program prints ---

class Printed {
public:
    explicit Printed(const fs::path& file) : path_(file) {
        std::fflush(stdout);
#ifdef _WIN32
        file_ = _wfopen(file.c_str(), L"wb");
        saved_ = _dup(1);
        if (file_) _dup2(_fileno(file_), 1);
#else
        file_ = std::fopen(file.c_str(), "wb");
        saved_ = dup(1);
        if (file_) dup2(fileno(file_), 1);
#endif
        if (!file_ || saved_ < 0) throw std::runtime_error("the output cannot be kept");
    }
    ~Printed() { End(); }
    Printed(const Printed&) = delete;
    Printed& operator=(const Printed&) = delete;

    std::string End() {
        if (file_) {
            std::fflush(stdout);
#ifdef _WIN32
            _dup2(saved_, 1);
            _close(saved_);
#else
            dup2(saved_, 1);
            close(saved_);
#endif
            std::fclose(std::exchange(file_, nullptr));
        }
        return Read(path_);
    }

private:
    fs::path path_;
    FILE* file_ = nullptr;
    int saved_ = -1;
};

inline std::vector<std::string> LinesOf(const std::string& text, std::string_view start = {}) {
    std::vector<std::string> lines;
    for (size_t from = 0; from < text.size();) {
        const size_t end = std::min(text.find('\n', from), text.size());
        const std::string line = text.substr(from, end - from);
        if (line.starts_with(start)) lines.push_back(line);
        from = end + 1;
    }
    return lines;
}
// The one summary of a run. A run that kept no log has none, and what it says instead is in the exception.
inline std::string SummaryOf(const std::string& text) {
    const std::vector<std::string> summaries = LinesOf(text, "PTBR SUMMARY");
    if (summaries.size() == 1) return summaries[0];
    std::string said;
    for (const std::string& line : LinesOf(text, "PTBR")) said += "\n  " + line;
    throw std::runtime_error(std::to_string(summaries.size()) + " summaries in the log" + (said.empty() ? ", which has nothing of the translation" : ", which says:" + said));
}
// The value of a name=value pair, without its quotes.
inline std::string FieldOf(const std::string& line, const std::string& name) {
    const size_t at = line.find(" " + name + "=");
    if (at == std::string::npos) return "absent";
    const size_t from = at + name.size() + 2;
    return line[from] == '"' ? line.substr(from + 1, line.find('"', from + 1) - from - 1) : line.substr(from, line.find(' ', from) - from);
}

// ------------------------------------------------------------ a running game ---

inline std::string NativeKey(const GameBuild& build) {
    const std::string_view title = build.title_id;
    return title == "CUSA10602" ? "japanese" : title == "CUSA18093" ? "tchinese" : "english";
}

// Counts what is laid over the game's files on its way to the file layer.
struct Laid {
    std::string guest;
    uint64_t length = 0;
    std::vector<std::pair<const void*, std::string>> borrowed; // the bytes as they were
};
inline std::vector<Laid> laid;
inline int fail_overlay_after = -1;
inline void (*on_laid)() = nullptr;
inline int LayOnGame(const char* guest, uint64_t length, const RuntimeFilePatch* patches, size_t count) {
    if (fail_overlay_after >= 0 && int(laid.size()) >= fail_overlay_after) return -1;
    if (const int refused = runtime_file_overlay(guest, length, patches, count)) return refused;
    Laid& one = laid.emplace_back(Laid{guest, length, {}});
    for (size_t i = 0; i < count; ++i) {
        if (patches[i].data) one.borrowed.emplace_back(patches[i].data, std::string(static_cast<const char*>(patches[i].data), size_t(patches[i].size)));
    }
    if (on_laid) on_laid();
    return 0;
}
inline void ClearGame() {
    runtime_file_clear_overlays();
    laid.clear();
}

class Game {
public:
    explicit Game(std::string_view key = "CUSA19620-1.00", Fonts with = Fonts(), const Files& changed = {}, const std::vector<ArchiveEntry>& more = {})
        : build(Build(key)), fonts(std::move(with)), native(NativeKey(build)), image(fonts.image) {
        Files files = TextGame(build);
        const std::string name = native == "english" ? "English" : native == "japanese" ? "Japanese" : "Chinese";
        std::vector<ArchiveEntry> entries = TextEntries(name);
        std::erase_if(entries, [](const ArchiveEntry& entry) { return entry.path == "Other/Font.ftx"; });
        entries.insert(entries.end(), {{"Other/Font.ftx", fonts.made.texture}, {"Other/FontBt.ftx", fonts.made.texture}, {"Other/FontDigi.ftx", Texture("digits")},
                                       {"GUI/Title.ftx", Texture("title")}, {"GUI/Title.mbs", "sprites of the title" + std::string(200, 's')},
                                       {"RoundScript/s01.rsc", "script " + std::string(60, 'c')}});
        entries.insert(entries.end(), more.begin(), more.end());
        files[LanguageArchiveNames(RealBuild(build), *LanguageNamed(RealBuild(build), native)).front()] = Archive(entries);
        files = lab::Overlay(files, changed);
        const InstallResult installed = port.Install(port.Source("game", files));
        if (!installed.ok()) throw std::runtime_error("the made-up game was not installed: " + installed.detail);
        const GameBuild& real = RealBuild(build);
        Write(port.Paths(build).image_dir / "image.json", std::string("{\"title_id\": \"") + real.title_id + "\", \"app_ver\": \"" + FinishedLayer(real).app_ver +
                                                              "\", \"eboot_sha256\": \"" + real.eboot_sha256 + "\"}");
        mods = port.folder() / "user" / kModsFolder;
        fs::create_directories(mods);
        kept_ = Take(port.Paths(build).app0);
    }
    ~Game() { Stop(); }
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    fs::path settings_file() const { return port.folder() / "user" / "tsr.ini"; }

    // The game's start up to its first read. The result is the PS4 language it is told.
    int Start(const Corpus& corpus, const std::vector<std::pair<std::string, std::string>>& settings = {{kTextLanguageKey, "portuguese_brazil"}},
              const std::string& pictures = {}) {
        Stop();
        corpus_ = corpus.Load();
        pictures_ = pictures;
        visuals_ = {{"made-up.pic", reinterpret_cast<const uint8_t*>(pictures_.data()), pictures_.size()}};
        UseCorpusForTests(&corpus_, std::span(visuals_).first(pictures_.empty() ? 0 : 1));
        return Begin(settings);
    }
    // The same with the translation in the program.
    int StartAsBuilt(const std::vector<std::pair<std::string, std::string>>& settings) {
        Stop();
        return Begin(settings);
    }
    // The session's last lines.
    std::string Report() {
        Printed printed(port.temp() / "report.log");
        tsr_ptbr_report();
        return printed.End();
    }
    // What the game reads while `use` runs, as its log tells.
    template <typename Use> std::string LogOf(Use&& use) {
        Printed printed(port.temp() / "reads.log");
        use();
        return printed.End();
    }
    void Stop() {
        runtime_file_set_read_observer(nullptr);
        runtime_file_clear_overlays();
        EndSessionLog();
        UseCorpusForTests(nullptr);
        UseFontPlacesForTests(nullptr);
        observer_ = nullptr;
    }
    bool observed() const { return observer_ != nullptr; }

    // A whole archive as the running game reads it.
    static std::string Guest(const std::string& archive) {
        const int fd = int(runtime_file_open(("/app0/" + archive).c_str(), 0, 0));
        if (fd < 0) throw std::runtime_error(archive + " cannot be opened");
        std::string bytes(size_t(runtime_file_lseek(fd, 0, SEEK_END)), '\0');
        const int64_t got = runtime_file_pread(fd, bytes.data(), bytes.size(), 0);
        runtime_file_close(fd);
        if (got != int64_t(bytes.size())) throw std::runtime_error(archive + " cannot be read whole");
        return bytes;
    }
    // Whether every archive has the length it has on the disk; none of what is laid over them is read.
    bool ArchivesAsOnDisk() const {
        return std::ranges::all_of(LanguageArchiveNames(RealBuild(build), *LanguageNamed(RealBuild(build), native)), [&](const std::string& name) {
            const int fd = int(runtime_file_open(("/app0/" + name).c_str(), 0, 0));
            const int64_t length = runtime_file_lseek(fd, 0, SEEK_END);
            runtime_file_close(fd);
            return length >= 0 && uint64_t(length) == fs::file_size(port.Paths(build).app0 / name);
        });
    }
    // An entry of the last archive that has it, as the running game reads it.
    std::string Entry(std::string_view path) const {
        std::string found = "missing";
        for (const std::string& name : LanguageArchiveNames(RealBuild(build), *LanguageNamed(RealBuild(build), native))) {
            const std::string bytes = Guest(name);
            std::istringstream in(bytes);
            CpkArchive archive;
            if (!archive.OpenStream(in)) throw std::runtime_error(name + " is no archive any more");
            const CpkEntry* entry = archive.Find(path);
            if (!entry) continue;
            if (entry->offset + entry->size > bytes.size()) return "outside of the archive";
            const std::vector<uint8_t> data = CpkArchive::Decode(*entry, Bytes(std::string_view(bytes).substr(size_t(entry->offset), entry->size)));
            found = data.empty() ? "unreadable" : Text(data);
        }
        return found;
    }
    std::vector<std::string> Texts(std::string_view table) const {
        std::string why;
        const auto records = ParseTextTable(Bytes(Entry(table)), &why);
        return records ? *records : std::vector<std::string>{"no text table: " + why};
    }
    bool FilesIntact() const { return Take(port.Paths(build).app0) == kept_; }

    Port port;
    const GameBuild& build;
    Fonts fonts;
    std::string native; // the language `Entry` and `Texts` read
    fs::path mods;
    std::vector<unsigned char> image;
    std::string log;
    int language = -1;
    int crowd = 0; // other files laid over the game's before the start

private:
    int Begin(const std::vector<std::pair<std::string, std::string>>& settings) {
        UseFontPlacesForTests(&fonts.places);
        LauncherSettings saved(settings_file());
        if (!saved.SaveNow({settings.begin(), settings.end()})) throw std::runtime_error("the settings cannot be saved");
        const GamePaths paths = port.Paths(build);
        const std::string ini = Utf8(settings_file()), app0 = Utf8(paths.app0), image_dir = Utf8(paths.image_dir), user = Utf8(port.folder() / "user");
        image = fonts.image;
        runtime_file_configure(app0.c_str(), user.c_str());
        laid.clear();
        for (int i = 0; i < crowd; ++i) runtime_file_overlay(("/app0/other-" + std::to_string(i)).c_str(), 0, nullptr, 0);
        Printed printed(port.temp() / "start.log");
        const TsrModsStart start{ini.c_str(), app0.c_str(), image_dir.c_str(), image.data(), image.size(), LayOnGame, ClearGame};
        language = tsr_mods_start(&start);
        observer_ = nullptr;
        tsr_ptbr_watch([](TsrReadObserver observe) { observer_ = observe; });
        runtime_file_set_read_observer(observer_);
        log = printed.End();
        return language;
    }

    static inline TsrReadObserver observer_ = nullptr;
    TextCorpus corpus_;
    std::string pictures_;
    std::vector<EmbeddedFile> visuals_;
    Snapshot kept_;
};

// The Asian version with other texts in each of its two languages.
struct AsianGame : Game {
    AsianGame(const std::string& traditional, const std::string& simplified) : Game("CUSA18093-1.00", Fonts(), Archives(traditional, simplified)) {}

private:
    static Files Archives(const std::string& traditional, const std::string& simplified) {
        const GameBuild& build = Build("CUSA18093-1.00");
        const auto texts = [](const std::string& language) {
            return std::vector<ArchiveEntry>{{"FMS/sysmsg.fms", Table(Messages(language)), true}, {"FMS/tips.fms", Table(Tips(language))}, {"FMS/scripttext.fms", Table(Story(language)), true}};
        };
        const std::string letters = Fonts().made.texture;
        std::vector<ArchiveEntry> main = texts(simplified);
        main.insert(main.end(), {{"Other/Font.ftx", letters}, {"Other/FontBt.ftx", letters}, {"Other/FontDigi.ftx", Texture("digits")}, {"GUI/Interface.ftx", Texture("buttons"), true}});
        return {{std::string(LanguageNamed(build, "schinese")->archive), Archive(main)}, {std::string(LanguageNamed(build, "tchinese")->archive), Archive(texts(traditional))}};
    }
};

} // namespace ptbr
