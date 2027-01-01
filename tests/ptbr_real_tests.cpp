// The Portuguese (Brazil) infrastructure on the player's own files, which are only read: the prepared games, the updates'
// packages of TSR_TEST_PACKAGES and the boot images. Texts of the game go to cache/localization, which Git ignores, and are
// never printed; a whole archive goes nowhere. A version that is not here is named as skipped.
#include "ptbr_lab.h"
#include "game_text.h"

#include <chrono>
#include <set>
#include <streambuf>

#include "announced.h"
#include "cheat_sites.h"
#include "json_lite.h"
#include "localization/picture_pack.h"
#include "ptbr_real_files.h"
#include "python_tools.h"
#include "title_facts.h"

using namespace ptbr;
using namespace real_files;

extern "C" {
uintptr_t runtime_lookup(const void*, size_t, const char*) { return 0; }
int32_t runtime_guest_errno(int error) { return error; }
int32_t* runtime_errno(void) {
    static thread_local int32_t value;
    return &value;
}
}

namespace {

// ------------------------------------------------------ 2 and 3: the tools ---

std::optional<std::vector<std::string>> TheTool(const std::vector<fs::path>& arguments) {
    const auto python = Python();
    if (!python) {
        Skip("the tools on the real files: no Python 3 (tools\\setup.ps1, or TSR_TEST_PYTHON)");
        return std::nullopt;
    }
    const char* games = std::getenv("TSR_TEST_GAMES");
    std::vector<fs::path> call{*python, "-I", "-B", Repository() / "tools" / "localization" / "ptbr.py"};
    call.insert(call.end(), arguments.begin(), arguments.end());
    call.insert(call.end(), {"--prepared", games && *games ? PathFromUtf8(games) : Repository() / "game" / "prepared", "--images", ImagesFolder(), "--updates", Updates(),
                             "--cache", SharedCache() / "pt-BR"});
    const auto [code, lines] = Run(call);
    for (const std::string& line : lines) std::printf("%s%s\n", line.starts_with("skipped:") || line.starts_with("note:") ? "" : "  ", Masked(line).c_str());
    if (std::ranges::any_of(lines, [](const std::string& line) { return line.find("no USA or European version") != std::string::npos; })) {
        Skip("the inventory: the English texts are the reference and no USA or European game is prepared");
        return std::nullopt;
    }
    CHECK(code == 0);
    if (code != 0) return std::nullopt; // what is left of an earlier run proves nothing
    return lines;
}

std::string IdentityIn(const std::vector<std::string>& lines) {
    for (const std::string& line : lines) {
        if (line.starts_with("note: inventory identity ")) return line;
    }
    return {};
}
std::string first_identity;

json::Value Report(const char* name) {
    const auto held = json::Parse(Read(Reports() / name));
    REQUIRE(held.has_value());
    return *held;
}

void WholeRun() {
    const auto lines = TheTool({"all"});
    if (!lines) return;
    first_identity = IdentityIn(*lines);
    CHECK(!first_identity.empty());
    for (const char* name : {"inventory.json", "inventory.md", "records.jsonl", "records.csv", "resources.csv", "roundtrip.json", "validation.json", "growth.json", "coverage.json", "coverage.md", "parity.json",
                             "fonts.json", "visual.json", "missing.json", "duplicates.json", "conflicts.json", "progress.json", "scripts.json", "characters.json", "quality.json", "context/BATCHES.json", "context/REVIEW.json",
                             "context/candidates.json", "telemetry.json", "telemetry.md", "report.md", "times.json", "parity.md", "storage.json", "shared.json"}) {
        const About about(name);
        CHECK(Exists(Reports() / name));
    }
    const json::Value inventory = Report("inventory.json"), manifest = Report("batches/manifest.json");
    CHECK(inventory.NumberOr("records") > 0 && inventory.NumberOr("files_examined") > 0 && manifest.NumberOr("total") > 0);
    std::set<std::string> read;
    for (const json::Value& key : inventory.Find("builds_read")->array) read.insert(key.string);
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build);
        const About about(key);
        CHECK(IsReadable(build) == read.contains(key));
    }
}

void FromTheCache() {
    if (first_identity.empty()) return Skip("the second run: the first one did not end, or did not run");
    const auto start = std::chrono::steady_clock::now();
    const auto lines = TheTool({"inventory"});
    if (!lines) return;
    CHECK(IdentityIn(*lines) == first_identity);
    CHECK(std::ranges::none_of(*lines, [](const std::string& line) { return line.find(" read in ") != std::string::npos && !line.ends_with("from the cache"); }));
    std::printf("note: the inventory from the cache took %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
}

// ------------------------------------------ 7 to 10: what the reports say ---

bool ReportsAreHere() {
    if (!first_identity.empty()) return true;
    Skip("the reports: the whole run did not end, or did not run");
    return false;
}
int64_t SumOf(const json::Value& counts) {
    int64_t sum = 0;
    for (const json::Member& count : counts.object) sum += count.second.number;
    return sum;
}

// The updates' scripts with a chance wait, which could not be read before; the same ones in Europe and in Japan.
constexpr size_t kChanceWaitScripts = 57;
constexpr std::string_view kWithChanceWaits[] = {"CUSA19620-1.01 english", "CUSA10602-1.03 japanese", "CUSA10602-1.04 japanese"};

void EveryScript() {
    if (!ReportsAreHere()) return;
    const json::Value report = Report("scripts.json");
    CHECK(report.Find("unread")->array.empty());
    std::map<std::string, std::set<std::string>> waiting, all;
    for (const json::Member& version : report.Find("scripts")->object) {
        for (const json::Member& script : version.second.object) {
            const About about(version.first + " " + script.first);
            CHECK(script.second.array.size() == 2 && script.second.array[0].number > 0);
            all[version.first].insert(script.first);
            if (script.second.array.size() == 2 && script.second.array[1].number > 0) waiting[version.first].insert(script.first);
        }
    }
    std::set<std::string> known;
    for (const std::string_view version : kWithChanceWaits) {
        const std::string where(version);
        if (!all.contains(where)) {
            Skip("the scripts of " + where + ": its texts are not here");
            continue;
        }
        const About about(where);
        CHECK(waiting[where].size() == kChanceWaitScripts && (known.empty() || waiting[where] == known));
        known = waiting[where];
    }
    for (const auto& [where, scripts] : all) {
        const auto here = std::ranges::count_if(known, [&](const std::string& script) { return scripts.contains(script); });
        std::printf("note: %s: %zu scripts read to their end, %td of the %zu named before, %zu with a chance wait\n", where.c_str(), scripts.size(), here, known.size(), waiting[where].size());
    }
}

void FiveBatches() {
    if (!ReportsAreHere()) return;
    const json::Value total = Report("context/BATCHES.json"), inventory = Report("inventory.json"), manifest = Report("batches/manifest.json");
    const std::vector<json::Value>& batches = total.Find("batches")->array;
    CHECK(batches.size() == 5);
    int64_t records = 0, words = 0, units = 0;
    std::set<std::string> protagonists;
    for (size_t i = 0; i < batches.size(); ++i) {
        const About about(batches[i].StringOr("id"));
        CHECK(batches[i].StringOr("id") == "PTBR-T0" + std::to_string(i + 1) && batches[i].NumberOr("records") > 0);
        records += batches[i].NumberOr("records");
        words += batches[i].NumberOr("words");
        units += batches[i].NumberOr("units");
        for (const json::Value& name : batches[i].Find("protagonists")->array) CHECK(protagonists.insert(name.string).second);
        std::printf("note: %s: %lld records, %lld words, %lld units, about %lld tokens in and %lld out\n", batches[i].StringOr("id").c_str(), (long long)(batches[i].NumberOr("records")),
                    (long long)(batches[i].NumberOr("words")), (long long)(batches[i].NumberOr("units")), (long long)(batches[i].NumberOr("estimated_input_tokens")),
                    (long long)(batches[i].NumberOr("estimated_output_tokens")));
    }
    CHECK(protagonists.size() == 13);
    CHECK(records == inventory.NumberOr("records") && words == inventory.NumberOr("words") && units == manifest.NumberOr("total"));
}

void TextsOfOtherRegions() {
    if (!ReportsAreHere()) return;
    const json::Value report = Report("parity.json");
    const std::vector<json::Value>& tables = report.Find("tables")->array;
    CHECK(!tables.empty());
    for (const json::Value& row : tables) {
        const About about(row.StringOr("build") + " " + row.StringOr("language") + " " + row.StringOr("table"));
        CHECK(SumOf(*row.Find("how")) == row.NumberOr("texts") && row.NumberOr("linked") <= row.NumberOr("texts"));
    }
    for (const json::Member& version : report.Find("now")->object) {
        const json::Value* before = report.Find("before")->Find(version.first);
        std::printf("note: %s: %lld of %lld texts linked, %lld before; %lld ambiguous or conflicting, %lld before\n", version.first.c_str(), (long long)(version.second.NumberOr("linked")),
                    (long long)(version.second.NumberOr("texts")), (long long)(before ? before->NumberOr("linked") : 0),
                    (long long)(version.second.NumberOr("conflicting") + version.second.NumberOr("ambiguous")), (long long)(before ? before->NumberOr("disputed") : 0));
    }
}

void WhoSpeaks() {
    if (!ReportsAreHere()) return;
    const json::Value report = Report("characters.json");
    const int64_t texts = report.NumberOr("texts");
    CHECK(texts > 0 && SumOf(*report.Find("confidence")) == texts && SumOf(*report.Find("person")) == texts && SumOf(*report.Find("by")) == texts);
    CHECK(SumOf(*report.Find("unknown_by_event")) == report.Find("person")->NumberOr("unknown"));
    for (const json::Member& count : report.Find("confidence")->object) std::printf("note: speakers %s: %lld of %lld\n", count.first.c_str(), (long long)(count.second.number), (long long)texts);
}

// -------------------------------------------------------------- 4: letters ---

// Every translated text with the widths of a real font: no letter is lost, wherever the game breaks the lines.
void EveryTextIsShown(const std::string& build, const std::string& language, std::span<const uint8_t> letters, std::span<const uint8_t> marks) {
    static const TextCorpus corpus = LoadTextCorpus(EmbeddedCorpusFiles());
    const auto width = [&](uint32_t code) {
        const bool latin = code <= 0xFF, mark = code >= 0x2000 && code < 0x2100;
        if (latin) return code == ' ' || HasLetter(letters, code) ? int(letters[code * mods::kGlyphRecordSize + 2]) : -1;
        return mark && !marks.empty() ? int(marks[(code & 0xFF) * mods::kGlyphRecordSize + 2]) : 48;
    };
    size_t wrong = 0;
    const auto look = [&](const auto& tables) {
        for (const auto& [table, entries] : tables) {
            for (const auto& [id, entry] : entries) {
                const std::string text = entry.For(build), lost = game_text::WhatIsLost(text, game_text::LayOut(text, width, 760));
                if (lost.empty() || ++wrong > 5) continue;
                const About about(id + ": " + lost);
                CHECK(lost.empty());
            }
        }
    };
    look(corpus.texts);
    if (const auto own = corpus.own.find(language); own != corpus.own.end()) look(own->second);
    CHECK(corpus.size() > 28000 && wrong == 0);
}

void RealLetters() {
    std::map<std::string, std::string> tools; // build, language and texture: the SHA-256 the tools reached
    if (!first_identity.empty() || TheTool({"fonts"})) {
        const json::Value report = Report("fonts.json");
        for (const json::Value& row : report.Find("fonts")->array) tools[row.StringOr("build") + " " + row.StringOr("language") + " other/" + row.StringOr("font") + ".ftx"] = row.StringOr("texture_sha256");
    }
    const std::set<uint32_t> letters = LettersOf(kBrazilian);
    CHECK(letters.size() == 29);
    for (const GameBuild& build : SupportedBuilds()) {
        const auto boot = BootOf(build);
        if (!boot) {
            Skip("the letters of " + BuildKey(build) + ": no boot image in cache/test-images");
            continue;
        }
        for (const TextLanguage& language : build.text_languages) {
            if (std::ranges::find(kReplaced, std::string_view(language.key)) == std::end(kReplaced)) continue;
            const std::string where = BuildKey(build) + " " + std::string(language.key);
            Each(where, [&] {
            const std::vector<FontPlace> places = FontPlacesOf(build, language.key);
            bool read = false;
            CHECK(places.size() == (std::string_view(build.title_id).starts_with("CUSA196") ? 3u : 2u));
            for (const FontPlace& place : places) {
                const About font(place.texture);
                REQUIRE(place.address + mods::kGlyphPageSize <= boot->size);
                const std::span<const uint8_t> page = std::span(boot->bytes).subspan(size_t(place.address), mods::kGlyphPageSize);
                CHECK(Sha256Hex(page) == place.page_sha256);
                const std::span<const uint8_t> marks = place.geometry.punctuation && place.address + place.geometry.punctuation + mods::kGlyphPageSize <= boot->size
                                                           ? std::span(boot->bytes).subspan(size_t(place.address + place.geometry.punctuation), mods::kGlyphPageSize)
                                                           : std::span<const uint8_t>();
                if (std::ranges::all_of(letters, [&](uint32_t code) { return HasLetter(page, code); })) continue;
                const FoundFile texture = FileOf(build, place.texture, language.key);
                if (texture.bytes.empty()) {
                    Skip(where + " " + place.texture + ": " + texture.why);
                    continue;
                }
                std::string why;
                const auto made = ComposeLetters(texture.bytes, page, letters, place.geometry, why);
                CHECK(made.has_value());
                if (!made) continue;
                std::vector<uint8_t> written(page.begin(), page.end());
                for (const auto& [code, record] : made->records) std::ranges::copy(record, written.begin() + code * mods::kGlyphRecordSize);
                CHECK(std::ranges::all_of(letters, [&](uint32_t code) { return HasLetter(written, code); }));
                if (!std::exchange(read, true)) EveryTextIsShown(BuildKey(build), std::string(language.key), written, marks);
                const auto theirs = tools.find(where + " " + place.texture);
                if (theirs == tools.end()) Skip("the tools' letters of " + where + " " + place.texture);
                else CHECK(Sha256(Text(made->texture)) == theirs->second);
            }
            });
        }
    }
}

// ------------------------------------------------- 5: a start on a real game ---

// An archive as the running game reads it, a part at a time.
class GuestStream : public std::streambuf {
public:
    explicit GuestStream(const std::string& name) : fd_(int(runtime_file_open(("/app0/" + name).c_str(), 0, 0))) {
        if (fd_ < 0) throw std::runtime_error(name + " cannot be opened");
        size_ = runtime_file_lseek(fd_, 0, SEEK_END);
    }
    ~GuestStream() override { runtime_file_close(fd_); }
    std::string Part(uint64_t offset, uint64_t size) const {
        std::string bytes(size_t(size), '\0');
        return runtime_file_pread(fd_, bytes.data(), size, int64_t(offset)) == int64_t(size) ? bytes : std::string();
    }

protected:
    int_type underflow() override {
        at_ += egptr() - eback();
        const int64_t got = runtime_file_pread(fd_, buffer_.data(), buffer_.size(), at_);
        setg(buffer_.data(), buffer_.data(), buffer_.data() + std::max<int64_t>(got, 0));
        return got > 0 ? traits_type::to_int_type(buffer_[0]) : traits_type::eof();
    }
    pos_type seekoff(off_type offset, std::ios_base::seekdir from, std::ios_base::openmode) override {
        const int64_t base = from == std::ios_base::beg ? 0 : from == std::ios_base::end ? size_ : at_ + (gptr() - eback());
        return seekpos(base + offset, std::ios_base::in);
    }
    pos_type seekpos(pos_type to, std::ios_base::openmode) override {
        if (int64_t(to) < 0 || int64_t(to) > size_) return pos_type(off_type(-1));
        at_ = int64_t(to);
        setg(buffer_.data(), buffer_.data(), buffer_.data());
        return to;
    }

private:
    int fd_;
    int64_t size_ = 0, at_ = 0; // at_: of the buffer's first byte
    std::vector<char> buffer_ = std::vector<char>(1u << 16);
};

struct GuestArchive {
    explicit GuestArchive(const std::string& name) : bytes(name) {
        std::istream in(&bytes);
        if (!archive.OpenStream(in)) throw std::runtime_error(name + " is no archive any more");
    }
    std::string Entry(const CpkEntry& entry) const { return Text(CpkArchive::Decode(entry, Bytes(bytes.Part(entry.offset, entry.size)))); }
    GuestStream bytes;
    CpkArchive archive;
};

using Tables = std::map<std::string, std::vector<std::string>>;

// The English ids of a language's texts, as the tools linked them; nothing without their report.
std::map<std::string, std::map<std::string, std::string>> Links(const std::string& language) {
    std::map<std::string, std::map<std::string, std::string>> links;
    const fs::path file = Reports() / "sources" / ("sources-" + language + ".json");
    if (!Exists(file)) return links;
    const auto held = json::Parse(Read(file));
    if (!held || !held->Find("tables")) return links;
    for (const json::Member& table : held->Find("tables")->object) {
        for (const json::Member& link : table.second.object) links[table.first][link.first] = link.second.string;
    }
    return links;
}

// Three texts of every table are replaced; `expected` becomes what the game has to show.
Corpus Sentinels(const std::string& language, Tables& expected, size_t& replaced) {
    Corpus corpus;
    const auto links = Links(language);
    for (auto& [table, texts] : expected) {
        const std::vector<std::string> ids = RecordIds(table, texts);
        int chosen = 0;
        for (size_t i = 0; i < texts.size() && chosen < 3; ++i) {
            if (texts[i].empty() || texts[i].find_first_of("%@") != std::string::npos || texts[i].find("##(") != std::string::npos) continue; // these hold values
            std::string english = ids[i];
            if (language != "english") {
                const auto held = links.find(table);
                if (held == links.end() || !held->second.contains(ids[i])) continue;
                english = held->second.at(ids[i]);
                corpus.sources[language][table][ids[i]] = english;
            }
            // Japan 1.00 has texts of the story table in tables of its own, some in several.
            auto& home = corpus.texts["fms/" + english.substr(0, english.find('-')) + ".fms"];
            const auto [entry, fresh] = home.try_emplace(english);
            if (fresh) entry->second = {"AÇÃO, proteção e destruição número " + std::to_string(home.size()) + ": não há informações disponíveis", "translated", {}};
            texts[i] = entry->second.text;
            ++chosen;
            ++replaced;
        }
    }
    return corpus;
}

struct Range {
    std::string archive;
    uint64_t offset, size;
};
std::vector<Range> covered;
const virtual_archive::Folder* made_folder = nullptr; // of the start that runs, when the version is not installed
int LayAndRemember(const char* guest, uint64_t length, const RuntimeFilePatch* patches, size_t count) {
    const std::string name = fs::path(guest).filename().string();
    for (size_t i = 0; i < count; ++i) covered.push_back({name, patches[i].offset, patches[i].size});
    return made_folder ? made_folder->Lay(name, length, patches, count) : runtime_file_overlay(guest, length, patches, count);
}
// The archives the port left alone are read from their parts as well.
void LayTheRest() {
    for (const auto& [name, archive] : made_folder->archives()) {
        if (std::ranges::none_of(covered, [&](const Range& range) { return range.archive == name; })) REQUIRE(made_folder->Lay(name, archive->length, nullptr, 0) == 0);
    }
}

std::string DatesOf(const fs::path& app0) {
    std::string dates;
    for (const fs::directory_entry& entry : fs::directory_iterator(app0)) {
        if (entry.is_regular_file()) dates += Utf8(entry.path().filename()) + " " + std::to_string(entry.file_size()) + " " + std::to_string((long long)(entry.last_write_time().time_since_epoch().count())) + "\n";
    }
    return dates;
}

// The program's own translation in place of the made-up one, chosen as the port chooses it: `expected` becomes what the
// game has to show with it.
TextCorpus FirstBatch(const std::string& language, const std::string& key, Tables& expected, size_t& replaced) {
    TextCorpus corpus = LoadTextCorpus(EmbeddedCorpusFiles());
    const auto held = corpus.sources.find(language);
    for (auto& [path, texts] : expected) {
        const auto own = corpus.texts.find(path);
        const CorpusTable* alone = nullptr; // the texts only this edition has
        const std::unordered_map<std::string, std::string>* here = nullptr;
        if (const auto language_own = corpus.own.find(language); language_own != corpus.own.end()) {
            if (const auto found = language_own->second.find(path); found != language_own->second.end()) alone = &found->second;
        }
        if (language != "english" && held != corpus.sources.end()) {
            if (const auto found = held->second.find(path + "@" + std::to_string(texts.size())); found != held->second.end()) here = &found->second;
        }
        const CorpusTable* home = own == corpus.texts.end() ? nullptr : &own->second;
        const std::unordered_map<std::string, std::string>* links = nullptr;
        if (language != "english" && held != corpus.sources.end()) {
            if (const auto found = held->second.find(path); found != held->second.end()) links = &found->second;
        }
        // A table of Japan's first version may borrow the texts of another one.
        for (const auto& [name, table] : corpus.texts) {
            if (home || !links) break;
            if (std::ranges::any_of(*links, [&](const auto& link) { return table.contains(link.second); })) home = &table;
        }
        static const CorpusTable none;
        if (!home && alone) home = &none;
        if (!home) continue;
        const std::vector<std::string> ids = RecordIds(path, texts);
        for (size_t i = 0; i < texts.size(); ++i) {
            if (texts[i].empty()) continue;
            const CorpusText* entry = nullptr;
            if (alone && alone->contains(ids[i])) {
                entry = &alone->at(ids[i]);
            } else {
                std::string english = ids[i];
                if (language != "english") {
                    const auto* const from = here && here->contains(ids[i]) ? here : links;
                    if (!from || !from->contains(ids[i])) continue;
                    english = from->at(ids[i]);
                }
                if (const auto found = home->find(english); found != home->end()) entry = &found->second;
            }
            if (!entry || !IsShownState(entry->state)) continue;
            texts[i] = Composed(entry->For(key));
            ++replaced;
        }
    }
    return corpus;
}

std::map<std::string, PicturePack> RedrawnPictures(std::span<const EmbeddedFile> files) {
    std::map<std::string, PicturePack> packs;
    for (const EmbeddedFile& file : files) {
        std::optional<PicturePack> pack = ParsePicturePack({file.data, file.size});
        CHECK(pack.has_value());
        if (pack) packs.emplace(pack->path, std::move(*pack));
    }
    CHECK(packs.size() == files.size());
    return packs;
}

// The tables a session watches are those of the version's archives, the battles' empty ones among them, with every text of
// the translation known as such. Two of Japan's first version have the same head, so a few texts are told as unknown.
void TablesAreWatched(const std::string& key, size_t prepared, bool installed) {
    const TextRequests* const requests = SessionLog() ? SessionLog()->requests() : nullptr;
    REQUIRE(requests != nullptr);
    const TextWatchList& list = *requests->list();
    for (size_t i = 0; i < list.count; ++i) {
        for (uint32_t record = 0; record < list.tables[i].records; ++record) list.tables[i].asked[record / 64] |= uint64_t(1) << record % 64;
    }
    const auto from = std::chrono::steady_clock::now();
    const TextRequests::Counts asked = requests->Look().records;
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from).count();
    const uint64_t translated = asked.Asked(TextClass::kTranslated), unknown = asked.Asked(TextClass::kUnknown);
    uint64_t kept = 0;
    for (size_t i = 0; i < size_t(TextClass::kCount); ++i) kept += IsKeptClass(TextClass(i)) ? asked.Asked(TextClass(i)) : 0;
    CHECK(translated <= prepared && translated + unknown + 50 >= prepared && !asked.Asked(TextClass::kFallback) && !asked.Asked(TextClass::kRefused));
    CHECK(!requests->list()->counts->seen_used && requests->memory() < 5u << 20 && requests->most_memory() < 8u << 20);
    // The tables of the versions' own that no screen reads stay as they are; in the others no Japanese or Chinese name is left.
    static const std::set<std::string> kNoScreen = {"fms/dramaname.fms", "fms/unitname.fms", "fms/battlestagename.fms", "fms/battlestagetime.fms", "fms/battlecustumdescript.fms", "fms/battlecustumname.fms", "fms/buffname.fms",
                                                    "fms/chartname.fms", "fms/chartexp.fms", "fms/shotname.fms", "fms/skillname.fms", "fms/battlerankhelp.fms", "fms/battlerankname.fms", "fms/battlebonushelp.fms", "fms/saveplacelist.fms"};
    const TextRequests::Presented looked = requests->Look();
    size_t named = 0, owned = 0, foreign = 0;
    for (const TextRequests::Observed& line : looked.lines) {
        named += line.text_class == TextClass::kProperName;
        owned += IsKeptClass(line.text_class) && (line.batch != 0 || line.text_class == TextClass::kSymbol);
        const bool of_screens = (line.table.starts_with("fms/") || line.table == "roundscript/miura00_15.fms") && line.table.find_first_of("|+") == std::string::npos && !kNoScreen.contains(line.table) && !(line.table == "fms/cloudthink.fms" && (key.find("japanese") == std::string::npos || line.index >= 2600)); // from 1300 on they are the makers' tests
        if (line.text_class == TextClass::kUntranslated && of_screens) ++foreign, std::printf("left: %s %s %u\n", line.table.c_str(), line.id.c_str(), line.index);
    }
    CHECK(!foreign && owned == kept && (key.find("english") == std::string::npos || named > 100));
    std::set<std::string> folders;
    for (const TextRequests::Asked& table : requests->Ranges()) folders.insert(table.path.substr(0, table.path.find('/')));
    CHECK(folders.contains("fms") && (!installed || folders.contains("battlestagedata")));
    std::printf("note: %s: %zu tables watched, %zu with the head of another one; %llu texts translated, %llu kept, %llu without a translation, %llu empty, %llu of alike tables; %zu KB, a report in %lld ms\n", key.c_str(), list.count,
                requests->alike(), (unsigned long long)translated, (unsigned long long)kept, (unsigned long long)asked.Asked(TextClass::kUntranslated),
                (unsigned long long)asked.Asked(TextClass::kEmpty), (unsigned long long)unknown, requests->most_memory() >> 10, (long long)took);
}

void StartOn(const GameBuild& build, const TextLanguage& language, bool first_batch = false) {
    const std::string key = BuildKey(build);
    const TempFolder temp;
    const std::optional<Playable> playable = Play(build, temp.path());
    REQUIRE(playable.has_value());
    const fs::path& app0 = playable->app0;
    LanguageArchives game;
    std::string error;
    REQUIRE(game.Open(app0, build, language, &error));
    Tables expected;
    for (const LanguageArchive& archive : game.archives()) {
        for (const CpkEntry& entry : archive.original.entries()) {
            const std::string path = Lower(entry.path);
            if (!(path.starts_with("fms/") || path.starts_with("battlescript/") || (first_batch && path.starts_with("roundscript/"))) || !path.ends_with(".fms")) continue;
            const LanguageArchives::Entry own = game.Find(path);
            if (auto records = ParseTextTable(own.archive->original.Read(*own.entry), nullptr)) expected[path] = std::move(*records);
        }
    }
    REQUIRE(!expected.empty());
    const Tables original = expected;
    size_t replaced = 0;
    const TextCorpus loaded = first_batch ? FirstBatch(std::string(language.key), key, expected, replaced)
                                          : Sentinels(std::string(language.key), expected, replaced).Load();
    // Each edition shows the whole translation: at least what the shortest one, the first Japanese version, has.
    if (first_batch) CHECK(replaced > 28000);
    if (!replaced) return Skip(key + " in " + std::string(language.key) + (first_batch ? ": none of these tables has a translation" : ": the tools' links are not here"));

    const fs::path image_dir = ImagesFolder() / key;
    auto boot = BootOf(build);
    if (!boot || !Exists(image_dir / "image.json")) return Skip(key + ": no boot image in cache/test-images");
    const std::string before = DatesOf(app0), ini = Utf8(temp.path() / "user" / "tsr.ini"), root = Utf8(app0), images = Utf8(image_dir);
    fs::create_directories(temp.path() / "user");
    struct Restore {
        ~Restore() {
            runtime_file_clear_overlays();
            EndSessionLog();
            UseCorpusForTests(nullptr);
            made_folder = nullptr;
        }
    } restore;
    made_folder = playable->made.get();
    REQUIRE(loaded.errors.empty());
    const std::span<const EmbeddedFile> visuals = first_batch ? ActiveVisualFiles() : std::span<const EmbeddedFile>();
    const std::map<std::string, PicturePack> pictures = RedrawnPictures(visuals);
    size_t drawn = 0, in_the_package = 0;
    UseCorpusForTests(&loaded, visuals);
    REQUIRE(LauncherSettings(temp.path() / "user" / "tsr.ini").SaveNow({{kTextLanguageKey, "portuguese_brazil"}, {kReplacedLanguageKey, std::string(language.key)}}));
    runtime_file_configure(root.c_str(), Utf8(temp.path() / "user").c_str());
    covered.clear();
    std::string log;
    {
        Printed printed(temp.path() / "start.log");
        const TsrModsStart start{ini.c_str(), root.c_str(), images.c_str(), boot->bytes.data(), size_t(boot->size), LayAndRemember, runtime_file_clear_overlays};
        tsr_mods_start(&start);
        tsr_ptbr_report();
        log = printed.End();
    }
    if (made_folder) LayTheRest();
    const std::vector<std::string> summary = LinesOf(log, "PTBR SUMMARY");
    const About about("the start", [&] {
        std::string shown;
        for (const std::string& line : LinesOf(log, "PTBR")) shown += line + "\n";
        return shown;
    });
    REQUIRE(summary.size() == 1);
    CHECK(FieldOf(summary[0], "PreparedRecords") == std::to_string(replaced) && FieldOf(summary[0], "RejectedRecords") == "0" && FieldOf(summary[0], "Fallbacks") == "0");
    CHECK(LinesOf(log, "PTBR_OVERLAY_READY").size() == 1 && !covered.empty());
    CHECK(FieldOf(summary[0], "NativeSlot") == std::string(language.key));
    if (first_batch) {
        const auto count = [&](const char* name) { return std::stoull(FieldOf(summary[0], name)); };
        CHECK(FieldOf(summary[0], "UnlinkedRecords") == "0" && FieldOf(summary[0], "HeldRecords") == "0" && FieldOf(summary[0], "MissingGlyphs") == "0");
        CHECK(count("KeptRecords") + count("PendingRecords") == count("MissingRecords") && count("MissingRecords") + replaced == count("SourceRecords"));
        // Japan's thought table has 15 lone asterisks and 129 tests of its makers, which TablesAreWatched knows; no other text waits.
        CHECK(count("PendingRecords") == (language.key == "japanese" ? 144 : 0));
        // With each version's own letters: nothing leaves the boxes the game's code gives, nor the widest official text.
        CHECK(LinesOf(log, "PTBR_TEXT_OVERFLOW").empty() && LinesOf(log, "PTBR_TEXT_CLIPPED").empty());
        TablesAreWatched(key + " in " + std::string(language.key), replaced, !playable->made);
        std::printf("note: %s in %s: %zu texts shown, %llu kept as they are, %llu of later batches\n", key.c_str(), std::string(language.key).c_str(), replaced, count("KeptRecords"), count("PendingRecords"));
    }

    Tables seen;
    size_t compared = 0;
    for (const LanguageArchive& own : game.archives()) {
        const GuestArchive guest(own.name);
        CHECK(guest.archive.entries().size() == own.original.entries().size());
        for (size_t i = 0; i < own.original.entries().size(); ++i) {
            const CpkEntry& entry = own.original.entries()[i];
            const std::string path = Lower(entry.path);
            const CpkEntry* now = guest.archive.Find(entry.path);
            REQUIRE(now != nullptr);
            if (original.contains(path)) {
                const auto records = ParseTextTable(Bytes(guest.Entry(*now)), nullptr);
                CHECK(records.has_value());
                if (records) seen[path] = *records; // a later archive wins, as in the game
                continue;
            }
            if (const auto picture = pictures.find(path); picture != pictures.end()) {
                if (game.Find(path).archive != &own) continue; // a later archive's is the one the game reads
                if (playable->made && !playable->made->archives().at(own.name)->Covers(entry.offset, entry.size)) {
                    ++in_the_package; // an update that is not installed: its picture was not taken out
                    continue;
                }
                const About which(path);
                const bool xbox = std::ranges::any_of(own.patched, [&](const std::string& patched) { return Lower(patched) == path; });
                std::vector<uint8_t> expected_picture = own.original.Read(entry);
                CHECK(RedrawPicture(picture->second, xbox ? PictureIcons::kXbox : PictureIcons::kOwn, expected_picture));
                CHECK(guest.Entry(*now) == Text(expected_picture));
                ++drawn;
                continue;
            }
            // Fonts get new letters, and controller icons on the disk move the entries they rewrote.
            if (path.starts_with("other/font") || std::ranges::any_of(own.patched, [&](const std::string& patched) { return Lower(patched) == path; })) continue;
            CHECK(now->offset == entry.offset && now->size == entry.size && std::ranges::none_of(covered, [&](const Range& range) {
                return range.archive == own.name && range.offset < entry.offset + entry.size && entry.offset < range.offset + range.size;
            }));
            if (IsSampled(i, own.original.entries().size(), entry.size)) {
                CHECK(guest.Entry(*now) == Text(own.original.Read(entry)));
                ++compared;
            }
        }
    }
    for (const auto& [table, texts] : expected) {
        const About which(table);
        CHECK(seen[table] == texts);
    }
    CHECK(drawn + in_the_package == pictures.size() && FieldOf(summary[0], "VisualReplacements") == std::to_string(pictures.size()));
    if (first_batch) std::printf("note: %s in %s: %zu redrawn pictures compared, %zu left in the update's package\n", key.c_str(), std::string(language.key).c_str(), drawn, in_the_package);
    CHECK(compared > 20 && DatesOf(app0) == before);
    for (const FontPlace& place : FontPlacesOf(build, language.key)) {
        const std::span<const uint8_t> page = std::span<const uint8_t>(boot->bytes).subspan(size_t(place.address), mods::kGlyphPageSize);
        for (const uint32_t code : LettersOf(kBrazilian)) CHECK(HasLetter(page, code));
    }
    CodeSurvey cheats{}; // the letters go into the image: the code the cheats need is as it was
    cheat_sites_survey(boot->bytes.data(), boot->size, &cheats);
    CHECK(cheats.validated && !cheats.problem[0]);
    // What only the update's package has is compared by PicturesOfUpdates, out of TSR_TEST_PACKAGES.
    const char* const packages = std::getenv("TSR_TEST_PACKAGES");
    if (first_batch && (!in_the_package || (packages && *packages))) std::printf("coverage: Portuguese (Brazil) in place of %s: texts, pictures and letters | %s\n", std::string(language.key).c_str(), key.c_str());
    std::printf("note: %s in %s: %zu texts in %zu tables, prepared in %s ms with %s bytes\n", key.c_str(), std::string(language.key).c_str(), replaced, loaded.texts.size(),
                FieldOf(summary[0], "PreparationTimeMs").c_str(), FieldOf(summary[0], "MemoryBytes").c_str());
}

void StartOnRealGames() {
    for (const GameBuild& build : SupportedBuilds()) {
        if (!IsReadable(build)) {
            Skip("a start of " + BuildKey(build) + ": neither installed nor taken from its package");
            continue;
        }
        for (const std::string_view language : kReplaced) {
            const TextLanguage* held = LanguageNamed(build, language);
            if (!held) continue;
            Each(BuildKey(build) + " in " + std::string(language), [&] { StartOn(build, *held); });
        }
    }
}

#ifdef TSR_PTBR_FIRST_BATCH // its own program: the other one does not repeat it
void FirstBatchOnRealGames() {
    for (const GameBuild& build : SupportedBuilds()) {
        if (!IsReadable(build)) {
            Skip("the translated batches on " + BuildKey(build) + ": neither installed nor taken from its package");
            continue;
        }
        for (const std::string_view language : kReplaced) {
            const TextLanguage* held = LanguageNamed(build, language);
            if (!held) continue;
            Each("the translated batches on " + BuildKey(build) + " in " + std::string(language), [&] { StartOn(build, *held, true); });
        }
    }
}

bool IsTitleOf(const TextLanguage& language, const std::vector<uint8_t>& texture) {
    const std::string art = TitleTextureFacts(texture).back();
    return art.find("the art of " + std::string(language.key) + " fits") != std::string::npos && art.find("ptbr-") == std::string::npos;
}

// The game started in each of its own languages, with the translation in the program and not chosen: no archive is laid
// over, no byte of the code or of a file changes, and the title's art is taken for that language's.
void OfficialLanguageStays(const GameBuild& build) {
    const TempFolder temp;
    const std::optional<Playable> playable = Play(build, temp.path());
    REQUIRE(playable.has_value());
    auto boot = BootOf(build);
    if (!boot) return Skip(BuildKey(build) + ": no boot image in cache/test-images");
    const std::vector<uint8_t> code(boot->bytes.begin(), boot->bytes.end());
    const std::string before = DatesOf(playable->app0), ini = Utf8(temp.path() / "user" / "tsr.ini"), root = Utf8(playable->app0), images = Utf8(ImagesFolder() / BuildKey(build));
    fs::create_directories(temp.path() / "user");
    for (const TextLanguage& language : build.text_languages) {
        const About about{std::string(language.key)};
        REQUIRE(LauncherSettings(temp.path() / "user" / "tsr.ini").SaveNow({{kTextLanguageKey, std::string(language.key)}}));
        covered.clear();
        Printed printed(temp.path() / "start.log");
        const TsrModsStart start{ini.c_str(), root.c_str(), images.c_str(), boot->bytes.data(), size_t(boot->size), LayAndRemember, runtime_file_clear_overlays};
        const int told = tsr_mods_start(&start);
        const std::string log = printed.End();
        CHECK(told == -1 && covered.empty() && !SessionLog() && !tsr_ptbr_texts() && LinesOf(log, "PTBR").empty());
        CHECK(std::equal(code.begin(), code.end(), boot->bytes.begin(), boot->bytes.end()));
        std::printf("coverage: Official %s: nothing of the translation in it | %s\n", std::string(language.key).c_str(), BuildKey(build).c_str());
        if (playable->made) continue; // an update that is not installed: its other languages were not taken out
        LanguageArchives game;
        std::string error;
        if (!game.Open(playable->app0, build, language, &error)) {
            Skip(BuildKey(build) + " in " + std::string(language.key) + ": " + error);
            continue;
        }
        const LanguageArchives::Entry title = game.Find("gui/title.ftx");
        REQUIRE(bool(title));
        CHECK(IsTitleOf(language, title.archive->original.Read(*title.entry)));
    }
    CHECK(DatesOf(playable->app0) == before);
}
void OfficialLanguagesStay() {
    CHECK(PortugueseBrazilOffered());
    for (const GameBuild& build : SupportedBuilds()) {
        if (IsReadable(build)) Each("the official languages of " + BuildKey(build), [&] { OfficialLanguageStays(build); });
        else Skip("the official languages of " + BuildKey(build) + ": neither installed nor taken from its package");
    }
}

// Whether the game reads an archive, named as in EachFileOfUpdates, while it is in Portuguese.
bool IsReadInPortuguese(const std::string& archive) {
    for (const GameBuild& build : SupportedBuilds()) {
        for (const std::string_view language : kReplaced) {
            const TextLanguage* held = LanguageNamed(build, language);
            if (!held) continue;
            for (const std::string& name : LanguageArchiveNames(build, *held)) {
                if (archive == BuildKey(build) + "/" + name) return true;
            }
        }
    }
    return false;
}

// The pictures an update brings are other files than the base game's, and are redrawn as well. They stay in the packages, so the
// start on the real games does not read them. The official French, German, Italian and Spanish ones are refused and stay.
void PicturesOfUpdates() {
    const std::map<std::string, PicturePack> pictures = RedrawnPictures(ActiveVisualFiles());
    size_t drawn = 0, left = 0;
    const size_t archives = EachFileOfUpdates([&](const std::string& path) { return pictures.contains(path); },
                                              [&](const std::string& archive, const std::string& path, const std::vector<uint8_t>& bytes) {
        const About about(archive + ": " + path);
        const PicturePack& pack = pictures.at(path);
        std::vector<uint8_t> redrawn = bytes;
        const uint32_t crc = Crc32(bytes);
        const bool known = std::ranges::any_of(pack.targets, [&](const auto& target) { return target.crc_before == crc; });
        if (!known && !IsReadInPortuguese(archive)) {
            CHECK(!bytes.empty() && !RedrawPicture(pack, PictureIcons::kOwn, redrawn) && !RedrawPicture(pack, PictureIcons::kXbox, redrawn) && redrawn == bytes);
            ++left;
            return;
        }
        CHECK(!bytes.empty() && RedrawPicture(pack, PictureIcons::kOwn, redrawn) && redrawn != bytes);
        PicturePack without = pack;
        std::erase_if(without.targets, [&](const auto& target) { return target.crc_before == crc; });
        redrawn = bytes;
        CHECK(without.targets.size() < pack.targets.size() && !RedrawPicture(without, PictureIcons::kOwn, redrawn) && redrawn == bytes);
        ++drawn;
    });
    if (!archives) return;
    CHECK(drawn > 0);
    std::printf("note: %zu pictures of %zu archives of updates redrawn, %zu of other languages left alone\n", drawn, archives, left);
}

// The title an updated game shows: its update's when it brings one, or else its base game's, in the art of each official language.
void TitlesOfUpdates() {
    std::set<std::string> brought;
    const size_t archives = EachFileOfUpdates([](const std::string& path) { return path == "gui/title.ftx"; },
                                              [&](const std::string& archive, const std::string&, const std::vector<uint8_t>& bytes) {
        const About about(archive);
        bool fits = false;
        for (const GameBuild& build : SupportedBuilds()) {
            for (const TextLanguage& language : build.text_languages) {
                const auto names = LanguageArchiveNames(build, language);
                const bool holds = std::ranges::any_of(names, [&](const auto& name) { return archive == BuildKey(build) + "/" + std::string(name); });
                if (!holds) continue;
                fits = fits || IsTitleOf(language, bytes);
                brought.insert(BuildKey(build) + " " + std::string(language.key));
            }
        }
        CHECK(fits);
    });
    if (!archives) return;
    size_t shown = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const GameBuild* const base = BaseBuildOf(build);
        if (!base) continue;
        for (const TextLanguage& language : build.text_languages) {
            const std::string key = BuildKey(build) + " " + std::string(language.key);
            const About about(key);
            if (brought.contains(key)) continue;
            const FoundFile title = FileOf(*base, "gui/title.ftx", language.key);
            if (title.bytes.empty()) {
                Skip("the title of " + key + ": " + title.why);
                continue;
            }
            CHECK(IsTitleOf(language, title.bytes));
            ++shown;
        }
    }
    std::printf("note: %zu title pictures in %zu archives of updates, %zu of their base games\n", brought.size(), archives, shown);
    CHECK(shown + brought.size() > 0);
}

#endif

// A real pack that was cut short, or changed, is not taken for a whole one, and is the only thing to be made again.
void CutPacks() {
    std::error_code ec;
    fs::path smallest;
    for (const fs::directory_entry& entry : fs::directory_iterator(Updates() / "archives", ec)) {
        if (entry.path().extension() == ".bin" && (smallest.empty() || entry.file_size() < fs::file_size(smallest))) smallest = entry.path();
    }
    if (smallest.empty()) return Skip("the packs: every version is installed, or no package is here");
    const std::string id = Utf8(smallest.stem()), bytes = Read(smallest), index = Read(smallest.parent_path() / (id + ".json"));
    CHECK(packs::Open(smallest.parent_path(), id).has_value());
    const TempFolder temp;
    storage::Guard guard(temp.path());
    const auto is_whole = [&](const std::string& data, const std::string& rows) {
        guard.Write(temp.path() / (id + ".bin"), data, "a cut pack", "tests");
        guard.Write(temp.path() / (id + ".json"), rows, "a cut pack", "tests");
        return packs::Open(temp.path(), id).has_value();
    };
    std::string changed = bytes;
    changed[changed.size() / 2] = char(changed[changed.size() / 2] ^ 1);
    CHECK(is_whole(bytes, index));
    CHECK(!is_whole(bytes.substr(0, bytes.size() - 1), index) && !is_whole(changed, index) && !is_whole(bytes, index.substr(0, index.size() / 2)));
}

// The real title pictures: letters may be redrawn where Exit Game does not write; the painting may not.
void RealTitles() {
    for (const GameBuild& build : SupportedBuilds()) {
        const TempFolder temp;
        const std::optional<Playable> playable = Play(build, temp.path());
        const TextLanguage* language = nullptr;
        for (const std::string_view key : kReplaced) language = language ? language : LanguageNamed(build, key);
        LanguageArchives game;
        std::string error;
        if (!playable || !language) {
            Skip("the title picture of " + BuildKey(build) + ": neither installed nor taken from its package");
            continue;
        }
        const About about(BuildKey(build));
        REQUIRE(game.Open(playable->app0, build, *language, &error));
        const LanguageArchives::Entry held = game.Find("gui/title.ftx");
        REQUIRE(bool(held));
        const std::vector<uint8_t> own = held.archive->original.Read(*held.entry);
        CHECK(TitleTextureStaysComposable(own, own));
        constexpr size_t kPlaces = 96;
        size_t taken = 0;
        for (size_t i = 0; i < kPlaces; ++i) {
            std::vector<uint8_t> redrawn = own;
            const size_t at = own.size() / kPlaces * i / 16 * 16;
            for (size_t byte = at; byte < at + 16; ++byte) redrawn[byte] ^= 0x5A;
            taken += TitleTextureStaysComposable(own, redrawn);
        }
        CHECK(taken > 0 && taken < kPlaces);
        std::vector<uint8_t> cut(own.begin(), own.end() - 16);
        CHECK(!TitleTextureStaysComposable(own, cut));
        std::printf("note: %s: %zu of %zu places of the title picture may be redrawn\n", BuildKey(build).c_str(), taken, kPlaces);
    }
}

// The names and sizes in the folder where older tests kept copies of games. Nothing here needs it, makes it or cleans it.
std::string OldCopies() {
    std::string held;
    const fs::path folder = OwnCache() / "games";
    if (!Exists(folder)) return "absent";
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder)) held += Utf8(entry.path().lexically_relative(folder)) + (entry.is_regular_file() ? " " + std::to_string(entry.file_size()) : "") + "\n";
    return held;
}
const std::string old_copies = OldCopies();

// The cache stays small, holds no archive and no second name of one, and a second preparation adds nothing.
void WhatIsLeft() {
    CHECK(OldCopies() == old_copies);
    if (old_copies != "absent") std::printf("note: cache/localization/games is still here, from older tests; nothing uses it\n");
    const uint64_t written = CacheGuard().written;
    const size_t made = pack_counts.made, reused = pack_counts.reused;
    PacksFromPackages();
    CHECK(pack_counts.made == made && CacheGuard().written == written && CacheGuard().refused == 0);

    // The other platform's half keeps the bulk reports and the scans; here only their contents were wanted.
    if (OwnCache() != SharedCache()) {
        std::vector<fs::path> twice{"records.jsonl", "records.csv", "missing.json", "formats-known.json"};
        for (const GameBuild& build : SupportedBuilds()) {
            for (const TextLanguage& language : build.text_languages) twice.push_back(fs::path("scans") / (BuildKey(build) + "-" + std::string(language.key) + ".json"));
        }
        std::error_code ec;
        for (const fs::path& name : twice) {
            if (installfs::KindOf(Reports() / name) == installfs::EntryKind::kFile) fs::remove(Reports() / name, ec);
        }
    }
    if (!first_identity.empty()) {
        const json::Value tools = Report("storage.json"), shared = Report("shared.json");
        CHECK(tools.NumberOr("refused") == 0 && tools.NumberOr("written") > 0 && tools.NumberOr("largest_file") <= tools.NumberOr("most_a_file"));
        CHECK(shared.Find("files")->object.size() >= 20);
        for (const json::Member& file : shared.Find("files")->object) {
            const About about(file.first);
            const std::string bytes = Read(Reports() / file.first);
            CHECK(!file.first.ends_with(".jsonl") && Sha256(bytes) == file.second.string && bytes.size() < 5u << 20);
        }
    }
    constexpr uint64_t kMost = 500ull << 20;
    std::string rows;
    for (const auto& [name, folder] : std::map<std::string, fs::path>{{"packs", Updates()}, {"reports", Reports()}, {"all", OwnCache()}}) {
        const storage::Usage usage = storage::UsageOf(folder, {.run = kMost}, name == "all" ? "games" : "");
        const About about(name, [&] {
            std::string problems;
            for (const std::string& problem : usage.problems) problems += problem + "\n";
            return problems;
        });
        CHECK(usage.problems.empty());
        std::printf("note: storage: %s: %llu files, %.1f MB, %.1f MB on the drive, the largest %.1f MB\n", name.c_str(), (unsigned long long)(usage.files), double(usage.logical) / 1e6, double(usage.allocated) / 1e6, double(usage.largest) / 1e6);
        rows += (rows.empty() ? "" : ",\n  ") + json::Quote(name) + ": {\"files\": " + std::to_string(usage.files) + ", \"logical\": " + std::to_string(usage.logical) + ", \"allocated\": " + std::to_string(usage.allocated) +
                ", \"largest\": " + std::to_string(usage.largest) + ", \"links\": " + std::to_string(usage.links) + ", \"second_names\": " + std::to_string(usage.shared) + ", \"sparse\": " + std::to_string(usage.sparse) + "}";
    }
    storage::Guard own(OwnCache());
    own.Write(Reports() / "storage-tests.json", "{\"format\": 1, \"folders\": {\n  " + rows + "},\n \"packs_reused\": " + std::to_string(reused) + ", \"packs_made\": " + std::to_string(made) + ", \"written_to_the_cache\": " +
              std::to_string(written) + ", \"read_from_packages\": " + std::to_string(pack_counts.read_from_packages) + ", \"read_from_packs_and_games\": " + std::to_string(virtual_archive::bytes_read) +
              ", \"refused\": " + std::to_string(CacheGuard().refused) + ", \"old_folders_removed\": " + std::to_string(pack_counts.old_folders_removed) + "}\n", "the storage report", "tests");
    if (OwnCache() == SharedCache()) return;
    // tools/_ptbr_reports.ps1 packs these; UbuntuBuild's own reports stay in its mirror.
    for (const char* name : {"storage-tests.json", "storage.json", "shared.json", "times.json"}) {
        const fs::path file = Reports() / name;
        if (first_identity.empty() && file.filename() != "storage-tests.json") continue;
        const std::string bytes = Read(file);
        CHECK(!bytes.empty() && bytes.size() < 64u << 10);
        CacheGuard().Write(SharedCache() / "pt-BR" / "linux" / name, bytes, "the reports of UbuntuBuild", "tests");
    }
}

constexpr Scenario kScenarios[] = {
    {1, "the texts of the versions that are not installed, out of their packages", PacksFromPackages},
    {2, "every report from the real files", WholeRun},
    {3, "the same inventory from the cache", FromTheCache},
    {4, "the letters of every version, as the tools make them", RealLetters},
    {5, "a translation laid over the real games in memory", StartOnRealGames},
    {6, "a pack that was cut short", CutPacks},
    {7, "every script of every version, read to its end", EveryScript},
    {8, "the five batches of the translation", FiveBatches},
    {9, "the texts of the other regions, before and now", TextsOfOtherRegions},
    {10, "who speaks, and how that is known", WhoSpeaks},
    {11, "the title's letters beside Exit Game and True Ultrawide", RealTitles},
    {12, "what this leaves on the disk", WhatIsLeft},
#ifdef TSR_PTBR_FIRST_BATCH
    {13, "the translated batches laid over the real games", FirstBatchOnRealGames},
    {14, "the pictures that only the updates have", PicturesOfUpdates},
    {15, "the official languages of the real games", OfficialLanguagesStay},
    {16, "the title pictures of the updates in the official languages", TitlesOfUpdates},
#endif
};

} // namespace

int main(int argc, char** argv) {
#ifdef TSR_PTBR_FIRST_BATCH
    // Its own program for the runner: the packs, then the translated batches alone.
    char packs[] = "1", batch[] = "13", updates[] = "14", official[] = "15", titles[] = "16";
    char* chosen[] = {argv[0], packs, batch, updates, official, titles};
    if (argc == 1) return RunAnnounced<kScenarios>("the translated batches on the real files", 6, chosen);
#endif
    return RunAnnounced<kScenarios>("the translation on the real files", argc, argv);
}
