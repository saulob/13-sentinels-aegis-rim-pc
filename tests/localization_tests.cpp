// The localization tools (tests/localization_tests.py, on a made-up game) and then what they made, installed and used by the
// launcher's own code. Skipped without Python, which only translators need.
#include "mod_lab.h"

#include <cstdio>
#include <set>
#include <tuple>

#include "tool_facts.h"

#ifndef _WIN32
#include <sys/wait.h>
#endif

using namespace lab;

namespace {

const GameBuild& Europe() { return Build("CUSA19620-1.00"); }

// A real interpreter: the store's stand-in for one opens a window instead of running anything.
std::optional<fs::path> Python() {
    if (const char* given = std::getenv("TSR_TEST_PYTHON"); given && *given) {
        return PathFromUtf8(given);
    }
#ifdef _WIN32
    constexpr char kSeparator = ';';
    const std::vector<std::string> names = {"python.exe", "python3.exe"};
    const fs::path venv = PathFromUtf8(TSR_SOURCE_DIR) / ".venv" / "Scripts" / "python.exe";
#else
    constexpr char kSeparator = ':';
    const std::vector<std::string> names = {"python3"};
    const fs::path venv = PathFromUtf8(TSR_SOURCE_DIR) / ".venv" / "bin" / "python3";
#endif
    if (Exists(venv)) {
        return venv;
    }
    const char* path = std::getenv("PATH");
    std::string rest = path ? path : "";
    while (!rest.empty()) {
        const size_t end = std::min(rest.find(kSeparator), rest.size());
        const std::string folder = rest.substr(0, end);
        rest.erase(0, end + 1);
        if (folder.empty() || Has(folder, "WindowsApps")) {
            continue;
        }
        for (const std::string& name : names) {
            std::error_code ec;
            if (fs::is_regular_file(fs::path(folder) / name, ec)) {
                return fs::path(folder) / name;
            }
        }
    }
    return std::nullopt;
}

// The program's exit code and what it printed.
std::pair<int, std::vector<std::string>> Run(const std::vector<fs::path>& arguments) {
#ifdef _WIN32
    std::wstring command;
    for (const fs::path& argument : arguments) {
        command += L"\"" + argument.wstring() + L"\" ";
    }
    FILE* pipe = _wpopen((L"\"" + command + L"2>&1\"").c_str(), L"r"); // cmd.exe takes the outer quotes off
#else
    std::string command;
    for (const fs::path& argument : arguments) {
        command += "'" + argument.string() + "' ";
    }
    FILE* pipe = popen((command + "2>&1").c_str(), "r");
#endif
    if (!pipe) {
        throw std::runtime_error("cannot run Python");
    }
    std::vector<std::string> lines(1);
    for (int c; (c = std::fgetc(pipe)) != EOF;) {
        if (c == '\n') {
            lines.emplace_back();
        } else if (c != '\r') {
            lines.back() += char(c);
        }
    }
    if (lines.back().empty()) {
        lines.pop_back();
    }
#ifdef _WIN32
    return {_pclose(pipe), lines};
#else
    const int status = pclose(pipe);
    return {WIFEXITED(status) ? WEXITSTATUS(status) : -1, lines};
#endif
}

std::vector<std::string> Split(std::string_view text, char separator) {
    std::vector<std::string> parts(1);
    for (const char c : text) {
        if (c == separator) {
            parts.emplace_back();
        } else {
            parts.back() += c;
        }
    }
    return parts;
}

// Outside of the repository, where the tools write the game's files, or in its cache when the system's folder is in it.
fs::path TemporaryFolders() {
    const fs::path temp = fs::weakly_canonical(fs::temp_directory_path()), repository = fs::weakly_canonical(PathFromUtf8(TSR_SOURCE_DIR));
    const fs::path relative = temp.lexically_relative(repository);
    return relative.empty() || *relative.begin() == ".." ? temp : repository / "cache" / "tests";
}

// One run of tests/localization_tests.py in a folder of its own: what it printed, and its result.txt.
class ToolsRun {
public:
    explicit ToolsRun(const fs::path& python) : temp_(TemporaryFolders()) {
        std::tie(code, lines) = Run({python, "-I", "-B", PathFromUtf8(TSR_SOURCE_DIR) / "tests" / "localization_tests.py", folder()});
        for (const std::string& line : lines) {
            std::sscanf(line.c_str(), "localization tools: %d checks, %d failed", &printed_checks, &printed_failures);
        }
        const std::string result = Read(folder() / "result.txt");
        for (std::string_view rest = result; !rest.empty();) {
            const std::vector<std::string> fact = Split(TakeLine(rest), ' ');
            if (fact[0] == "checks" && fact.size() == 2) {
                checks = std::stoi(fact[1]);
            } else if (fact[0] == "failed" && fact.size() == 2) {
                failures = std::stoi(fact[1]);
            } else if (fact[0] == "made" && fact.size() == 3) {
                mods[fact[1]] = fact[2];
            }
        }
    }
    const fs::path& folder() const { return temp_.path(); }
    std::string State() const {
        std::string text = "exit code " + std::to_string(code) + ", printed " + std::to_string(printed_checks) + " checks and " +
                           std::to_string(printed_failures) + " failures, result.txt has " + std::to_string(checks) + " and " + std::to_string(failures) + "\n";
        for (const auto& [name, sha256] : mods) {
            text += "made " + name + " " + sha256 + "\n";
        }
        return text;
    }

    int code = -1;
    std::vector<std::string> lines;
    int printed_checks = -1, printed_failures = -1, checks = -1, failures = -1;
    std::map<std::string, std::string> mods; // the SHA-256 of each one's manifest.json

private:
    TempFolder temp_;
};

std::optional<ToolsRun> tools; // removed before the program ends

const ToolsRun* TheTools() {
    if (!tools) {
        const auto python = Python();
        if (!python) {
            Skip("the localization tools: no Python 3 (tools\\setup.ps1, or TSR_TEST_PYTHON)");
            return nullptr;
        }
        tools.emplace(*python);
    }
    return &*tools;
}

void Tools() {
    const ToolsRun* run = TheTools();
    if (!run) {
        return;
    }
    const About about("tests/localization_tests.py", [&] { return run->State(); });
    for (const std::string& line : run->lines) {
        std::printf("  %s\n", Masked(line).c_str());
    }
    CHECK(run->code == 0);
    CHECK(run->printed_checks > 0);
    CHECK(run->printed_failures == 0);
    CHECK(run->checks == run->printed_checks);
    CHECK(run->failures == run->printed_failures);
    for (const char* mod : {"mod", "mod-letters"}) {
        const About made(mod);
        CHECK(run->mods.contains(mod));
        CHECK(run->mods.contains(mod) && Sha256(Read(run->folder() / mod / kManifestFile)) == run->mods.at(mod));
    }
    fixture::checks += std::max(run->checks, 0);
}

// The made-up game with the archives the tools read.
Files GameOfTheTools(const fs::path& made) {
    Files files = TextGame(Europe());
    for (const char* archive : {"ROBO_US.CPK", "ROBO_FR.CPK"}) {
        files[archive] = Read(made / "game" / archive);
    }
    return files;
}

class ToolPort {
public:
    explicit ToolPort(const ToolsRun& run) : run_(run) {
        const InstallResult installed = port.Install(port.Source("game", GameOfTheTools(run.folder())));
        if (!installed.ok()) {
            throw std::runtime_error("the made-up game was not installed: " + installed.detail);
        }
        mods = port.folder() / "user" / kModsFolder;
        game = Take(port.folder() / "game");
    }
    ImportResult Import(const char* mod) const {
        const About about(std::string("the tools' ") + mod, [this] { return run_.State(); });
        REQUIRE(run_.mods.contains(mod));
        return ImportMod(InstallSource::kFolder, run_.folder() / mod, port.roots(), mods, {}, All());
    }

    Port port;
    fs::path mods;
    Snapshot game;

private:
    const ToolsRun& run_;
};

void WholeWay() {
    const ToolsRun* made = TheTools();
    if (!made) {
        return;
    }
    const ToolPort port(*made);
    const ImportResult result = port.Import("mod");
    const About about("installing the tools' mod", [&] { return StateOfImport(result); });
    REQUIRE(result.status == ImportStatus::kInstalled);
    CHECK(result.id == "made-up-language" && result.language_name == "Made-up" && result.files == 2);
    const std::vector<std::string> enabled{result.id};
    SessionOptions options;
    options.enabled = enabled;
    options.text_language = "english";
    options.image_dir = port.port.Paths(Europe()).image_dir;
    const auto session = OpenModSession(port.mods, port.port.Paths(Europe()).app0, Europe(), options);
    REQUIRE(Ids(session->plan) == enabled);
    const SeenGame seen(*session, Europe());
    REQUIRE(seen.error.empty());
    for (const char* table : {"sysmsg", "scripttext"}) {
        const std::vector<std::string> expected = Split(Read(made->folder() / "expected" / (std::string(table) + ".txt")), '\0');
        const std::vector<std::string> shown = Records(seen.Entry(std::string("fms/") + table + ".fms"));
        CHECK(expected.size() > 1 && shown == expected);
    }
    const LanguageArchive& archive = session->game.archives().front();
    for (const char* other : {"FMS/names.fms", "Other/Font.ftx", "Script/start.fms"}) {
        const CpkEntry* own = archive.original.Find(other);
        REQUIRE(own != nullptr);
        CHECK(seen.Entry(other) == Text(archive.original.Read(*own)));
    }
    CHECK(Take(port.port.folder() / "game") == port.game);
}

void ModWithLetters() {
    const ToolsRun* made = TheTools();
    if (!made) {
        return;
    }
    const ToolPort port(*made);
    const ImportResult result = port.Import("mod-letters");
    const About about("installing the tools' mod with letters", [&] { return StateOfImport(result); });
    REQUIRE(result.status == ImportStatus::kInstalled);
    const std::vector<InstalledMod> installed = ListMods(port.mods);
    const InstalledMod* mod = FindMod(installed, result.id);
    REQUIRE(mod && mod->usable());
    CHECK(mod->manifest.glyphs.size() == 12);
    for (const GlyphRecord& glyph : mod->manifest.glyphs) {
        CHECK(glyph.font < 2 && glyph.code >= 0xC0);
    }
    const std::string table = Read(port.mods / result.id / "resources" / "fms" / "sysmsg.fms");
    CHECK(Records(table) == Split(Read(made->folder() / "expected" / "mod-letters.txt"), '\0'));

    // The made-up game's letters are not the ones it adds to, and the real check has to say so.
    const std::vector<std::string> enabled{result.id};
    SessionOptions options;
    options.enabled = enabled;
    options.text_language = "english";
    options.image_dir = port.port.Paths(Europe()).image_dir;
    const auto session = OpenModSession(port.mods, port.port.Paths(Europe()).app0, Europe(), options);
    CHECK(session->plan.applied.empty() && Has(ReasonFor(session->plan, result.id), "letter tables"));
}

// Its length and last bytes too: what is not printable is not seen.
std::string Seen(std::string_view text) {
    std::string seen = "\"" + std::string(text) + "\" (" + std::to_string(text.size()) + " bytes, ending in";
    for (const char c : text.substr(text.size() - std::min<size_t>(text.size(), 4))) {
        char hex[4];
        std::snprintf(hex, sizeof(hex), " %02x", unsigned(static_cast<unsigned char>(c)));
        seen += hex;
    }
    return seen + ")";
}

// The languages of a build that have letter tables of their own; one empty name when they share them.
std::vector<std::string_view> TablesOf(const GameBuild& build) {
    std::vector<std::string_view> found;
    std::set<uint64_t> addresses;
    for (const TextLanguage& language : build.text_languages) {
        if (const auto address = GlyphPageAddress(build, 0, language.key); address && addresses.insert(*address).second) found.push_back(language.key);
    }
    return found.size() > 1 ? found : std::vector<std::string_view>{""};
}

// The tools' facts.txt against the launcher's own letter tables and ids: a line for each thing that is not the same.
std::string Differences(std::string_view text) {
    const ToolFacts facts = ReadToolFacts(text);
    std::string found;
    const auto differs = [&](const std::string& what, const std::string& theirs, const std::string& ours) {
        found += what + ": the tools have " + theirs + ", the launcher " + ours + "\n";
    };
    if (!facts.problem.empty()) {
        std::string_view rest = text;
        for (size_t line = 1; line < facts.lines; ++line) {
            TakeLine(rest);
        }
        return "line " + std::to_string(facts.lines) + ", " + std::string(facts.problem) + ": " + Seen(TakeLine(rest)) + "\n";
    }
    for (const ToolFacts::Font& font : facts.fonts) {
        const std::string what = "font " + std::string(font.name);
        const auto index = GlyphFontNamed(font.name);
        if (!index) {
            differs(what, "it", "no such font");
            continue;
        }
        const GlyphFont& own = GlyphFonts()[*index];
        if (own.texture != font.texture) {
            differs(what + ", texture", Seen(font.texture), Seen(own.texture));
        }
    }
    for (const ToolFacts::Page& page : facts.pages) {
        const auto build = std::find_if(SupportedBuilds().begin(), SupportedBuilds().end(), [&](const GameBuild& b) { return BuildKey(b) == page.build; });
        const std::string what = "page " + std::to_string(page.font) + " of " + std::string(page.build);
        const auto address = build == SupportedBuilds().end() ? std::nullopt : GlyphPageAddress(*build, page.font, page.language);
        if (address != page.address) {
            differs(what, std::to_string(page.address), address ? std::to_string(*address) : "none");
        } else if (GlyphPageSha256(*build, page.font, page.language) != page.sha256) {
            differs(what + ", SHA-256", Seen(page.sha256), Seen(GlyphPageSha256(*build, page.font, page.language)));
        }
    }
    for (const ToolFacts::Id& id : facts.ids) {
        if (IsModId(id.text) != id.valid) {
            differs("id " + Seen(id.text), id.valid ? "an id" : "none", id.valid ? "none" : "an id");
        }
    }
    if (facts.fonts.size() != GlyphFonts().size()) {
        differs("fonts", std::to_string(facts.fonts.size()), std::to_string(GlyphFonts().size()));
    }
    size_t pages = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        for (const std::string_view language : TablesOf(build)) {
            for (size_t font = 0; font < GlyphFonts().size(); ++font) pages += GlyphPageAddress(build, font, language).has_value();
        }
    }
    if (facts.pages.size() != pages) {
        differs("pages", std::to_string(facts.pages.size()), std::to_string(pages));
    }
    return found;
}

// A facts.txt of the launcher's own tables, as the tools write theirs.
std::string OwnFacts() {
    std::string text;
    for (const GlyphFont& font : GlyphFonts()) {
        text += "font " + std::string(font.name) + " " + std::string(font.texture) + "\n";
    }
    for (const GameBuild& build : SupportedBuilds()) {
        for (const std::string_view language : TablesOf(build)) {
            for (size_t font = 0; font < GlyphFonts().size(); ++font) {
                if (const auto address = GlyphPageAddress(build, font, language)) {
                    text += "page " + BuildKey(build) + " " + (language.empty() ? "-" : std::string(language)) + " " + std::to_string(font) + " " +
                            std::to_string(*address) + " " + std::string(GlyphPageSha256(build, font, language)) + "\n";
                }
            }
        }
    }
    text += "id 1 a-mod\nid 1 " + std::string(64, 'b') + "\nid 0 " + std::string(65, 'b') + "\nid 0 two words\nid 0  a\nid 0 a \nid 0 \n";
    return text + "id 0 a\xC3\xA7\xC3\xA3o\nid 1 last\n";
}

std::string Replaced(std::string text, std::string_view from, std::string_view to) {
    const size_t at = text.find(from);
    if (at == std::string::npos || from.empty()) {
        throw std::runtime_error("nothing to replace");
    }
    return text.replace(at, from.size(), to);
}

// The line break is the only thing that may differ between two systems' files.
void ReadingFacts() {
    const std::string good = OwnFacts();
    std::string crlf;
    for (const char c : good) {
        crlf += c == '\n' ? "\r\n" : std::string(1, c);
    }
    const GlyphFont& font = GlyphFonts().front();
    const std::string name(font.name), texture(font.texture), sha(GlyphPageSha256(Europe(), 0)), last(1, sha.back() == '0' ? '1' : '0');
    const std::string page = BuildKey(Europe()) + " - 0 " + std::to_string(GlyphPageAddress(Europe(), 0).value());
    struct Case {
        const char* what;
        std::string text;
        std::string_view says; // empty: nothing differs
    };
    const Case cases[] = {
        {"LF", good, ""},
        {"CRLF", crlf, ""},
        {"no line break at the end", good.substr(0, good.size() - 1), ""},
        {"CRLF, but not at the end", crlf.substr(0, crlf.size() - 2), ""},
        {"a second CR", Replaced(crlf, sha + "\r", sha + "\r\r"), "a control character"},
        {"a CR at the end that begins no line break", good.substr(0, good.size() - 1) + "\r", "a control character"},
        {"a short SHA-256", Replaced(good, sha, sha.substr(1)), "not a SHA-256"},
        {"a long SHA-256", Replaced(good, sha, sha + "0"), "not a SHA-256"},
        {"no SHA-256 at all", Replaced(good, sha, std::string(64, 'g')), "not a SHA-256"},
        {"another SHA-256", Replaced(good, sha, sha.substr(0, 63) + last), "SHA-256: the tools have"},
        {"another texture", Replaced(good, texture, texture + "x"), "texture: the tools have"},
        {"another font", Replaced(good, "font " + name + " ", "font " + name + "x "), "no such font"},
        {"another address", Replaced(good, page, page + "0"), "page 0 of"},
        {"no address", Replaced(good, page, page + "x"), "not a number"},
        {"words the other way round", Replaced(good, " - 0 ", " 0 - "), "not a number"},
        {"an empty word", Replaced(good, " " + texture, "  " + texture), "not two words"},
        {"a word too many", Replaced(good, sha, sha + " " + sha), "not five words"},
        {"another language's letters", Replaced(good, " tchinese 0 ", " schinese 0 "), "page 0 of CUSA18093-1.00"},
        {"a valid id that is none", Replaced(good, "id 0 two words", "id 1 two words"), "an id, the launcher none"},
        {"an id said to be none", Replaced(good, "id 1 a-mod", "id 0 a-mod"), "none, the launcher an id"},
        {"64 letters", Replaced(good, "id 1 bb", "id 0 bb"), "64 bytes"},
        {"65 letters", Replaced(good, "id 0 bb", "id 1 bb"), "65 bytes"},
        {"a space after an id", Replaced(good, "id 0 a \n", "id 1 a \n"), "ending in 61 20"},
        {"no id", Replaced(good, "id 0 \n", "id 1 \n"), "0 bytes"},
        {"neither valid nor not", Replaced(good, "id 1 a-mod", "id 2 a-mod"), "neither 1 nor 0"},
        {"the id first", Replaced(good, "id 1 a-mod", "id a-mod 1"), "neither 1 nor 0"},
        {"a byte order mark", "\xEF\xBB\xBF" + good, "a byte order mark"},
        {"an empty line", Replaced(good, "\n", "\n\n"), "an unknown fact"},
        {"half a file", good.substr(0, good.find("page")), "pages: the tools have 0"},
        {"nothing", "", "fonts: the tools have 0"},
    };
    for (const Case& file : cases) {
        const std::string found = Differences(file.text);
        const About about(file.what, [&] { return found; });
        CHECK(file.says.empty() ? found.empty() : Has(found, file.says));
        CHECK(std::count(found.begin(), found.end(), '\n') <= 2);
    }
}

// The tools and the launcher each know the letter tables, the ids a mod can have and the values the game fills in.
void SameRules() {
    const ToolsRun* made = TheTools();
    if (!made) {
        return;
    }
    {
        const std::string text = Read(made->folder() / "facts.txt"), differences = Differences(text);
        const About about("facts.txt", [&] { return differences; });
        CHECK(differences.empty());
        CHECK(!Has(text, "\r")); // the same bytes on every system
        CHECK(ReadToolFacts(text).ids.size() > 40);
    }
    const std::vector<std::string> cases = Split(Read(made->folder() / "formats.txt"), '\x1e');
    CHECK(cases.size() > 10);
    for (const std::string& line : cases) {
        std::vector<std::string> parts = Split(line, '\x1f');
        const std::string text = parts.front();
        parts.erase(parts.begin());
        if (parts == std::vector<std::string>{""}) {
            parts.clear();
        }
        const About about("\"" + text + "\"");
        const std::vector<std::string_view> found = FormatSpecifiers(text);
        CHECK(std::vector<std::string>(found.begin(), found.end()) == parts);
    }
}

constexpr Scenario kScenarios[] = {
    {101, "the localization tools on a made-up game", Tools},
    {127, "their mod installed and read by the game", WholeWay},
    {161, "their mod with letters of its own", ModWithLetters},
    {128, "the tools and the launcher follow the same rules", SameRules},
    {215, "what is read from the tools, and what is not taken for it", ReadingFacts},
};

} // namespace

int main() {
    const int code = RunScenarios("localization", kScenarios);
    tools.reset();
    return code;
}
