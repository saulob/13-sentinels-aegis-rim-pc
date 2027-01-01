#include "localization/text_corpus.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>

#include <zlib.h>

#include "game_files.h"
#include "json_lite.h"

namespace tsr {
extern const EmbeddedFile kPortugueseCorpusFiles[];
extern const EmbeddedFile kPortugueseVisualFiles[];
extern const char kPortugueseCorpusFilesStamp[], kPortugueseVisualFilesStamp[];
} // namespace tsr

namespace tsr::localization {
namespace {

constexpr int64_t kFormat = 1;
constexpr uint32_t kMostFileBytes = 64u << 20;
constexpr std::string_view kLanguageFile = "language.json", kSourcesPrefix = "sources-", kOwnersFile = "owners.json";
constexpr std::string_view kStates[] = {"pending", "translated", "needs_review", "reviewed", "validated", "approved", "stale", "rejected", "blocked", "ignored", "unsupported"};
constexpr std::string_view kShownStates[] = {"translated", "needs_review", "reviewed", "validated", "approved"};
constexpr std::string_view kReviewedStates[] = {"reviewed", "validated", "approved"};

std::mutex loaded_mutex;
std::unique_ptr<const TextCorpus> loaded; // guarded by loaded_mutex
const TextCorpus* corpus_for_tests = nullptr;

struct TrophyRecord {
    std::string_view name, detail;
};
#include "localization/trophy_records.inc"
constexpr std::string_view kTrophySet = "NPWR16758_00", kGameTitle = "13 Sentinels: Aegis Rim"; // the one name of the set that stays
std::span<const EmbeddedFile> visuals_for_tests;

std::span<const EmbeddedFile> FilesOf(const EmbeddedFile* table) { // ends with a file without a name
    size_t count = 0;
    while (table[count].name) ++count;
    return {table, count};
}

std::string_view Name(std::string_view table) {
    table.remove_prefix(table.rfind('/') + 1); // npos + 1 is 0
    return table.substr(0, table.rfind('.'));
}

bool ReadEntries(const json::Value& entries, CorpusTable& texts) {
    for (const json::Member& member : entries.object) {
        CorpusText entry{member.second.StringOr("text"), member.second.StringOr("state"), {}, {}, uint8_t(member.second.NumberOr("batch"))};
        if (!member.second.IsObject() || std::find(std::begin(kStates), std::end(kStates), entry.state) == std::end(kStates)) return false;
        if (IsShownState(entry.state) && entry.text.empty()) return false;
        if (const json::Value* builds = member.second.Find("builds")) {
            for (const json::Member& build : builds->object) {
                if (!build.second.IsString() || build.second.string.empty()) return false;
                entry.builds.emplace_back(build.first, build.second.string);
            }
        }
        if (!texts.emplace(member.first, std::move(entry)).second) return false;
    }
    return true;
}

bool ReadTexts(const json::Value& root, TextCorpus& corpus) {
    const std::string table = root.StringOr("table");
    const json::Value* entries = root.Find("entries");
    if (table.empty() || !entries || !entries->IsObject() || corpus.texts.contains(table)) return false;
    CorpusTable texts;
    if (!ReadEntries(*entries, texts)) return false;
    corpus.texts.emplace(table, std::move(texts));
    return true;
}

bool ReadSources(const json::Value& root, TextCorpus& corpus) {
    const std::string language = root.StringOr("language");
    const json::Value* tables = root.Find("tables");
    if (language.empty() || !tables || !tables->IsObject() || corpus.sources.contains(language)) return false;
    auto& found = corpus.sources[language];
    for (const json::Member& table : tables->object) {
        if (!table.second.IsObject()) return false;
        for (const json::Member& link : table.second.object) {
            if (!link.second.IsString() || !found[table.first].emplace(link.first, link.second.string).second) return false;
        }
    }
    if (const json::Value* unlinked = root.Find("unlinked")) {
        for (const json::Value& id : unlinked->array) corpus.unlinked[language].insert(id.string);
    }
    const json::Value* own = root.Find("own");
    if (!own) return true;
    for (const json::Member& table : own->object) {
        if (!table.second.IsObject() || !ReadEntries(table.second, corpus.own[language][table.first])) return false;
    }
    return true;
}

// owners.json: a digit for each text of a table, in the order of the ids, or one for all of them; and why texts are kept.
bool ReadOwners(const json::Value& root, TextCorpus& corpus) {
    const json::Value *tables = root.Find("tables"), *kept = root.Find("kept");
    if (!tables || !tables->IsObject() || !kept || !kept->IsObject()) return false;
    for (const json::Member& member : tables->object) {
        const auto table = corpus.texts.find(member.first);
        const std::string& digits = member.second.string;
        if (table == corpus.texts.end() || (digits.size() != 1 && digits.size() != table->second.size())) continue; // made before the texts: nothing is told
        std::vector<CorpusTable::value_type*> texts;
        for (auto& text : table->second) texts.push_back(&text);
        std::sort(texts.begin(), texts.end(), [](const auto* a, const auto* b) { return a->first < b->first; });
        for (size_t i = 0; i < texts.size(); ++i) {
            const char digit = digits[digits.size() == 1 ? 0 : i];
            texts[i]->second.batch = digit >= '1' && digit <= '5' ? uint8_t(digit - '0') : 0;
        }
    }
    for (auto& [path, texts] : corpus.texts) {
        for (auto& [id, text] : texts) {
            if (IsKeptState(text.state)) text.kept = kept->StringOr(id);
        }
    }
    return true;
}

struct CorpusLanguage {
    bool released = false;
    std::string letters;
};

std::optional<json::Value> ReadCorpusJson(const EmbeddedFile& file) {
    const std::vector<uint8_t> bytes = CorpusFileBytes(file);
    std::optional<json::Value> root = json::Parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (!root || !root->IsObject() || root->NumberOr("format") != kFormat) return std::nullopt;
    return root;
}

CorpusLanguage ReadLanguage(const json::Value& root) { return {root.BoolOr("released"), root.StringOr("letters")}; }

const CorpusLanguage& EmbeddedLanguage() {
    static const CorpusLanguage language = [] {
        for (const EmbeddedFile& file : EmbeddedCorpusFiles()) {
            if (file.name != kLanguageFile) continue;
            const std::optional<json::Value> root = ReadCorpusJson(file);
            return root ? ReadLanguage(*root) : CorpusLanguage();
        }
        return CorpusLanguage();
    }();
    return language;
}

} // namespace

std::vector<uint8_t> CorpusFileBytes(const EmbeddedFile& file) {
    constexpr size_t kSmallestGzip = 18;
    if (file.size < 2 || file.data[0] != 0x1F || file.data[1] != 0x8B) return {file.data, file.data + file.size};
    uint32_t size = 0; // a gzip file ends with it
    if (file.size < kSmallestGzip || file.size > kMostFileBytes) return {};
    std::memcpy(&size, file.data + file.size - sizeof(size), sizeof(size));
    if (!size || size > kMostFileBytes) return {};
    std::vector<uint8_t> plain(size);
    z_stream stream{};
    if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) return {};
    stream.next_in = const_cast<Bytef*>(file.data);
    stream.avail_in = uInt(file.size);
    stream.next_out = plain.data();
    stream.avail_out = size;
    const bool whole = inflate(&stream, Z_FINISH) == Z_STREAM_END && !stream.avail_out && !stream.avail_in;
    inflateEnd(&stream);
    return whole ? plain : std::vector<uint8_t>();
}

const std::string& CorpusText::For(std::string_view build) const {
    const auto own = std::find_if(builds.begin(), builds.end(), [&](const auto& b) { return b.first == build; });
    return own == builds.end() ? text : own->second;
}

std::string TableOfVersion(std::string_view table, size_t records) { return std::string(table) + "@" + std::to_string(records); }

bool IsShownState(std::string_view state) { return std::find(std::begin(kShownStates), std::end(kShownStates), state) != std::end(kShownStates); }
bool IsReviewedState(std::string_view state) { return std::find(std::begin(kReviewedStates), std::end(kReviewedStates), state) != std::end(kReviewedStates); }
bool IsKeptState(std::string_view state) { return state == "ignored"; }

size_t TextCorpus::size() const {
    size_t count = 0;
    for (const auto& [table, entries] : texts) {
        count += size_t(std::count_if(entries.begin(), entries.end(), [](const auto& entry) { return IsShownState(entry.second.state); }));
    }
    return count;
}

TextCorpus LoadTextCorpus(std::span<const EmbeddedFile> files) {
    TextCorpus corpus;
    bool language = false;
    std::optional<json::Value> owners;
    for (const EmbeddedFile& file : files) {
        const std::string_view name = file.name;
        std::optional<json::Value> root = ReadCorpusJson(file);
        bool ok = root.has_value();
        if (ok && name == kOwnersFile) {
            owners = std::move(root); // of the texts, which may come after it
        } else if (ok && name == kLanguageFile) {
            const CorpusLanguage read = ReadLanguage(*root);
            language = true;
            corpus.released = read.released;
            corpus.letters = read.letters;
        } else if (ok) {
            ok = name.starts_with(kSourcesPrefix) ? ReadSources(*root, corpus) : ReadTexts(*root, corpus);
        }
        if (!ok) corpus.errors.emplace_back(std::string(name) + " is not a file of this corpus");
    }
    if (owners && !ReadOwners(*owners, corpus)) corpus.errors.emplace_back("owners.json is not a file of this corpus");
    if (!language) corpus.errors.emplace_back("language.json is missing");
    return corpus;
}

std::span<const EmbeddedFile> EmbeddedCorpusFiles() { return FilesOf(kPortugueseCorpusFiles); }

std::pair<std::string_view, std::string_view> EmbeddedStamps() { return {kPortugueseCorpusFilesStamp, kPortugueseVisualFilesStamp}; }

const TextCorpus& ActiveTextCorpus() {
    if (const TextCorpus* other = corpus_for_tests) return *other;
    const std::lock_guard lock(loaded_mutex);
    if (!loaded) loaded = std::make_unique<const TextCorpus>(LoadTextCorpus(EmbeddedCorpusFiles()));
    return *loaded;
}

void ReleaseTextCorpus() {
    const std::lock_guard lock(loaded_mutex);
    loaded.reset();
}

bool TextCorpusIsLoaded() {
    const std::lock_guard lock(loaded_mutex);
    return loaded != nullptr;
}

const std::string& ActiveCorpusLetters() { return corpus_for_tests ? corpus_for_tests->letters : EmbeddedLanguage().letters; }

std::span<const EmbeddedFile> ActiveVisualFiles() { return corpus_for_tests ? visuals_for_tests : FilesOf(kPortugueseVisualFiles); }

void UseCorpusForTests(const TextCorpus* corpus, std::span<const EmbeddedFile> visuals) {
    corpus_for_tests = corpus;
    visuals_for_tests = visuals;
}

std::vector<std::string> RecordIds(std::string_view table, std::span<const std::string> records) {
    std::unordered_map<std::string, size_t> seen;
    std::vector<std::string> ids;
    ids.reserve(records.size());
    for (const std::string& record : records) {
        const std::string digest = Sha256Hex(std::span(reinterpret_cast<const uint8_t*>(record.data()), record.size())).substr(0, 10);
        ids.push_back(std::string(Name(table)) + "-" + digest + "-" + std::to_string(seen[digest]++));
    }
    return ids;
}

std::string CorpusTranslation(const TextCorpus& corpus, std::string_view table, const std::string& source) {
    const auto texts = corpus.texts.find(std::string(table));
    if (texts == corpus.texts.end()) return {};
    const auto entry = texts->second.find(RecordIds(table, std::span(&source, 1)).front());
    return entry != texts->second.end() && IsShownState(entry->second.state) ? entry->second.text : std::string();
}

std::string TrophyTranslation(std::string_view set, int number, TrophyPart part, const std::string& text) {
    constexpr std::string_view kFile = "dbtrophylist.json", kTable = "fms/dbtrophylist.fms";
    static const TextCorpus names = [&] {
        const std::span<const EmbeddedFile> files = EmbeddedCorpusFiles();
        const auto file = std::find_if(files.begin(), files.end(), [&](const EmbeddedFile& one) { return one.name == kFile; });
        return file == files.end() ? TextCorpus() : LoadTextCorpus({&*file, 1});
    }();
    const TextCorpus& corpus = corpus_for_tests ? *corpus_for_tests : names;
    std::string found = CorpusTranslation(corpus, kTable, text);
    if (!found.empty() || set != kTrophySet || number < 0 || size_t(number) >= std::size(kTrophyRecords)) return found;
    const TrophyRecord& record = kTrophyRecords[number];
    const auto texts = corpus.texts.find(std::string(kTable));
    if (texts == corpus.texts.end()) return {};
    const auto entry = texts->second.find("dbtrophylist-" + std::string(part == TrophyPart::kName ? record.name : record.detail) + "-0");
    if (entry == texts->second.end()) return {};
    return IsKeptState(entry->second.state) ? std::string(kGameTitle) : IsShownState(entry->second.state) ? entry->second.text : std::string();
}

bool PortugueseBrazilOffered(const TextCorpus& corpus) {
    return corpus.released && corpus.errors.empty() && std::any_of(corpus.texts.begin(), corpus.texts.end(), [](const auto& table) {
        return std::any_of(table.second.begin(), table.second.end(), [](const auto& entry) { return IsShownState(entry.second.state); });
    });
}

bool PortugueseBrazilOffered() {
    if (corpus_for_tests) return PortugueseBrazilOffered(*corpus_for_tests);
    return EmbeddedLanguage().released && EmbeddedCorpusFiles().size() > 1;
}

} // namespace tsr::localization
