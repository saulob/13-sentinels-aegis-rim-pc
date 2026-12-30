// The translation tools (tests/ptbr_tests.py, on made-up games), and the port reaching the same letters, ids, verdicts and
// languages from what they made. Skipped without Python, which only translators need.
#include "mod_lab.h"

#include "announced.h"

#include <cstdio>
#include <iterator>
#include <set>
#include <sstream>
#include <tuple>

#include "json_lite.h"
#include "localization/latin_letters.h"
#include "localization/text_corpus.h"
#include "localization/text_rules.h"
#include "localization/translation_log.h"
#include "python_tools.h"

using namespace lab;
using namespace tsr::localization;

namespace {

fs::path Tests() { return PathFromUtf8(TSR_SOURCE_DIR) / "tests" / "ptbr_tests.py"; }

struct ToolsRun {
    TempFolder temp{TemporaryFolders()};
    fs::path made = temp.path() / "made";
    int code = -1;
    std::vector<std::string> lines;
};
std::optional<ToolsRun> run; // removed before the program ends

const ToolsRun* TheTools() {
    if (run) return &*run;
    const auto python = Python();
    if (!python) {
        Skip("the translation tools: no Python 3 (tools\\setup.ps1, or TSR_TEST_PYTHON)");
        return nullptr;
    }
    run.emplace();
    std::tie(run->code, run->lines) = Run({*python, "-I", "-B", Tests(), run->made});
    return &*run;
}

std::vector<std::vector<std::string>> Facts(const fs::path& file) {
    std::vector<std::vector<std::string>> facts;
    std::istringstream lines(Read(file));
    for (std::string line; std::getline(lines, line);) {
        std::istringstream words(line);
        facts.emplace_back(std::istream_iterator<std::string>(words), std::istream_iterator<std::string>());
    }
    return facts;
}
std::string FromHex(const std::string& hex) {
    std::string text;
    for (size_t i = 0; hex != "-" && i + 1 < hex.size(); i += 2) text += char(std::stoi(hex.substr(i, 2), nullptr, 16));
    return text;
}

void Tools() {
    const ToolsRun* tools = TheTools();
    if (!tools) return;
    int checks = -1, failed = -1;
    for (const std::string& line : tools->lines) {
        std::printf("  %s\n", Masked(line).c_str());
        std::sscanf(line.c_str(), "translation tools: %d checks, %d failed", &checks, &failed);
    }
    CHECK(tools->code == 0 && checks > 0 && failed == 0);
    fixture::checks += std::max(checks, 0);
}

void SameLetters() {
    const ToolsRun* tools = TheTools();
    if (!tools) return;
    const auto facts = Facts(tools->made / "port" / "letters.txt");
    int fonts = 0;
    for (const auto& font : facts) {
        if (font[0] != "font") continue;
        const About about(font[1]);
        const std::string blob = Read(tools->made / "port" / (font[1] + ".texture")), page = Read(tools->made / "port" / (font[1] + ".page"));
        std::set<uint32_t> letters;
        for (const auto& fact : facts) {
            if (fact[0] == "letter" && fact[1] == font[1]) letters.insert(uint32_t(std::stoul(fact[2])));
        }
        std::string error;
        const auto made = ComposeLetters(Bytes(blob), Bytes(page), letters, LetterGeometry{std::stoi(font[2]), std::stoi(font[3]), 0}, error);
        REQUIRE(made.has_value());
        CHECK(letters.size() == 29 && Text(made->texture) == Read(tools->made / "port" / (font[1] + ".expected")));
        size_t added = 0;
        for (const auto& fact : facts) {
            if (fact[0] != "letter" || fact[1] != font[1]) continue;
            const auto record = made->records.find(uint8_t(std::stoul(fact[2])));
            const std::string expected = FromHex(fact[3]);
            CHECK(expected.empty() == (record == made->records.end()));
            CHECK(expected.empty() || std::string(record->second.begin(), record->second.end()) == expected);
            added += !expected.empty();
        }
        CHECK(added == made->records.size() && added > 0);
        ++fonts;
    }
    CHECK(fonts == 3);
}

void SameRules() {
    const ToolsRun* tools = TheTools();
    if (!tools) return;
    std::vector<std::string> texts, ids;
    int verdicts = 0;
    for (const auto& fact : Facts(tools->made / "port" / "rules.txt")) {
        if (fact[0] == "id") {
            ids.push_back(fact[1]);
            texts.push_back(FromHex(fact[2]));
            continue;
        }
        const About about("verdict " + std::to_string(verdicts++) + ", " + fact[0]);
        CHECK(CheckText(FromHex(fact[1]), FromHex(fact[2]), {}).has_value() == (fact[0] == "refused"));
    }
    CHECK(verdicts > 10 && texts.size() > 20 && RecordIds("fms/scripttext.fms", texts) == ids);
}

// What a translator's folder holds, loaded as the program loads the embedded one.
void SameLanguage() {
    const ToolsRun* tools = TheTools();
    if (!tools) return;
    const fs::path folder = tools->made / "port" / "language";
    std::vector<std::pair<std::string, std::string>> files{{"language.json", Read(folder / "language.json")}};
    for (const char* place : {"texts", "sources"}) {
        for (const fs::directory_entry& entry : fs::directory_iterator(folder / place)) files.emplace_back(Utf8(entry.path().filename()), Read(entry.path()));
    }
    std::vector<EmbeddedFile> embedded;
    for (const auto& [name, contents] : files) embedded.push_back({name.c_str(), reinterpret_cast<const uint8_t*>(contents.data()), contents.size()});
    const TextCorpus corpus = LoadTextCorpus(embedded);
    const About about("the made-up language", [&] { return corpus.errors.empty() ? std::string("no error") : corpus.errors.front(); });
    CHECK(corpus.errors.empty() && corpus.size() == 4 && corpus.sources.size() == 3);
    CHECK(corpus.released && PortugueseBrazilOffered(corpus)); // as the settings file of the port says
    for (const auto& [language, tables] : corpus.sources) {
        const About which(language);
        CHECK(tables.size() == 1 && tables.begin()->second.size() == 4);
        for (const auto& [native, english] : tables.begin()->second) CHECK(corpus.texts.at("fms/tips.fms").contains(english) && native != english);
    }
}

// The port's own log lines, read by the tool.
void SameLog() {
    const auto python = Python();
    if (!python) return Skip("the translation log: no Python 3");
    const TempFolder temp(TemporaryFolders());
    std::string text;
    TranslationLog log([&](const std::string& line) { text += line + "\n"; });
    log.Start({"CUSA19610-1.00", "test", "none", "portuguese_brazil", "portuguese_brazil", "english"});
    log.Add(PtbrEvent::kMissingGlyph, "tips-0000000000-0", {{"id", "tips-0000000000-0"}, {"reason", "U+0416 is in no \"font\""}});
    log.Add(PtbrEvent::kMissingGlyph, "tips-0000000000-0", {{"id", "tips-0000000000-0"}});
    log.counts().prepared_records = 12;
    log.Watch({{"ROBO_US.CPK", "fms/tips.fms", 100, 50, 12, true}, {"ROBO_US.CPK", "roundscript/a b.rsc", 150, 50, 0, false}});
    log.OnRead("/app0/ROBO_US.CPK", 90, 20);
    log.OnRead("/app0/ROBO_US.CPK", 150, 1);
    log.Summarize();
    Write(temp.path() / "game-1.log", text);
    const auto [code, lines] = Run({*python, "-I", "-B", Tests(), "--read-log", temp.path() / "game-1.log"});
    REQUIRE(code == 0 && lines.size() == 1);
    const auto report = json::Parse(lines[0]);
    REQUIRE(report && report->Find("sessions") && report->Find("sessions")->array.size() == 1);
    const json::Value& session = report->Find("sessions")->array[0];
    CHECK(session.StringOr("build") == "CUSA19610-1.00" && session.BoolOr("complete") && session.NumberOr("files_read") == 2);
    REQUIRE(session.Find("summary"));
    CHECK(session.Find("summary")->StringOr("PreparedRecords") == "12" && session.Find("summary")->StringOr("ReadRecords") == "12");
    const std::vector<json::Value>& problems = report->Find("problems")->array;
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].StringOr("event") == "PTBR_MISSING_GLYPH" && problems[0].StringOr("subject") == "tips-0000000000-0" && problems[0].NumberOr("count") == 2);
}

constexpr Scenario kScenarios[] = {
    {301, "the translation tools on made-up games, and their defects", Tools},
    {302, "the same letters, byte for byte", SameLetters},
    {303, "the same ids and the same verdicts", SameRules},
    {304, "a translator's folder in the program", SameLanguage},
    {305, "the program's log in the tool", SameLog},
};

} // namespace

int main(int argc, char** argv) {
    const int result = RunAnnounced<kScenarios>("translation tools", argc, argv);
    run.reset();
    return result;
}
