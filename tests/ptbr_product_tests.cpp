// The built program of this platform, read as a file and never started: the whole Portuguese (Brazil) translation of this
// checkout is in it, whole, once and offered, and nothing of the authors' notes. Leaves its measures in product.json.
#include "install_fixture.h"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>

#include <zlib.h>

#include "announced.h"
#include "game_files.h"
#include "game_profile.h"
#include "json_lite.h"
#include "localization/picture_pack.h"
#include "localization/text_corpus.h"
#include "localization/ui_text.h"
#include "storage_guard.h"

namespace tsr::localization {
extern const char kPortugueseBrazilUiTextTsv[];
}

using namespace fixture;
namespace loc = tsr::localization;

namespace {

using Bytes = std::vector<uint8_t>;
using View = std::span<const uint8_t>;

constexpr size_t kCompressedFrom = 4096; // launcher/embed_files.cmake
constexpr size_t kMostPlain = 64u << 20;
constexpr std::string_view kPackMagic = "TSRPIC01";

fs::path Repository() { return tsr::PathFromUtf8(TSR_SOURCE_DIR); }
fs::path Language() { return Repository() / "localization" / "pt-BR"; }
View AsBytes(std::string_view text) { return {reinterpret_cast<const uint8_t*>(text.data()), text.size()}; }

// --------------------------------------------------------------- the program ---

struct Section {
    std::string name;
    uint64_t offset = 0, size = 0;
    bool read_only = false, debug = false;
};

struct Program {
    uint64_t size = 0;
    std::vector<Section> sections;
    Bytes constants; // of the read-only sections
    uint64_t Loaded() const {
        uint64_t sum = 0;
        for (const Section& section : sections) sum += section.debug ? 0 : section.size;
        return sum;
    }
};

class Input {
public:
    explicit Input(std::istream& in) : in_(in) {
        in_.seekg(0, std::ios::end);
        size_ = in_ ? uint64_t(in_.tellg()) : 0;
    }
    uint64_t size() const { return size_; }
    bool ok() const { return ok_; }

    Bytes Take(uint64_t offset, uint64_t size) {
        if (offset > size_ || size > size_ - offset) {
            ok_ = false;
            return {};
        }
        Bytes bytes(size_t(size), 0);
        in_.clear();
        in_.seekg(std::streamoff(offset));
        in_.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size));
        ok_ = ok_ && uint64_t(in_.gcount()) == size;
        return bytes;
    }
    template <typename T> T Value(uint64_t offset) {
        T value{};
        if (const Bytes bytes = Take(offset, sizeof(T)); bytes.size() == sizeof(T)) std::memcpy(&value, bytes.data(), sizeof(T));
        return value;
    }
    std::string Text(uint64_t offset) {
        const Bytes bytes = offset < size_ ? Take(offset, std::min<uint64_t>(64, size_ - offset)) : Bytes();
        return {bytes.begin(), std::find(bytes.begin(), bytes.end(), uint8_t(0))};
    }

private:
    std::istream& in_;
    uint64_t size_ = 0;
    bool ok_ = true;
};

std::vector<Section> WindowsSections(Input& in) {
    constexpr uint32_t kInitialized = 0x40, kExecutes = 0x20000000, kWrites = 0x80000000;
    const uint64_t header = in.Value<uint32_t>(0x3C);
    if (in.Value<uint32_t>(header) != 0x4550) return {};
    const uint64_t names = in.Value<uint32_t>(header + 12) + uint64_t(in.Value<uint32_t>(header + 16)) * 18;
    const uint64_t first = header + 24 + in.Value<uint16_t>(header + 20);
    std::vector<Section> sections;
    for (uint64_t i = 0, count = in.Value<uint16_t>(header + 6); i < count && in.ok(); ++i) {
        const uint64_t at = first + i * 40;
        std::string name = in.Text(at).substr(0, 8);
        if (name.starts_with("/")) name = in.Text(names + std::strtoull(name.c_str() + 1, nullptr, 10)); // too long for its field
        const uint32_t kind = in.Value<uint32_t>(at + 36);
        const bool debug = name.starts_with(".debug");
        sections.push_back({name, in.Value<uint32_t>(at + 20), in.Value<uint32_t>(at + 16), !debug && (kind & kInitialized) && !(kind & (kExecutes | kWrites)), debug});
    }
    return sections;
}

std::vector<Section> LinuxSections(Input& in) {
    constexpr uint32_t kNoBits = 8;
    constexpr uint64_t kWrites = 1, kAllocated = 2, kExecutes = 4;
    const uint64_t table = in.Value<uint64_t>(0x28), size = in.Value<uint16_t>(0x3A), count = in.Value<uint16_t>(0x3C);
    const uint64_t names = in.Value<uint64_t>(table + in.Value<uint16_t>(0x3E) * size + 0x18);
    std::vector<Section> sections;
    for (uint64_t i = 0; i < count && in.ok(); ++i) {
        const uint64_t at = table + i * size, kind = in.Value<uint64_t>(at + 8);
        const uint64_t held = in.Value<uint32_t>(at + 4) == kNoBits ? 0 : in.Value<uint64_t>(at + 0x20);
        sections.push_back({in.Text(names + in.Value<uint32_t>(at)), in.Value<uint64_t>(at + 0x18), held, held && (kind & kAllocated) && !(kind & (kWrites | kExecutes)), !(kind & kAllocated)});
    }
    return sections;
}

std::optional<Program> ReadProgram(std::istream& stream) {
    Input in(stream);
    Program program;
    program.size = in.size();
    const Bytes start = in.Take(0, std::min<uint64_t>(in.size(), 5));
    if (start.size() == 5 && start[0] == 'M' && start[1] == 'Z') {
        program.sections = WindowsSections(in);
    } else if (start == Bytes{0x7F, 'E', 'L', 'F', 2}) {
        program.sections = LinuxSections(in);
    }
    for (const Section& section : program.sections) {
        if (!section.read_only) continue;
        const Bytes bytes = in.Take(section.offset, section.size);
        program.constants.insert(program.constants.end(), bytes.begin(), bytes.end());
    }
    if (!in.ok() || program.constants.empty()) return std::nullopt;
    return program;
}

// ------------------------------------------------- what this checkout expects ---

struct Resource {
    std::string name, sha256;
    Bytes bytes;
};

struct Expected {
    std::vector<Resource> texts, pictures; // language.json is the first text
    std::string texts_stamp, pictures_stamp;
    std::vector<std::pair<std::string, Bytes>> notes; // a part of each file only the authors need
    Bytes labels;                                     // the title's own letters
};

std::vector<Resource> FilesIn(const fs::path& folder, std::string_view extension) {
    std::vector<Resource> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
        if (entry.path().extension() != extension) continue;
        const std::string held = Read(entry.path());
        files.push_back({tsr::Utf8(entry.path().filename()), tsr::Sha256Hex(AsBytes(held)), {held.begin(), held.end()}});
    }
    std::ranges::sort(files, {}, &Resource::name);
    return files;
}

std::string StampOf(const char* list, const std::vector<Resource>& files) {
    std::vector<std::string> lines;
    for (const Resource& file : files) lines.push_back(file.sha256 + " " + file.name + "\n");
    std::ranges::sort(lines);
    std::string all;
    for (const std::string& line : lines) all += line;
    return std::string(list) + " " + tsr::Sha256Hex(AsBytes(all));
}

Expected ThisCheckout() {
    Expected want;
    const std::string settings = Read(Language() / "language.json");
    want.texts.push_back({"language.json", tsr::Sha256Hex(AsBytes(settings)), {settings.begin(), settings.end()}});
    for (const char* folder : {"texts", "sources"}) std::ranges::move(FilesIn(Language() / folder, ".json"), std::back_inserter(want.texts));
    want.pictures = FilesIn(Language() / "visual", ".pic");
    want.texts_stamp = StampOf("kPortugueseCorpusFiles", want.texts);
    want.pictures_stamp = StampOf("kPortugueseVisualFiles", want.pictures);
    for (const char* folder : {"context", "history"}) {
        for (Resource& note : FilesIn(Language() / folder, ".json")) {
            if (note.bytes.size() > 2000) want.notes.emplace_back(note.name, Bytes(note.bytes.begin() + 1000, note.bytes.begin() + 1100));
        }
    }
    const std::string labels = Read(Repository() / "assets" / "exit_game" / "title-labels.bin");
    want.labels.assign(labels.begin(), labels.end());
    return want;
}

// ----------------------------------------------------- the program against it ---

size_t Count(View bytes, View part) {
    if (part.empty()) return 0;
    const std::boyer_moore_horspool_searcher search(part.begin(), part.end());
    size_t count = 0;
    for (auto at = std::search(bytes.begin(), bytes.end(), search); at != bytes.end(); at = std::search(at + 1, bytes.end(), search)) ++count;
    return count;
}
size_t Count(View bytes, std::string_view text) { return Count(bytes, AsBytes(text)); }

// The bytes of a whole gzip member that starts here, empty when there is none.
Bytes MemberAt(View bytes, size_t& stored) {
    z_stream stream{};
    if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) return {};
    stream.next_in = const_cast<Bytef*>(bytes.data());
    stream.avail_in = uInt(std::min<size_t>(bytes.size(), kMostPlain));
    Bytes plain;
    int result = Z_OK;
    while (result == Z_OK && plain.size() < kMostPlain) {
        const size_t held = plain.size();
        plain.resize(held + (held ? held : size_t(64) << 10));
        stream.next_out = plain.data() + held;
        stream.avail_out = uInt(plain.size() - held);
        result = inflate(&stream, Z_NO_FLUSH);
        plain.resize(plain.size() - stream.avail_out);
    }
    stored = size_t(stream.total_in);
    inflateEnd(&stream);
    return result == Z_STREAM_END ? plain : Bytes();
}

struct Found {
    std::vector<std::string> problems;
    std::map<std::string, View> stored; // what the program keeps of each text, by file name
    uint64_t text_bytes = 0, picture_bytes = 0;
    size_t pictures = 0, targets = 0;
};

void FindTexts(View constants, const Expected& want, Found& found) {
    std::unordered_map<std::string, const Resource*> packed;
    std::map<std::string, size_t> times;
    for (const Resource& file : want.texts) {
        times[file.name] = 0;
        if (file.bytes.size() > kCompressedFrom) {
            packed.emplace(file.sha256, &file);
            continue;
        }
        times[file.name] = Count(constants, View(file.bytes));
        if (times[file.name]) found.stored[file.name] = file.bytes;
    }
    constexpr uint8_t kStart[] = {0x1F, 0x8B, 8};
    for (auto at = constants.begin(); (at = std::search(at, constants.end(), std::begin(kStart), std::end(kStart))) != constants.end(); ++at) {
        const size_t offset = size_t(at - constants.begin());
        size_t stored = 0;
        const Bytes plain = MemberAt(constants.subspan(offset), stored);
        if (plain.empty()) continue;
        const auto file = packed.find(tsr::Sha256Hex(View(plain)));
        if (file == packed.end()) {
            if (plain[0] == '{' && Count(plain, "\"entries\"")) found.problems.push_back("a text of another translation");
            continue;
        }
        ++times[file->second->name];
        found.stored[file->second->name] = constants.subspan(offset, stored);
    }
    for (const auto& [name, count] : times) {
        if (count != 1) found.problems.push_back(name + " is there " + std::to_string(count) + " times");
    }
    for (const auto& [name, bytes] : found.stored) found.text_bytes += bytes.size();
}

void FindPictures(View constants, const Expected& want, Found& found) {
    std::map<std::string, size_t> times;
    for (const Resource& file : want.pictures) times[file.name] = 0;
    const auto magic = AsBytes(kPackMagic);
    for (auto at = constants.begin(); (at = std::search(at, constants.end(), magic.begin(), magic.end())) != constants.end(); ++at) {
        const View rest = constants.subspan(size_t(at - constants.begin()));
        for (const Resource& file : want.pictures) {
            if (rest.size() < file.bytes.size() || std::memcmp(rest.data(), file.bytes.data(), file.bytes.size()) != 0) continue;
            ++times[file.name];
            const auto pack = loc::ParsePicturePack(rest.first(file.bytes.size()));
            if (!pack || pack->targets.empty()) found.problems.push_back(file.name + " cannot be read");
            if (pack) found.targets += pack->targets.size();
        }
    }
    for (const Resource& file : want.pictures) {
        if (times[file.name] != 1) found.problems.push_back(file.name + " is there " + std::to_string(times[file.name]) + " times");
        found.pictures += times[file.name] == 1;
        found.picture_bytes += times[file.name] ? file.bytes.size() : 0;
    }
}

Found Inspect(View constants, const Expected& want) {
    Found found;
    const auto once = [&](const std::string& what, View bytes) {
        if (const size_t count = Count(constants, bytes); count != 1) found.problems.push_back(what + " is there " + std::to_string(count) + " times");
    };
    once("the stamp of these texts", AsBytes(want.texts_stamp));
    once("the stamp of these pictures", AsBytes(want.pictures_stamp));
    once("the title's letters", want.labels);
    if (!Count(constants, std::string_view(loc::kPortugueseBrazilUiTextTsv))) found.problems.push_back("the port's own rows are missing");
    if (!Count(constants, std::string_view(loc::kPortugueseBrazilName))) found.problems.push_back("the language has no name");
    if (!Count(constants, std::string_view(loc::kPortugueseBrazilKey))) found.problems.push_back("the settings do not know the language");
    for (const auto& [name, part] : want.notes) {
        if (Count(constants, View(part))) found.problems.push_back(name + " is only for the authors");
    }
    FindTexts(constants, want, found);
    FindPictures(constants, want, found);
    return found;
}

// The corpus as the program would load it, from the bytes the program has.
loc::TextCorpus CorpusOf(const Expected& want, const Found& found) {
    std::vector<tsr::EmbeddedFile> files;
    for (const Resource& file : want.texts) {
        if (const auto held = found.stored.find(file.name); held != found.stored.end()) files.push_back({file.name.c_str(), held->second.data(), held->second.size()});
    }
    return loc::LoadTextCorpus(files);
}

// ------------------------------------------------------------- the scenarios ---

const Expected& Want() {
    static const Expected want = ThisCheckout();
    return want;
}

Program& Built() {
    static std::optional<Program> program = [] {
        std::ifstream in(Long(tsr::PathFromUtf8(TSR_PROGRAM)), std::ios::binary);
        return ReadProgram(in);
    }();
    REQUIRE(program.has_value()); // the program was not built, or was cut short
    return *program;
}

const Found& Held() {
    static const Found found = Inspect(Built().constants, Want());
    return found;
}

struct Counts {
    size_t texts = 0, kept = 0, tables = 0, links = 0, own = 0;
    bool operator==(const Counts&) const = default;
};
Counts CountsOf(const loc::TextCorpus& corpus) {
    Counts counts;
    counts.tables = corpus.texts.size();
    for (const auto& [table, entries] : corpus.texts) {
        for (const auto& [id, entry] : entries) ++(loc::IsShownState(entry.state) ? counts.texts : counts.kept);
    }
    for (const auto& [language, tables] : corpus.sources) {
        for (const auto& [table, links] : tables) counts.links += links.size();
    }
    for (const auto& [language, tables] : corpus.own) {
        for (const auto& [table, entries] : tables) counts.own += entries.size();
    }
    return counts;
}

void EveryResource() {
    const Expected& want = Want();
    REQUIRE(want.texts.size() > 20 && want.pictures.size() > 20 && !want.notes.empty() && !want.labels.empty());
    const Found& found = Held();
    CHECK(found.problems.empty());
    for (const std::string& problem : found.problems) std::printf("  %s\n", problem.c_str());
    CHECK(found.stored.size() == want.texts.size() && found.pictures == want.pictures.size() && found.targets >= found.pictures);
    std::printf("note: %zu texts and lists in %llu bytes, %zu pictures for %zu files of the game in %llu bytes\n", found.stored.size(), (unsigned long long)(found.text_bytes), found.pictures, found.targets,
                (unsigned long long)(found.picture_bytes));
}

void TheCorpus() {
    const loc::TextCorpus corpus = CorpusOf(Want(), Held());
    CHECK(corpus.errors.empty() && corpus.released && loc::PortugueseBrazilOffered(corpus) && !corpus.letters.empty());
    std::vector<tsr::EmbeddedFile> files;
    for (const Resource& file : Want().texts) files.push_back({file.name.c_str(), file.bytes.data(), file.bytes.size()});
    const Counts counts = CountsOf(corpus);
    CHECK(counts == CountsOf(loc::LoadTextCorpus(files)) && counts.texts == corpus.size() && counts.texts > 30000);
    std::printf("note: %zu translated texts and %zu kept ones in %zu tables, %zu links to other languages, %zu texts of theirs alone\n", counts.texts, counts.kept, counts.tables, counts.links, counts.own);
    for (const auto& [table, entries] : corpus.texts) {
        for (const auto& [id, entry] : entries) {
            for (const auto& [build, text] : entry.builds) CHECK(std::ranges::any_of(tsr::SupportedBuilds(), [&](const tsr::GameBuild& known) { return tsr::BuildKey(known) == build; }));
        }
    }
}

// A version of another region finds its texts through the links of its languages.
void EveryBuild() {
    const loc::TextCorpus corpus = CorpusOf(Want(), Held());
    std::set<std::string_view> english; // Japan 1.00 has some of them in tables of its own
    for (const auto& [table, entries] : corpus.texts) {
        for (const auto& [id, entry] : entries) english.insert(id);
    }
    size_t builds = 0;
    for (const tsr::GameBuild& build : tsr::SupportedBuilds()) {
        const About about(tsr::BuildKey(build));
        ++builds;
        for (const std::string_view language : {"japanese", "tchinese", "schinese"}) {
            if (std::ranges::none_of(tsr::TextLanguagesOf(&build), [&](const tsr::TextLanguage& held) { return held.key == language; })) continue;
            const auto links = corpus.sources.find(std::string(language));
            CHECK(links != corpus.sources.end());
            if (links == corpus.sources.end()) continue;
            size_t linked = 0, lost = 0;
            for (const auto& [table, ids] : links->second) {
                for (const auto& [id, original] : ids) ++(english.contains(original) ? linked : lost);
            }
            CHECK(linked > 28000 && lost == 0);
        }
    }
    CHECK(builds == 9);
}

void Seen(const char* defect, View constants, const Expected& want, const std::string& problem) {
    const About about(defect);
    const Found found = Inspect(constants, want);
    CHECK(std::ranges::any_of(found.problems, [&](const std::string& told) { return told.find(problem) != std::string::npos; }));
}

// The program with one defect at a time, in memory.
void Counterproofs() {
    const Expected& want = Want();
    Bytes& constants = Built().constants;
    REQUIRE(Held().problems.empty());
    const auto at = [&](View part) { return size_t(std::search(constants.begin(), constants.end(), std::boyer_moore_horspool_searcher(part.begin(), part.end())) - constants.begin()); };
    const auto changed = [&](const char* defect, size_t offset, const std::string& problem) {
        REQUIRE(offset < constants.size());
        constants[offset] ^= 0x55;
        Seen(defect, constants, want, problem);
        constants[offset] ^= 0x55;
    };
    changed("texts of another version", at(AsBytes(want.texts_stamp)) + want.texts_stamp.size() - 1, "the stamp of these texts");
    changed("pictures of another version", at(AsBytes(want.pictures_stamp)) + want.pictures_stamp.size() - 1, "the stamp of these pictures");
    changed("a language that is not offered", at(View(want.texts.front().bytes)) + 40, "language.json is there 0 times");
    const auto large = std::ranges::find_if(want.texts, [](const Resource& file) { return file.bytes.size() > kCompressedFrom; });
    REQUIRE(large != want.texts.end());
    const View packed = Held().stored.at(large->name);
    changed("a damaged text", size_t(packed.data() - constants.data()) + packed.size() / 2, large->name + " is there 0 times");
    const Resource& picture = want.pictures.back();
    changed("a damaged picture", at(View(picture.bytes)) + picture.bytes.size() / 2, picture.name + " is there 0 times");
    changed("a damaged title", at(want.labels) + want.labels.size() / 2, "the title's letters");
    changed("a changed row of the port", at(AsBytes(loc::kPortugueseBrazilUiTextTsv)) + 9, "the port's own rows");

    // The original contents end here; each defect lies behind them, once.
    const size_t whole = constants.size();
    const auto added = [&](const char* defect, View bytes, const std::string& problem) {
        constants.resize(whole + 16);
        constants.insert(constants.end(), bytes.begin(), bytes.end());
        Seen(defect, constants, want, problem);
        constants.resize(whole);
    };
    const Bytes text(Held().stored.at(want.texts.back().name).begin(), Held().stored.at(want.texts.back().name).end());
    constants.reserve(whole + (size_t(4) << 20)); // Held() is not used after this
    added("the same picture two times", picture.bytes, picture.name + " is there 2 times");
    added("the same text two times", text, want.texts.back().name + " is there 2 times");
    added("the notes of the authors", want.notes.front().second, want.notes.front().first + " is only for the authors");
    Seen("a program from before the translation", View(constants).first(16), want, "the stamp of these texts is there 0 times");

    Expected later = want;
    later.texts.push_back({"later.json", std::string(64, '0'), Bytes(kCompressedFrom + 1, ' ')});
    Seen("a program that is older than a new text", constants, later, "later.json is there 0 times");
}

void DamagedPrograms() {
    std::string made(512, '\0');
    const auto put = [&](size_t offset, uint64_t value, size_t size) { std::memcpy(made.data() + offset, &value, size); };
    const auto sections = [&] {
        std::istringstream in(made);
        const auto program = ReadProgram(in);
        return program ? program->sections.size() : 0;
    };
    put(0, 0x5A4D, 2);
    put(0x3C, 0x40, 4);
    put(0x40, 0x4550, 4);
    put(0x46, 1, 2);
    std::memcpy(made.data() + 0x58, ".rdata", 6);
    put(0x58 + 16, 32, 4);
    put(0x58 + 20, 256, 4);
    put(0x58 + 36, 0x40000040, 4);
    CHECK(sections() == 1);
    put(0x58 + 20, 500, 4); // ends after the file
    CHECK(sections() == 0);
    put(0x3C, 0xFFFFFF00, 4);
    CHECK(sections() == 0);
    for (const std::string& other : {std::string(), std::string("MZ"), std::string("#!/bin/sh\n"), std::string("\x7F" "ELF\x02", 5)}) {
        std::istringstream in(other);
        CHECK(!ReadProgram(in));
    }
}

void Measures() {
    const Program& program = Built();
    const Found found = Inspect(program.constants, Want());
    const Counts counts = CountsOf(CorpusOf(Want(), found));
#ifdef _WIN32
    const char* const platform = "windows";
#else
    const char* const platform = "linux";
#endif
    std::string sections;
    for (const Section& section : program.sections) {
        if (!section.debug && section.size) sections += (sections.empty() ? "" : ", ") + tsr::json::Quote(section.name) + ": " + std::to_string(section.size);
    }
    const auto number = [](const char* name, uint64_t value) { return ",\n \"" + std::string(name) + "\": " + std::to_string(value); };
    const std::string report = "{\"format\": 1, \"platform\": \"" + std::string(platform) + "\"" + number("bytes", program.size) + number("loaded", program.Loaded()) + ",\n \"sections\": {" + sections + "}" +
        ",\n \"texts\": \"" + Want().texts_stamp + "\",\n \"pictures\": \"" + Want().pictures_stamp + "\"" + number("text_files", found.stored.size()) + number("text_bytes", found.text_bytes) +
        number("picture_files", found.pictures) + number("picture_bytes", found.picture_bytes) + number("title_bytes", Want().labels.size()) + number("ui_text_bytes", std::strlen(loc::kPortugueseBrazilUiTextTsv)) +
        number("records", counts.texts) + number("kept", counts.kept) + number("tables", counts.tables) + number("links", counts.links) + number("own", counts.own) +
        ",\n \"whole\": " + (found.problems.empty() ? "true" : "false") + "}\n";
    CHECK(tsr::json::Parse(report).has_value() && program.Loaded() < program.size);
    const char* const shared = std::getenv("TSR_TEST_LOCALIZATION");
    const fs::path cache = shared && *shared ? tsr::PathFromUtf8(shared) : Repository() / "cache" / "localization";
    storage::Guard guard(cache);
    guard.Write(cache / "pt-BR" / ("product-" + std::string(platform) + ".json"), report, "the measures of the built program", "tests");
    std::printf("note: the %s program: %llu bytes, %llu without its debug information\n", platform, (unsigned long long)(program.size), (unsigned long long)(program.Loaded()));
}

constexpr Scenario kScenarios[] = {
    {1, "files that are no whole program", DamagedPrograms},
    {2, "every text, picture and letter of this checkout, once and whole", EveryResource},
    {3, "the corpus as the program loads it, offered to the player", TheCorpus},
    {4, "the links that the languages of the nine builds need", EveryBuild},
    {5, "the size of the program and of what it carries", Measures},
    {6, "an old, incomplete or damaged program", Counterproofs},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("the built program", argc, argv); }
