#include "localization/game_translation.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>
#include <set>
#include <unordered_set>

#include "game_files.h"
#include "localization/latin_letters.h"
#include "localization/picture_pack.h"
#include "localization/text_rules.h"
#include "mods/text_table.h"
#include "title_facts.h"

namespace tsr::localization {
namespace {

using mods::LanguageArchives;

constexpr std::string_view kSourceLanguage = "english";
// Exit Game and True Ultrawide change the title's layout and add to its picture while the game runs.
constexpr std::string_view kTitlePicture = "gui/title.ftx", kTitleLayout = "gui/title.mbs";

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

struct Font {
    FontPlace place;
    FontPages own;
    FontChoice choice;
    std::span<const uint8_t> page, punctuation; // `page` has the letter records of the mods
};

// A dash that the Japanese and Asian fonts lack is drawn as one they have: U+2013 as the hyphen, U+2014 as U+2015.
struct LentDash {
    uint32_t code, from;
};
constexpr LentDash kLentDashes[] = {{0x2013, '-'}, {0x2014, 0x2015}};

struct DrawnAs {
    std::span<const uint8_t> page; // empty: the font has nothing for it
    uint32_t code = 0;
};
DrawnAs DrawnFrom(const Font& font, uint32_t code) {
    if (font.punctuation.empty()) return {};
    if (HasLetter(font.punctuation, code)) return {font.punctuation, code};
    for (const LentDash& dash : kLentDashes) {
        const std::span<const uint8_t> page = dash.from <= 0xFF ? font.page : font.punctuation;
        if (dash.code == code && HasLetter(page, dash.from)) return {page, dash.from};
    }
    return {};
}

constexpr char kAnotherPicture[] = "made for another picture", kUnreadablePicture[] = "the game's picture cannot be read";

// The redrawn file, or the installed one when it cannot be redrawn. Empty when the game's cannot be read, which the game is told.
std::vector<uint8_t> PictureFor(const mods::LanguageArchive& archive, const CpkEntry& entry, const EmbeddedFile& redrawn, PictureIcons icons, TranslationLog& log) {
    const std::vector<uint8_t> own = archive.original.Read(entry);
    const std::string path = Lower(entry.path);
    if (own.size() != entry.extract_size) {
        log.Add(PtbrEvent::kVisualRejected, path, {{"path", path}, {"reason", kUnreadablePicture}, {"action", "the game gets a read error"}});
        return {};
    }
    std::vector<uint8_t> picture = own;
    const std::optional<PicturePack> pack = ParsePicturePack({redrawn.data, redrawn.size});
    const char* problem = nullptr;
    if (!pack || !RedrawPicture(*pack, icons, picture)) problem = kAnotherPicture;
    else if (path == kTitlePicture && !TitleTextureStaysComposable(own, picture)) problem = "more than the letters of the title would change, or what Exit Game needs there";
    if (!problem) {
        log.Add(PtbrEvent::kVisualApplied, path, {{"path", path}, {"icons", icons == PictureIcons::kXbox ? "xbox" : "own"}});
        return picture;
    }
    if (problem == kAnotherPicture) log.Add(PtbrEvent::kSourceMismatch, path, {{"path", path}, {"found", std::to_string(Crc32(own))}});
    log.Add(PtbrEvent::kVisualRejected, path, {{"path", path}, {"reason", problem}, {"action", "the game's picture is used"}});
    const CpkEntry* installed = icons == PictureIcons::kXbox ? archive.installed.Find(entry.path) : nullptr;
    return installed ? archive.installed.Read(*installed) : own;
}

struct TableWidth {
    std::string_view table;
    int width, lines;
};
struct PlaceWidth {
    uint64_t id; // PlaceKey
    int width;
};
#include "localization/text_widths.inc"

// The 40 bits of an id's hash, then which of the equal texts it is; 0 for no id. As key() of tools/localization/text_widths.py.
uint64_t PlaceKey(std::string_view id) {
    const size_t which = id.rfind('-');
    if (which == std::string_view::npos || which < 11) return 0;
    uint64_t digest = 0, number = 0;
    const std::string_view hash = id.substr(which - 10, 10), count = id.substr(which + 1);
    if (std::from_chars(hash.data(), hash.data() + hash.size(), digest, 16).ptr != hash.data() + hash.size()) return 0;
    if (std::from_chars(count.data(), count.data() + count.size(), number).ptr != count.data() + count.size()) return 0;
    return digest << 16 | number;
}

struct OpenTable {
    const CorpusTable* texts = nullptr;
    std::string path;
    std::vector<std::string> records, ids; // ids are the corpus's, empty for a record it cannot name
    std::vector<std::string> named;        // the ids of the texts themselves
    bool shares_texts = false;             // another table's texts, whose unused ones are counted there
    std::unordered_map<size_t, const CorpusText*> own; // the records English does not have
    std::set<size_t> unlinked;                         // the records whose English text nobody knows
    int widest = 0;                                    // of its lines, once it was needed
};

std::string StampOf(std::string_view stamp) { return std::string(stamp.substr(stamp.rfind(' ') + 1)); }

constexpr std::string_view kKept = "kept as it is", kPending = "its batch is not translated yet", kUnlinked = "no English text is known for it", kHeld = "its translation is held back";

class Preparation {
public:
    Preparation(const TranslationSource& source, TranslationLog& log) : source_(source), log_(log), counts_(log.counts()), key_(BuildKey(source.build)) {}

    PreparedTranslation Run() {
        counts_.archives = source_.game.archives().size();
        for (const mods::LanguageArchive& archive : source_.game.archives()) log_.Add(PtbrEvent::kArchive, archive.name, {{"archive", archive.name}});
        const auto [texts, pictures] = EmbeddedStamps();
        log_.Add(PtbrEvent::kCorpus, "", {{"tables", std::to_string(source_.corpus.texts.size())}, {"texts", std::to_string(source_.corpus.size())}, {"texts_sha256", StampOf(texts)}, {"pictures_sha256", StampOf(pictures)}});
        if (!source_.corpus.errors.empty()) {
            for (const std::string& error : source_.corpus.errors) log_.Add(PtbrEvent::kCorpusInvalid, error, {{"reason", error}});
            return Refuse("the corpus has errors");
        }
        if (source_.language.key != kSourceLanguage && !source_.corpus.sources.contains(std::string(source_.language.key))) {
            log_.Add(PtbrEvent::kRegionMismatch, "", {{"build", key_}, {"slot", std::string(source_.language.key)}, {"reason", "no map to the English records"}});
            return Refuse("no map from this edition's texts to the English ones");
        }
        if (!OpenFonts()) return Refuse("the letter tables are not the game's own");
        OpenTables();
        TranslateTables();
        if (!needed_.empty() && !AddLetters()) return Refuse("the fonts cannot be given the letters");
        LendDashes();
        AddVisuals();
        for (const PreparedFile& file : out_.files) counts_.memory_bytes += file.data.size();
        return std::move(out_);
    }

private:
    PreparedTranslation Refuse(const char* why) {
        ++counts_.fallbacks;
        counts_.prepared_records = counts_.visual_replacements = counts_.memory_bytes = 0;
        PreparedTranslation refused;
        refused.refused = why;
        return refused;
    }

    const mods::InstalledMod* HolderOf(std::string_view path) const {
        const auto holder = std::find_if(source_.mods.begin(), source_.mods.end(), [&](const mods::InstalledMod* mod) {
            const auto resources = mod->manifest.ResourcesFor(source_.build);
            return std::any_of(resources.begin(), resources.end(), [&](const mods::ModResource* resource) { return resource->path == path; });
        });
        return holder == source_.mods.end() ? nullptr : *holder;
    }

    // A mod that replaces the file keeps it.
    bool TakenByMod(const std::string& path) {
        const mods::InstalledMod* mod = HolderOf(path);
        if (!mod) return false;
        ++counts_.conflicts;
        log_.Add(PtbrEvent::kModConflict, path, {{"path", path}, {"mod", mod->id}, {"action", "the mod's file is used"}});
        return true;
    }

    std::vector<uint8_t> Read(const std::string& path) const {
        const LanguageArchives::Entry own = source_.game.Find(path);
        return own ? own.archive->original.Read(*own.entry) : std::vector<uint8_t>();
    }

    bool OpenFonts() {
        for (const uint32_t code : CodePoints(source_.corpus.letters).value_or(std::vector<uint32_t>())) letters_.insert(code);
        for (const FontPlace& place : FontPlacesOf(source_.build, source_.language.key)) {
            const auto page_at = [&](uint64_t at) {
                return at <= source_.image.size() && source_.image.size() - at >= mods::kGlyphPageSize ? source_.image.subspan(size_t(at), mods::kGlyphPageSize)
                                                                                                         : std::span<const uint8_t>();
            };
            Font font{place, {page_at(place.address), {}}, {}, {}, {}};
            if (font.own.letters.empty() || Sha256Hex(font.own.letters) != place.page_sha256) {
                log_.Add(PtbrEvent::kFontFailed, place.texture, {{"font", place.texture}, {"reason", "another letter table"}});
                return false;
            }
            if (place.geometry.punctuation) font.own.punctuation = page_at(place.address + place.geometry.punctuation);
            font.choice = ChooseFont(place, font.own, source_.game, source_.mods, source_.build, letters_);
            font.page = font.choice.page;
            font.punctuation = font.own.punctuation;
            fonts_.push_back(std::move(font));
        }
        if (fonts_.empty()) log_.Add(PtbrEvent::kFontFailed, "", {{"reason", "no letter table of this build is known"}});
        return !fonts_.empty();
    }

    void OpenTables() {
        for (const auto& [path, texts] : source_.corpus.texts) {
            if (OpenOne(path, texts, false)) continue;
            log_.Add(PtbrEvent::kSource, path, {{"path", path}, {"found", "no"}, {"build", key_}});
            counts_.other_version_records += texts.size();
        }
        const auto links = source_.corpus.sources.find(std::string(source_.language.key));
        if (source_.language.key == kSourceLanguage || links == source_.corpus.sources.end()) return;
        for (const auto& [path, records] : links->second) {
            if (source_.corpus.texts.contains(path)) continue;
            if (const CorpusTable* home = HomeOf(records)) OpenOne(path, *home, true);
        }
        OpenTablesOfTheirOwn(links->second);
    }

    // Of a version whose texts English has nowhere.
    void OpenTablesOfTheirOwn(const std::map<std::string, std::unordered_map<std::string, std::string>>& linked) {
        static const CorpusTable none;
        const auto own = source_.corpus.own.find(std::string(source_.language.key));
        if (own == source_.corpus.own.end()) return;
        for (const auto& [path, texts] : own->second) {
            if (!source_.corpus.texts.contains(path) && !linked.contains(path)) OpenOne(path, none, true);
        }
    }

    // Japan's first version keeps in tables of its own some texts that every other one has in the story table.
    const CorpusTable* HomeOf(const std::unordered_map<std::string, std::string>& links) const {
        for (const auto& table : source_.corpus.texts) {
            if (std::any_of(links.begin(), links.end(), [&](const auto& link) { return table.second.contains(link.second); })) return &table.second;
        }
        return nullptr;
    }

    bool OpenOne(const std::string& path, const CorpusTable& texts, bool shares_texts) {
        if (!source_.game.Find(path)) return false;
        std::string why;
        const std::vector<uint8_t> bytes = Read(path);
        std::optional<std::vector<std::string>> records = mods::ParseTextTable(bytes, &why);
        if (!records) {
            ++counts_.fallbacks;
            log_.Add(PtbrEvent::kUnknownFormat, path, {{"path", path}, {"reason", why}, {"action", "the game's table is used"}});
            return true;
        }
        ++counts_.sources;
        log_.Add(PtbrEvent::kSource, path, {{"path", path}, {"found", "yes"}, {"records", std::to_string(records->size())},
                                            {"sha256", Sha256Hex(std::span<const uint8_t>(bytes)).substr(0, 16)}});
        for (const std::string& record : *records) {
            const std::optional<std::vector<uint32_t>> codes = CodePoints(VisibleText(record));
            if (codes) shown_.insert(codes->begin(), codes->end());
        }
        OpenTable table{&texts, path, std::move(*records), {}, {}, shares_texts, {}, {}};
        table.named = table.ids = RecordIds(path, table.records);
        if (source_.language.key != kSourceLanguage) MapIds(table);
        tables_.push_back(std::move(table));
        return true;
    }

    void MapIds(OpenTable& table) {
        const auto& language = source_.corpus.sources.at(std::string(source_.language.key));
        const auto links = language.find(table.path), here = language.find(TableOfVersion(table.path, table.records.size()));
        const CorpusTable* own = OwnTexts(table.path);
        const auto nobody_knows = source_.corpus.unlinked.find(std::string(source_.language.key));
        const auto english_of = [&](const auto& held, const std::string& id) {
            if (held == language.end()) return std::string();
            const auto link = held->second.find(id);
            return link == held->second.end() ? std::string() : link->second;
        };
        for (size_t i = 0; i < table.ids.size(); ++i) {
            if (table.records[i].empty()) continue;
            if (own && own->contains(table.ids[i])) {
                table.own.emplace(i, &own->at(table.ids[i]));
                continue;
            }
            std::string english = english_of(here, table.ids[i]);
            if (english.empty()) english = english_of(links, table.ids[i]);
            if (english.empty() && nobody_knows != source_.corpus.unlinked.end() && nobody_knows->second.contains(table.ids[i])) table.unlinked.insert(i);
            table.ids[i] = std::move(english);
        }
        log_.Add(PtbrEvent::kRecordMismatch, table.path, {{"path", table.path}, {"reason", "no English record is known for these"}}, table.unlinked.size());
    }

    const CorpusTable* OwnTexts(const std::string& path) const {
        const auto language = source_.corpus.own.find(std::string(source_.language.key));
        if (language == source_.corpus.own.end()) return nullptr;
        const auto table = language->second.find(path);
        return table == language->second.end() ? nullptr : &table->second;
    }

    bool Drawable(uint32_t code) const {
        if (letters_.contains(code)) return true;
        const bool letter = code <= 0xFF, mark = code >= 0x2000 && code < 0x2100;
        if (!letter && !mark) return shown_.contains(code); // only the tables of these two pages are known
        return std::all_of(fonts_.begin(), fonts_.end(), [&](const Font& font) {
            return !font.place.geometry.punctuation || (letter ? HasLetter(font.page, code) : !DrawnFrom(font, code).page.empty());
        });
    }

    int Advance(uint32_t code) const {
        constexpr int kFullWidth = 44; // of an ideograph
        const Font& font = fonts_.front();
        if (code <= 0xFF) return LetterWidth(font.page, code);
        const DrawnAs drawn = code >= 0x2000 && code < 0x2100 ? DrawnFrom(font, code) : DrawnAs();
        return drawn.page.empty() ? kFullWidth : LetterWidth(drawn.page, drawn.code);
    }

    // As width() of tools/localization/markup.py.
    int WidestLine(std::string_view text) const {
        double widest = 0, line = 0;
        for (const SizedText& part : SizedTexts(text)) {
            for (const uint32_t code : CodePoints(part.visible).value_or(std::vector<uint32_t>())) {
                line = code == '\n' ? 0 : line + Advance(code) * part.size;
                widest = std::max(widest, line);
            }
        }
        return int(std::ceil(widest - 1e-6));
    }

    void Reject(const std::string& table, const std::string& id, size_t index, const TextProblem& problem) {
        static constexpr PtbrEvent kEvents[] = {PtbrEvent::kInvalidEncoding, PtbrEvent::kInvalidArgument, PtbrEvent::kInvalidToken, PtbrEvent::kMissingGlyph};
        const PtbrEvent event = kEvents[size_t(problem.fault)];
        ++counts_.rejected_records;
        counts_.invalid_tokens += event == PtbrEvent::kInvalidToken;
        counts_.invalid_arguments += event == PtbrEvent::kInvalidArgument;
        counts_.missing_glyphs += event == PtbrEvent::kMissingGlyph;
        log_.Add(event, id, {{"table", table}, {"id", id}, {"index", std::to_string(index)}, {"reason", problem.reason}, {"action", "the game's text is used"}});
        log_.Add(PtbrEvent::kTextRejected, table, {{"table", table}, {"id", id}});
    }

    static std::string_view WhyMissing(const CorpusText* entry, bool unlinked) {
        if (!entry) return unlinked ? kUnlinked : kPending;
        return IsKeptState(entry->state) ? kKept : kHeld;
    }

    // What a text that has no translation in use is. `linked`: the decision was made for the English text it stands for, so it
    // is none for Japanese or Chinese letters.
    static TextClass ClassWithout(std::string_view why, const CorpusText* entry, const std::string& text, bool linked) {
        const bool other_script = ScriptOf(text) != nullptr;
        if (!other_script && !HasLatinLetters(text)) return TextClass::kSymbol;
        if (why == kUnlinked) return TextClass::kOtherVersion;
        if (why != kKept || (linked && other_script)) return TextClass::kUntranslated;
        if (entry->kept == "name" || entry->kept == "credit") return TextClass::kProperName;
        if (entry->kept == "unused" || other_script) return TextClass::kTechnical;
        return entry->kept == "symbol" ? TextClass::kSymbol : TextClass::kIntentionalOriginal;
    }

    static bool HasLatinLetters(const std::string& text) {
        const std::vector<uint32_t> codes = CodePoints(VisibleText(text)).value_or(std::vector<uint32_t>());
        return std::any_of(codes.begin(), codes.end(), [](uint32_t code) { return (code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z') || (code >= 0xC0 && code < 0x250); });
    }

    // The official sizes of the table whose English texts these are: a version may keep them in another table.
    const TableWidth* SizesOf(const OpenTable& table) const {
        const auto home = std::find_if(source_.corpus.texts.begin(), source_.corpus.texts.end(), [&](const auto& held) { return &held.second == table.texts; });
        const std::string_view path = home == source_.corpus.texts.end() ? std::string_view(table.path) : std::string_view(home->first);
        const auto sizes = std::find_if(std::begin(kTableWidths), std::end(kTableWidths), [&](const TableWidth& held) { return held.table == path; });
        return sizes == std::end(kTableWidths) ? nullptr : sizes;
    }

    // The widest line the game's official texts have in the record's place, or in its own table when the place is not known.
    int WidestKnown(OpenTable& table, size_t record, const TableWidth* common) const {
        const uint64_t key = PlaceKey(table.ids[record]);
        const auto place = std::lower_bound(std::begin(kPlaceWidths), std::end(kPlaceWidths), key, [](const PlaceWidth& held, uint64_t wanted) { return held.id < wanted; });
        if (key && place != std::end(kPlaceWidths) && place->id == key) return place->width;
        if (common) return common->width;
        if (!table.widest) {
            for (const std::string& text : table.records) table.widest = std::max(table.widest, WidestLine(text));
        }
        return table.widest;
    }

    void TranslateTables() {
        TextRules rules;
        rules.drawable = [this](uint32_t code) { return Drawable(code); };
        rules.translated_from_source = source_.language.key == kSourceLanguage;
        for (OpenTable& table : tables_) {
            const bool taken = TakenByMod(table.path);
            std::unordered_set<std::string_view> met;
            std::vector<std::string> records = table.records;
            std::vector<TextClass> classes(records.size(), TextClass::kUntranslated);
            std::vector<uint8_t> batches(records.size());
            uint64_t translated = 0, missing = 0;
            std::map<std::string_view, uint64_t> without;
            std::ptrdiff_t most_lines = 0;
            for (const std::string& record : table.records) {
                most_lines = std::max(most_lines, std::count(record.begin(), record.end(), '\n'));
            }
            const TableWidth* const sizes = SizesOf(table);
            // Japanese and Chinese say in one line what the official western texts have more lines for in the same place.
            if (sizes && source_.language.key != kSourceLanguage) most_lines = std::max<std::ptrdiff_t>(most_lines, sizes->lines - 1);
            for (size_t i = 0; i < records.size(); ++i) {
                if (table.records[i].empty()) {
                    classes[i] = TextClass::kEmpty;
                    continue;
                }
                ++counts_.source_records;
                const CorpusText* entry = nullptr;
                if (const auto own = table.own.find(i); own != table.own.end()) {
                    entry = own->second;
                } else if (const auto held = table.texts->find(table.ids[i]); !table.ids[i].empty() && held != table.texts->end()) {
                    met.insert(held->first);
                    entry = &held->second;
                }
                if (entry) batches[i] = entry->batch;
                if (!entry || !IsShownState(entry->state)) {
                    ++missing;
                    const std::string_view why = WhyMissing(entry, table.unlinked.contains(i));
                    ++without[why];
                    classes[i] = ClassWithout(why, entry, table.records[i], source_.language.key != kSourceLanguage && !table.own.contains(i));
                    if (log_.detail()) log_.Add(PtbrEvent::kTextMissing, table.path, {{"table", table.path}, {"id", table.ids[i]}, {"index", std::to_string(i)}, {"reason", std::string(why)}});
                    continue;
                }
                ++counts_.translated_records;
                classes[i] = TextClass::kFallback;
                counts_.reviewed_records += IsReviewedState(entry->state);
                const std::string text = Composed(entry->For(key_));
                if (const std::optional<TextProblem> problem = CheckText(table.records[i], text, rules)) {
                    classes[i] = TextClass::kRefused;
                    Reject(table.path, table.ids[i], i, *problem);
                    continue;
                }
                if (taken) continue;
                records[i] = text;
                classes[i] = TextClass::kTranslated;
                ++translated;
                Need(text);
                const int width = WidestLine(text), known = std::max(WidestKnown(table, i, sizes), WidestLine(table.records[i]));
                if (width > known) {
                    log_.Add(PtbrEvent::kTextOverflow, table.path + " " + table.ids[i], {{"table", table.path}, {"id", table.ids[i]}, {"index", std::to_string(i)}, {"width", std::to_string(width)}, {"known", std::to_string(known)},
                                                                                          {"reason", "wider than every official text known in its place, an estimate"}});
                }
                if (std::count(text.begin(), text.end(), '\n') > most_lines) {
                    log_.Add(PtbrEvent::kTextClipped, table.path, {{"table", table.path}, {"id", table.ids[i]}, {"reason", "more lines than every official text known in its table, an estimate"}});
                }
            }
            counts_.missing_records += missing;
            if (!table.shares_texts) counts_.other_version_records += table.texts->size() - met.size();
            for (const auto& [why, count] : without) {
                (why == kKept ? counts_.kept_records : why == kPending ? counts_.pending_records : why == kUnlinked ? counts_.unlinked_records : counts_.held_records) += count;
                if (!log_.detail()) log_.Add(PtbrEvent::kTextMissing, table.path + " " + std::string(why), {{"table", table.path}, {"reason", std::string(why)}, {"action", "the game's text is used"}}, count);
            }
            TableRecords& told = out_.tables[table.path] = {std::move(classes), std::move(table.named), std::move(batches)};
            for (size_t i = 0; i < told.ids.size(); ++i) {
                if (!table.ids[i].empty()) told.ids[i] = table.ids[i];
            }
            if (!translated) continue;
            std::vector<uint8_t> bytes = mods::BuildTextTable(records);
            const std::optional<std::vector<std::string>> read_back = mods::ParseTextTable(bytes);
            if (!read_back || *read_back != records) {
                ++counts_.fallbacks;
                std::replace(told.classes.begin(), told.classes.end(), TextClass::kTranslated, TextClass::kFallback);
                log_.Add(PtbrEvent::kFallback, table.path, {{"path", table.path}, {"reason", "the new table does not read back"}});
                continue;
            }
            counts_.prepared_records += translated;
            log_.Add(PtbrEvent::kTextHit, table.path, {{"table", table.path}, {"prepared", std::to_string(translated)}, {"bytes", std::to_string(bytes.size())}});
            out_.files.push_back({table.path, std::move(bytes), nullptr, translated});
        }
    }

    void Need(const std::string& text) {
        for (const uint32_t code : CodePoints(VisibleText(text)).value_or(std::vector<uint32_t>())) {
            if (letters_.contains(code)) needed_.insert(code);
            if (code >= 0x2000 && code < 0x2100) marks_.insert(code);
        }
    }

    bool AddLetters() {
        for (Font& font : fonts_) {
            FontChoice& choice = font.choice;
            const std::string& texture = font.place.texture;
            if (!choice.error.empty()) {
                const PtbrEvent event = choice.error.find("no room") == std::string::npos ? PtbrEvent::kFontFailed : PtbrEvent::kAtlasFull;
                log_.Add(event, texture, {{"font", texture}, {"reason", choice.error}, {"action", "the translation is not used"}});
                return false;
            }
            if (choice.left_out) LeaveOut(texture, choice);
            if (choice.mod) {
                log_.Add(PtbrEvent::kFontOfMod, texture, {{"font", texture}, {"mod", choice.mod->id}, {"added", std::to_string(choice.added ? choice.added->records.size() : 0)}});
            }
            if (!choice.added) continue;
            for (const auto& [code, record] : choice.added->records) out_.letters.push_back({font.place.address + size_t(code) * mods::kGlyphRecordSize, record});
            out_.files.push_back({texture, std::move(choice.added->texture), nullptr, 0});
        }
        return true;
    }

    void LeaveOut(const std::string& texture, const FontChoice& choice) {
        ++counts_.conflicts;
        log_.Add(PtbrEvent::kFontLeftOut, texture, {{"font", texture}, {"mod", choice.left_out->id}, {"reason", choice.why}, {"action", "the game's own font is used"}});
        out_.left_out.push_back(texture);
    }

    void LendDashes() {
        for (const Font& font : fonts_) {
            for (const uint32_t code : marks_) {
                const DrawnAs drawn = DrawnFrom(font, code);
                if (drawn.page.empty() || drawn.code == code) continue;
                std::array<uint8_t, mods::kGlyphRecordSize> record;
                std::memcpy(record.data(), drawn.page.data() + size_t(drawn.code & 0xFF) * mods::kGlyphRecordSize, record.size());
                out_.letters.push_back({font.place.address + font.place.geometry.punctuation + size_t(code & 0xFF) * mods::kGlyphRecordSize, record});
            }
        }
    }

    void RejectVisual(const std::string& path, const char* why) {
        ++counts_.visual_misses;
        log_.Add(PtbrEvent::kVisualRejected, path, {{"path", path}, {"reason", why}, {"action", "the game's picture is used"}});
    }

    void AddVisuals() {
        std::map<const mods::LanguageArchive*, std::shared_ptr<const mods::LanguageArchive>> archives; // they outlive the session's own
        for (const EmbeddedFile& file : source_.visuals) {
            const std::optional<PicturePack> pack = ParsePicturePack({file.data, file.size});
            if (!pack) {
                RejectVisual(file.name, "not a picture pack");
                continue;
            }
            const LanguageArchives::Entry own = source_.game.Find(pack->path);
            if (!CanRedraw(*pack, own)) continue;
            std::shared_ptr<const mods::LanguageArchive>& archive = archives[own.archive];
            if (!archive) archive = std::make_shared<const mods::LanguageArchive>(*own.archive);
            const PictureIcons icons = IconsOf(*own.archive, pack->path);
            TranslationLog& log = log_;
            auto generated = std::make_shared<const mods::GeneratedFile>(own.entry->extract_size, [archive, entry = *own.entry, file, icons, &log] {
                return PictureFor(*archive, entry, file, icons, log);
            });
            ++counts_.visual_replacements;
            out_.files.push_back({pack->path, {}, std::move(generated), 0});
        }
    }

    static PictureIcons IconsOf(const mods::LanguageArchive& archive, const std::string& path) {
        const bool xbox = std::any_of(archive.patched.begin(), archive.patched.end(), [&](const std::string& name) { return Lower(name) == path; });
        return xbox ? PictureIcons::kXbox : PictureIcons::kOwn;
    }

    // Whether the pack has a picture that may be this game's: its content is only checked when the game reads it.
    bool CanRedraw(const PicturePack& pack, const LanguageArchives::Entry& own) {
        const std::string& path = pack.path;
        const auto refuse = [&](const char* why) {
            RejectVisual(path, why);
            return false;
        };
        if (path == kTitleLayout) return refuse("the port changes this layout itself");
        if (std::any_of(mods::GlyphFonts().begin(), mods::GlyphFonts().end(), [&](const mods::GlyphFont& font) { return font.texture == path; })) return refuse("a font is no picture");
        if (std::any_of(out_.files.begin(), out_.files.end(), [&](const PreparedFile& file) { return file.path == path; })) return refuse("two pictures for the same file");
        if (TakenByMod(path)) return false;
        if (!own) {
            ++counts_.visual_misses;
            log_.Add(PtbrEvent::kVisualMissing, path, {{"path", path}, {"build", key_}});
            return false;
        }
        const auto any = [&](const auto& fits) { return std::any_of(pack.targets.begin(), pack.targets.end(), fits); };
        if (!any([&](const PictureTarget& target) { return target.size == own.entry->extract_size; })) {
            log_.Add(PtbrEvent::kSourceMismatch, path, {{"path", path}, {"found", std::to_string(own.entry->extract_size)}, {"build", key_}});
            return refuse(kAnotherPicture);
        }
        const PictureIcons icons = IconsOf(*own.archive, path);
        if (!any([&](const PictureTarget& target) { return target.icons == icons; })) return refuse("it has no Xbox icons");
        return true;
    }

    const TranslationSource& source_;
    TranslationLog& log_;
    TranslationCounts& counts_;
    const std::string key_;
    PreparedTranslation out_;
    std::vector<Font> fonts_;
    std::vector<OpenTable> tables_;
    std::unordered_set<uint32_t> shown_; // characters of the game's own texts
    std::set<uint32_t> marks_;           // of U+2000 to U+20FF, in the translation
    std::set<uint32_t> letters_, needed_; // the language's, and those of them the prepared texts have
};

} // namespace

PreparedTranslation PrepareTranslation(const TranslationSource& source, TranslationLog& log) {
    const auto start = std::chrono::steady_clock::now();
    PreparedTranslation prepared = Preparation(source, log).Run();
    log.counts().preparation_ms += uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    if (!prepared.refused.empty()) log.Add(PtbrEvent::kFallback, "translation", {{"reason", prepared.refused}, {"action", "the game's own texts are used"}});
    return prepared;
}

} // namespace tsr::localization
