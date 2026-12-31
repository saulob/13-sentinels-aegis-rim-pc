#include "localization/text_requests.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <utility>

#include "localization/text_rules.h"
#include "mods/text_table.h"

namespace tsr::localization {
namespace {

constexpr size_t kHead = 32, kBytesAt = 4, kRecordsAt = 0x14;
constexpr size_t kStrangers = 1024, kRequests = 256; // different ones in a run
constexpr size_t kSpareSeen = 64;                    // places that threads at the same new text may waste
constexpr size_t kFewestLetters = 3;                 // that a text no table explains has to have to be told
constexpr struct {
    const char *name, *reason;
} kClasses[] = {
    {"PT_BR_TRANSLATED", "translation in use"},
    {"PT_BR_INTENTIONAL_ORIGINAL", "the same words by decision"},
    {"PT_BR_EMPTY", "empty record"},
    {"PT_BR_UNTRANSLATED", "no translation is known"},
    {"PT_BR_FALLBACK", "the table or the language stayed the game's"},
    {"PT_BR_UNKNOWN", "in no table"},
    {"PT_BR_DYNAMIC", "put together from known texts"},
    {"PT_BR_RENDERED_ORIGINAL", "the original in place of its translation"},
    {"PT_BR_PROPER_NAME", "a proper name"},
    {"PT_BR_SYMBOL", "signs or numbers"},
    {"PT_BR_TECHNICAL", "a text no screen shows"},
    {"PT_BR_REFUSED", "the translation was refused"},
    {"PT_BR_OTHER_VERSION", "a text of this version alone"},
    {"PT_BR_PARTIAL", "partly in the game's own language"},
    {"PT_BR_FOREIGN_SCRIPT", "Japanese or Chinese letters, in no table"},
};
static_assert(std::size(kClasses) == size_t(TextClass::kCount));
constexpr size_t kFewestWords = 2, kFewestWordLetters = 8; // of a part that says a language: a single word may be of both
constexpr unsigned kHashBits = 40, kWhichBits = 16;        // of an id kept as a number; the rest is the place of its beginning

template <class T> T Load(const T& value) { return __atomic_load_n(&value, __ATOMIC_RELAXED); }

TextWatchTimes LoadTimes(const TextWatchTimes& when) { return {Load(when.first_frame), Load(when.last_frame), Load(when.first_scene), Load(when.last_scene)}; }

bool IsLetter(char c) { return static_cast<unsigned char>(c) >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
size_t Letters(std::string_view text) { return size_t(std::count_if(text.begin(), text.end(), IsLetter)); }

std::string OneLine(std::string_view text) {
    std::string out(text);
    std::replace(out.begin(), out.end(), '\n', ' ');
    return out;
}

std::string_view WithoutHalfLetter(std::string_view text) {
    while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.remove_suffix(1);
    if (!text.empty() && static_cast<unsigned char>(text.back()) >= 0xC0) text.remove_suffix(1);
    return text;
}

bool HasPercent(std::string_view value) { return value == "%%"; }

// What the game's printf leaves of a text without values.
std::string Unescaped(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        out += text[i];
        i += text.substr(i).starts_with("%%");
    }
    return out;
}

std::vector<std::string> PiecesOf(const std::string& text) {
    std::vector<std::string> pieces(1);
    size_t at = 0;
    for (const std::string_view value : mods::FormatSpecifiers(text)) {
        const size_t start = size_t(value.data() - text.data());
        pieces.back() += OneLine(std::string_view(text).substr(at, start - at));
        if (HasPercent(value)) pieces.back() += '%';
        else pieces.emplace_back();
        at = start + value.size();
    }
    pieces.back() += OneLine(std::string_view(text).substr(at));
    return pieces;
}

// The values between the pieces, nothing when the text is not made of them. Of a cut text only the beginning is known.
std::optional<std::vector<std::string_view>> ValuesIn(const std::vector<std::string>& pieces, std::string_view text, bool cut) {
    if (!text.starts_with(pieces.front())) return std::nullopt;
    std::vector<std::string_view> values;
    size_t at = pieces.front().size();
    for (size_t i = 1; i < pieces.size(); ++i) {
        const bool last = i + 1 == pieces.size();
        size_t next = text.find(pieces[i], at);
        if (last && !cut) next = text.size() - at >= pieces[i].size() && text.ends_with(pieces[i]) ? text.size() - pieces[i].size() : std::string_view::npos;
        if (next == std::string_view::npos) return cut ? std::optional(values) : std::nullopt;
        values.push_back(text.substr(at, next - at));
        at = next + pieces[i].size();
    }
    return at == text.size() || cut ? std::optional(values) : std::nullopt;
}

size_t CommonWords(std::string_view text, std::string_view words) {
    size_t found = 0;
    std::string word;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i < text.size() && IsLetter(text[i])) {
            word += text[i] >= 'A' && text[i] <= 'Z' ? char(text[i] + 32) : text[i];
            continue;
        }
        found += !word.empty() && words.find(' ' + word + ' ') != std::string_view::npos;
        word.clear();
    }
    return found;
}

const char* LooksLike(std::string_view text) {
    if (const char* script = ScriptOf(text)) return script;
    const size_t english = CommonWords(text, " the and you of to is are this that with for have not it in on was be "),
                 portuguese = CommonWords(text, " de que não o a os as um uma para com é você do da no na em se por ");
    return english > portuguese + 1 ? "english" : portuguese > english + 1 ? "portuguese" : "undecided";
}

int Rank(TextClass text_class) { // which of several records with the same text a drawn one is taken for
    constexpr TextClass kOrder[] = {TextClass::kTranslated, TextClass::kProperName, TextClass::kIntentionalOriginal, TextClass::kSymbol, TextClass::kTechnical,
                                    TextClass::kRefused, TextClass::kFallback, TextClass::kUntranslated, TextClass::kOtherVersion, TextClass::kUnknown};
    return int(std::find(std::begin(kOrder), std::end(kOrder), text_class) - std::begin(kOrder));
}

bool IsWordByte(std::string_view text, size_t at) { return at < text.size() && (IsLetter(text[at]) || (text[at] >= '0' && text[at] <= '9')); }

// Enough words to say which language they are: "Normal" may be of both.
bool TellsALanguage(std::string_view text) {
    size_t words = 0;
    for (size_t i = 0; i < text.size(); ++i) words += IsLetter(text[i]) && (!i || !IsWordByte(text, i - 1));
    return ScriptOf(text) || (words >= kFewestWords && Letters(text) >= kFewestWordLetters);
}

std::string NameOf(const std::vector<std::string>& paths) {
    if (paths.size() <= 2) return paths.size() == 2 ? paths[0] + "|" + paths[1] : paths[0];
    return paths[0] + "+" + std::to_string(paths.size() - 1);
}

} // namespace

const char* ClassName(TextClass text_class) { return kClasses[size_t(text_class)].name; }
const char* ReasonOf(TextClass text_class) { return kClasses[size_t(text_class)].reason; }

bool IsProblem(TextClass text_class) {
    switch (text_class) {
        case TextClass::kUntranslated: case TextClass::kFallback: case TextClass::kRenderedOriginal: case TextClass::kRefused:
        case TextClass::kOtherVersion: case TextClass::kPartial: case TextClass::kForeignScript: return true;
        default: return false;
    }
}

bool IsKeptClass(TextClass text_class) {
    return text_class == TextClass::kIntentionalOriginal || text_class == TextClass::kProperName || text_class == TextClass::kSymbol || text_class == TextClass::kTechnical;
}

bool ReadTableHead(const std::vector<uint8_t>& table, RequestedTable& out) {
    if (table.size() < kHead || std::memcmp(table.data(), "FMSB", 4) != 0) return false;
    std::memcpy(&out.bytes, table.data() + kBytesAt, sizeof(out.bytes));
    std::memcpy(&out.records, table.data() + kRecordsAt, sizeof(out.records));
    return out.records != 0 && out.records <= table.size() / 8;
}

TextRequests::TextRequests(std::vector<RequestedTable> tables) : seen_(nullptr, std::free), strangers_(kStrangers), requests_(kRequests) {
    Merge(std::move(tables));
    for (const Table& table : tables_) asked_.emplace_back((size_t(table.records) + 63) / 64);
    for (size_t i = 0; i < tables_.size(); ++i) watched_[i].asked = asked_[i].data();
    list_ = {watched_.data(), watched_.size(), heads_.data(), heads_.size(), contents_.data(), contents_.size(), seen_.get(), seen_places_,
             strangers_.data(), strangers_.size(), requests_.data(), requests_.size(), &counts_, &scene_};
}

void TextRequests::Merge(std::vector<RequestedTable> tables) {
    std::map<std::pair<uint32_t, uint32_t>, std::vector<size_t>> heads;
    for (size_t i = 0; i < tables.size(); ++i) {
        RequestedTable& table = tables[i];
        for (std::vector<std::string>* texts : {&table.ids, &table.shown, &table.originals}) texts->resize(table.records);
        table.classes.resize(table.records, TextClass::kUnknown);
        table.batches.resize(table.records);
        heads[{table.bytes, table.records}].push_back(i);
    }
    std::vector<std::string> paths;
    Contents found;
    for (size_t i = 0; i < tables.size(); ++i) {
        const std::vector<size_t>& same = heads[{tables[i].bytes, tables[i].records}];
        alike_ += same.size() > 1;
        if (same.front() != i) continue;
        RequestedTable table = std::move(tables[i]);
        paths.assign(1, table.path);
        for (size_t other = 1; other < same.size(); ++other) {
            const RequestedTable& twin = tables[same[other]];
            paths.push_back(twin.path);
            for (uint32_t record = 0; record < table.records; ++record) {
                if (table.classes[record] != twin.classes[record]) table.classes[record] = TextClass::kUnknown;
                if (table.ids[record] != twin.ids[record]) table.ids[record].clear();
                if (table.shown[record].empty()) table.shown[record] = twin.shown[record];
            }
        }
        table.path = NameOf(paths);
        const uint16_t number = uint16_t(tables_.size());
        for (uint32_t record = 0; record < table.records; ++record) {
            Own(found, table.shown[record], {record, number, false, false});
            if (table.classes[record] == TextClass::kTranslated && table.originals[record] != table.shown[record]) Own(found, table.originals[record], {record, number, true, false});
        }
        watched_.push_back({table.bytes, table.records, nullptr});
        Keep(std::move(table));
    }
    NumberHeads();
    Index(std::move(found));
}

// An id that is not made as the others is not told.
void TextRequests::Keep(RequestedTable table) {
    Table kept{std::move(table.path), table.records, std::move(table.classes), std::move(table.batches), {}, std::vector<uint64_t>(table.records)};
    for (uint32_t record = 0; record < kept.records; ++record) {
        const std::string_view id = table.ids[record];
        const size_t which = id.rfind('-'), hash = which == std::string_view::npos || which < kHashBits / 4 + 1 ? 0 : which - kHashBits / 4;
        uint64_t digest = 0, number = 0;
        if (!hash || std::from_chars(id.data() + hash, id.data() + which, digest, 16).ptr != id.data() + which) continue;
        if (std::from_chars(id.data() + which + 1, id.data() + id.size(), number).ptr != id.data() + id.size() || number >> kWhichBits) continue;
        const std::string_view name = id.substr(0, hash - 1);
        const size_t place = size_t(std::find(kept.names.begin(), kept.names.end(), name) - kept.names.begin());
        if (place >= 0xFF) continue;
        if (place == kept.names.size()) kept.names.emplace_back(name);
        kept.ids[record] = digest | number << kHashBits | uint64_t(place + 1) << (kHashBits + kWhichBits);
    }
    tables_.push_back(std::move(kept));
}

std::string TextRequests::IdOf(size_t table, uint32_t record) const {
    const uint64_t id = tables_[table].ids[record];
    if (!id) return {};
    char text[32];
    std::snprintf(text, sizeof(text), "-%010llx-%u", static_cast<unsigned long long>(id & ((uint64_t(1) << kHashBits) - 1)), unsigned(id >> kHashBits & ((1u << kWhichBits) - 1)));
    return tables_[table].names[size_t(id >> (kHashBits + kWhichBits)) - 1] + text;
}

void TextRequests::NumberHeads() {
    heads_.resize(std::bit_ceil(watched_.size() * 4 + 1));
    for (size_t i = 0; i < watched_.size(); ++i) {
        size_t at = text_watch_head(watched_[i].bytes, watched_[i].records) & (heads_.size() - 1);
        while (heads_[at]) at = (at + 1) & (heads_.size() - 1);
        heads_[at] = uint16_t(i + 1);
    }
}

void TextRequests::Own(Contents& found, const std::string& text, Owner owner) {
    if (text.empty()) return;
    const std::vector<std::string_view> values = mods::FormatSpecifiers(text);
    const bool filled_in = !std::all_of(values.begin(), values.end(), HasPercent);
    found.emplace_back(text_watch_hash(text.data(), text.size()), owner);
    if (filled_in) {
        Pattern pattern{PiecesOf(text), owner, 0};
        for (const std::string& piece : pattern.pieces) pattern.letters += Letters(piece);
        if (pattern.letters > 1) patterns_.push_back(std::move(pattern));
    } else if (!values.empty()) {
        const std::string plain = Unescaped(text);
        found.emplace_back(text_watch_hash(plain.data(), plain.size()), owner);
    }
}

void TextRequests::Index(Contents found) {
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::stable_sort(patterns_.begin(), patterns_.end(), [](const Pattern& a, const Pattern& b) { return a.owner.original != b.owner.original ? b.owner.original : a.letters > b.letters; });
    size_t different = 0;
    for (size_t i = 0; i < found.size(); ++i) different += !i || found[i].first != found[i - 1].first;
    contents_.resize(different + different / 2 + 1);
    owners_.reserve(found.size());
    for (size_t i = 0; i < found.size(); ++i) {
        const auto& [hash, owner] = found[i];
        if (!i || hash != found[i - 1].first) {
            size_t at = text_watch_place(hash, contents_.size());
            while (contents_[at].hash) at = at + 1 == contents_.size() ? 0 : at + 1;
            contents_[at] = {hash, 0, uint32_t(i)};
        }
        owners_.push_back(owner);
        owners_.back().last = i + 1 == found.size() || hash != found[i + 1].first;
    }
    seen_places_ = different + kSpareSeen;
    seen_.reset(static_cast<TextWatchSeen*>(std::calloc(seen_places_, sizeof(TextWatchSeen))));
    if (!seen_) seen_places_ = 0;
}

size_t TextRequests::memory_with(size_t seen) const {
    size_t bytes = heads_.size() * sizeof(heads_[0]) + contents_.size() * sizeof(contents_[0]) + std::min(seen, seen_places_) * sizeof(TextWatchSeen) +
                   strangers_.size() * sizeof(strangers_[0]) + requests_.size() * sizeof(requests_[0]) + owners_.capacity() * sizeof(owners_[0]);
    for (const Table& table : tables_) bytes += table.classes.size() + table.batches.size() + table.ids.size() * sizeof(table.ids[0]) + (size_t(table.records) + 63) / 64 * 8;
    for (const Pattern& pattern : patterns_) bytes += sizeof(pattern) + pattern.pieces.size() * sizeof(std::string);
    return bytes;
}

bool TextRequests::Has(const Bits& bits, size_t table, uint32_t record) const { return Load(bits[table][record / 64]) >> record % 64 & 1; }

const TextWatchContent* TextRequests::ContentOf(uint64_t hash) const {
    size_t at = text_watch_place(hash, contents_.size());
    for (; contents_[at].hash; at = at + 1 == contents_.size() ? 0 : at + 1) {
        if (contents_[at].hash == hash) return &contents_[at];
    }
    return nullptr;
}

TextClass TextRequests::ClassOf(const Owner& owner) const { return owner.original ? TextClass::kRenderedOriginal : tables_[owner.table].classes[owner.record]; }

// A record the game asked for comes before one it did not, and a text shown on purpose before an original.
TextRequests::Found TextRequests::Best(uint64_t hash) const {
    Found best;
    int best_rank = 0;
    const TextWatchContent* const content = ContentOf(hash);
    if (!content) return best;
    for (const Owner* owner = &owners_[content->owner];; ++owner) {
        const TextClass text_class = ClassOf(*owner);
        const int rank = (owner->original ? 200 : Has(asked_, owner->table, owner->record) ? 0 : 100) + Rank(text_class);
        if (!best.owner || rank < best_rank) best = {text_class, owner}, best_rank = rank;
        if (owner->last) return best;
    }
}

std::optional<TextRequests::Found> TextRequests::FromPattern(const std::string& text, bool cut) const {
    for (const Pattern& pattern : patterns_) {
        const auto values = ValuesIn(pattern.pieces, text, cut);
        if (!values || (cut && values->empty())) continue;
        const TextClass text_class = ClassOf(pattern.owner);
        if (IsProblem(text_class)) return Found{text_class, &pattern.owner};
        for (const std::string_view value : *values) {
            const Found inside = Letters(value) < kFewestLetters ? Found() : Best(text_watch_hash(value.data(), value.size()));
            if (inside.owner && IsProblem(inside.text_class)) return Found{TextClass::kPartial, inside.owner};
        }
        return Found{TextClass::kDynamic, &pattern.owner};
    }
    return std::nullopt;
}

std::optional<TextRequests::Found> TextRequests::FromLines(std::string_view text) const {
    Found all{TextClass::kDynamic, nullptr};
    bool in_portuguese = false;
    if (text.find('\n') == std::string_view::npos) return std::nullopt;
    while (!text.empty()) {
        const std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(line.size() + 1, text.size()));
        if (Letters(line) < kFewestLetters) continue;
        const Found one = Best(text_watch_hash(line.data(), line.size()));
        if (!one.owner) return std::nullopt;
        if (!all.owner || IsProblem(one.text_class)) all.owner = one.owner;
        if (IsProblem(one.text_class)) all.text_class = one.text_class;
        in_portuguese |= one.text_class == TextClass::kTranslated;
    }
    if (in_portuguese && IsProblem(all.text_class)) all.text_class = TextClass::kPartial;
    return all.owner ? std::optional(all) : std::nullopt;
}

// Known texts one after the other: the longest known one from each word on. All of the letters have to be in them, unless one
// is in the game's own language.
std::optional<TextRequests::Found> TextRequests::FromParts(std::string_view text, bool cut) const {
    Found all{TextClass::kDynamic, nullptr};
    size_t left = 0;
    for (size_t from = 0; from < text.size();) {
        if (text[from] == ' ' || text[from] == '\n' || (from && IsWordByte(text, from - 1) && IsWordByte(text, from))) {
            ++from;
            continue;
        }
        Found longest;
        size_t end = from;
        uint64_t hash = TEXT_WATCH_HASH_START;
        for (size_t to = from; to < text.size(); ++to) {
            hash = text_watch_hash_byte(hash, uint8_t(text[to]));
            if (IsWordByte(text, to) && IsWordByte(text, to + 1)) continue;
            const std::string_view part = text.substr(from, to + 1 - from);
            if (Letters(part) < kFewestLetters) continue;
            const Found one = Best(text_watch_hash_end(hash));
            if (one.owner && (!IsProblem(one.text_class) || TellsALanguage(part))) longest = one, end = to + 1;
        }
        if (longest.owner) {
            if (IsProblem(longest.text_class)) return Found{TextClass::kPartial, longest.owner};
            if (!all.owner) all.owner = longest.owner;
            from = end;
            continue;
        }
        do left += IsLetter(text[from++]);
        while (IsWordByte(text, from - 1) && IsWordByte(text, from));
    }
    return all.owner && !cut && left < kFewestLetters ? std::optional(all) : std::nullopt;
}

TextRequests::Found TextRequests::Explain(std::string_view text, bool cut) const {
    if (!cut) {
        if (const auto found = FromLines(text)) return *found;
    }
    if (const auto found = FromPattern(OneLine(text), cut)) return *found;
    if (const auto found = FromParts(text, cut)) return *found;
    return {ScriptOf(text) ? TextClass::kForeignScript : TextClass::kUnknown, nullptr};
}

TextRequests::Observed TextRequests::Line(const Found& found, const TextWatchSeen* seen, uint64_t hash, uint32_t newest_frame) const {
    Observed line;
    line.text_class = found.text_class;
    line.hash = hash;
    if (seen) {
        line.given = Load(seen->given), line.drawn = Load(seen->drawn), line.clear = Load(seen->clear), line.dropped = Load(seen->dropped);
        line.when = LoadTimes(seen->when);
        line.presented = line.Queued() && (Load(seen->presented) || line.when.last_frame < newest_frame);
    }
    if (!found.owner) return line;
    const Table& table = tables_[found.owner->table];
    line.table = table.path;
    line.id = IdOf(found.owner->table, found.owner->record);
    line.index = found.owner->record;
    line.batch = table.batches[found.owner->record];
    line.asked = Has(asked_, found.owner->table, found.owner->record);
    return line;
}

uint32_t TextRequests::NewestFrame() const {
    uint32_t newest = 0;
    for (size_t i = 0; i < std::min<size_t>(Load(counts_.seen_used), seen_places_); ++i) newest = std::max(newest, Load(seen_[i].when.last_frame));
    for (const TextWatchStranger& stranger : strangers_) newest = std::max(newest, Load(stranger.seen.when.last_frame));
    return newest;
}

void TextRequests::CountText(Presented& seen, const Observed& line) {
    ++(line.Queued() ? seen.drawn : seen.given_only)[size_t(line.text_class)];
    seen.presented += line.presented;
    seen.never_queued += line.drawn && !line.Queued();
}

void TextRequests::LookAtContents(Presented& seen, Bits& given, Bits& drawn) const {
    for (const TextWatchContent& content : contents_) {
        if (!content.hash) continue;
        const uint32_t place = __atomic_load_n(&content.seen, __ATOMIC_ACQUIRE);
        const TextWatchSeen* const noted = place ? &seen_[place - 1] : nullptr;
        const bool was_drawn = noted && Load(noted->drawn) > uint64_t(Load(noted->clear)) + Load(noted->dropped);
        bool told_a_record = false;
        for (const Owner* owner = &owners_[content.owner];; ++owner) {
            if (!owner->original && Has(asked_, owner->table, owner->record)) {
                const uint64_t bit = uint64_t(1) << owner->record % 64;
                if (noted) given[owner->table][owner->record / 64] |= bit;
                if (was_drawn) drawn[owner->table][owner->record / 64] |= bit;
                const TextClass text_class = ClassOf(*owner);
                if (text_class != TextClass::kTranslated) {
                    seen.lines.push_back(Line({text_class, owner}, noted, content.hash, seen.newest_frame));
                    told_a_record = true;
                }
            }
            if (owner->last) break;
        }
        if (!noted) continue;
        Observed line = Line(Best(content.hash), noted, content.hash, seen.newest_frame);
        CountText(seen, line);
        if (!told_a_record && line.text_class != TextClass::kTranslated) seen.lines.push_back(std::move(line));
    }
}

TextRequests::Bits TextRequests::NoBits() const {
    Bits none;
    for (const std::vector<uint64_t>& bits : asked_) none.emplace_back(bits.size());
    return none;
}

void TextRequests::LookAtStrangers(Presented& seen, Bits& given, Bits& drawn) const {
    for (const TextWatchStranger& stranger : strangers_) {
        if (!__atomic_load_n(&stranger.ready, __ATOMIC_ACQUIRE)) continue;
        const bool cut = stranger.length >= TEXT_WATCH_KEPT;
        std::string_view text(stranger.text, std::min<size_t>(stranger.length, TEXT_WATCH_KEPT - 1));
        if (cut) text = WithoutHalfLetter(text);
        const size_t letters = Letters(text);
        if (letters < kFewestLetters) {
            ++seen.times.without_letters;
            continue;
        }
        const Found found = Explain(text, cut);
        Observed line = Line(found, &stranger.seen, stranger.hash, seen.newest_frame);
        line.looks = LooksLike(text);
        CountText(seen, line);
        seen.looks_original += found.text_class == TextClass::kUnknown && line.Queued() && std::string_view(line.looks) == "english";
        if (line.asked && !found.owner->original) {
            const uint64_t bit = uint64_t(1) << line.index % 64;
            given[found.owner->table][line.index / 64] |= bit;
            if (line.Queued()) drawn[found.owner->table][line.index / 64] |= bit;
        }
        if (found.text_class == TextClass::kDynamic) continue;
        line.filled_in = found.owner != nullptr;
        line.letters = uint32_t(letters);
        seen.lines.push_back(std::move(line));
    }
}

TextRequests::Presented TextRequests::Look() const {
    Presented seen;
    for (const auto field : {&TextWatchCounts::asked, &TextWatchCounts::given, &TextWatchCounts::drawn, &TextWatchCounts::clear, &TextWatchCounts::unknown_asked, &TextWatchCounts::without_letters,
                             &TextWatchCounts::unreadable, &TextWatchCounts::strangers_lost, &TextWatchCounts::requests_lost, &TextWatchCounts::seen_lost, &TextWatchCounts::dropped}) {
        seen.times.*field = Load(counts_.*field);
    }
    seen.times.seen_used = Load(counts_.seen_used);
    seen.newest_frame = NewestFrame();
    Bits given = NoBits(), drawn = NoBits();
    LookAtContents(seen, given, drawn);
    LookAtStrangers(seen, given, drawn);
    for (size_t table = 0; table < tables_.size(); ++table) {
        for (uint32_t record = 0; record < tables_[table].records; ++record) {
            if (!Has(asked_, table, record)) continue;
            ++seen.records.asked;
            ++seen.records.asked_of[size_t(tables_[table].classes[record])];
            seen.records.given += Has(given, table, record);
            seen.records.drawn += Has(drawn, table, record);
        }
    }
    std::stable_sort(seen.lines.begin(), seen.lines.end(), [](const Observed& a, const Observed& b) {
        const auto rank = [](const Observed& line) { return std::pair(!IsProblem(line.text_class), !line.Queued()); };
        return rank(a) < rank(b);
    });
    return seen;
}

uint64_t TextRequests::Presented::DrawnTexts() const {
    uint64_t all = 0;
    for (const uint64_t count : drawn) all += count;
    return all;
}

uint64_t TextRequests::Presented::DrawnProblems() const {
    uint64_t all = 0;
    for (size_t i = 0; i < drawn.size(); ++i) all += IsProblem(TextClass(i)) ? drawn[i] : 0;
    return all;
}

const char* TextRequests::Presented::OriginalLanguage() const {
    if (DrawnProblems()) return "seen";
    if (!DrawnTexts()) return "not-observed";
    if (looks_original) return "possible";
    return Drawn(TextClass::kUnknown) || times.strangers_lost || times.seen_lost || times.unreadable ? "none-identified" : "none-seen";
}

std::vector<TextWatchRequest> TextRequests::UnknownRequests() const {
    std::vector<TextWatchRequest> found;
    for (const TextWatchRequest& request : requests_) {
        if (!__atomic_load_n(&request.bytes, __ATOMIC_ACQUIRE)) continue;
        found.push_back({request.key, request.bytes, request.records, request.caller, Load(request.count), Load(request.empty), request.first_record, Load(request.last_record), LoadTimes(request.when)});
    }
    std::sort(found.begin(), found.end(), [](const TextWatchRequest& a, const TextWatchRequest& b) { return a.count > b.count; });
    return found;
}

std::vector<TextRequests::Asked> TextRequests::Ranges() const {
    std::vector<Asked> found;
    const auto add = [&](size_t table, const Bits& bits, std::string Asked::* where) {
        const uint32_t records = tables_[table].records;
        size_t in_item = kRanges;
        for (uint32_t record = 0; record < records; ++record) {
            if (!Has(bits, table, record)) continue;
            const uint32_t first = record;
            while (record + 1 < records && Has(bits, table, record + 1)) ++record;
            if (in_item == kRanges) {
                found.push_back({tables_[table].path, {}, {}});
                in_item = 0;
            }
            std::string& text = found.back().*where;
            text += (text.empty() ? "" : ",") + std::to_string(first) + (record == first ? "" : "-" + std::to_string(record));
            ++in_item;
        }
    };
    Presented unused;
    Bits given = NoBits(), drawn = NoBits();
    LookAtContents(unused, given, drawn);
    LookAtStrangers(unused, given, drawn);
    for (size_t i = 0; i < tables_.size(); ++i) {
        add(i, asked_, &Asked::asked);
        add(i, drawn, &Asked::drawn);
    }
    return found;
}

} // namespace tsr::localization
