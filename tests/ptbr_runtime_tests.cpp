// The Portuguese (Brazil) translation in the port: its corpus, letters, pictures and log from the settings file to the bytes
// the running game reads, on made-up games of every region. Without a graphics card, a window or the game.
#include "game_text.h"
#include "ptbr_font_rules.h"
#include "ptbr_observation_rules.h"
#include "ptbr_rules.h"

#include "announced.h"
#include "exit_game_assets.h"
#include "supervised.h"
#include "incident_report.h"
#include "mods/mod_import.h"
#include "cheats.h"
#include "trophy_content.h"

using namespace ptbr;

extern "C" {
uintptr_t runtime_lookup(const void*, size_t, const char*) { return 0; }
int32_t runtime_guest_errno(int error) { return error; }
int32_t* runtime_errno(void) {
    static thread_local int32_t value;
    return &value;
}
}

namespace {

template <Rule rule> void Holds() {
    const int left = left_behind;
    const std::string problem = rule();
    if (!problem.empty()) std::printf("  %s\n", Masked(problem).c_str());
    CHECK(problem.empty());
    CHECK(left_behind == left);
}

void CorpusFiles() {
    Corpus corpus = CorpusFor();
    corpus.sources["japanese"][kTips]["tips-0000000000-0"] = IdOf(kTips, Tips("English")[0]);
    const TextCorpus loaded = corpus.Load();
    CHECK(loaded.errors.empty() && loaded.released && loaded.size() == TextsOf(corpus) && loaded.letters == kBrazilian);
    CHECK(loaded.texts.at(kMessages).at(IdOf(kMessages, Messages("English")[5])).text == kNewMessages.at(5));
    CHECK(loaded.sources.at("japanese").at(kTips).size() == 1);
    corpus.texts[kTips].begin()->second.state = "stale";
    CHECK(corpus.Load().size() == TextsOf(corpus) - 1); // kept, not shown
    corpus.texts[kTips].begin()->second.state = "someday";
    CHECK(corpus.Load().errors.size() == 1 && !PortugueseBrazilOffered(corpus.Load()));

    for (const char* broken : {"", "[]", "{\"format\": 2}", "{\"format\": 1, \"table\": \"fms/tips.fms\"}", "{\"format\": 1, \"table\": \"x.fms\", \"entries\": {\"a\": {\"text\": \"\", \"state\": \"translated\"}}}",
                               "{\"format\": 1, \"table\": \"x.fms\", \"entries\": {\"a\": {\"text\": \"b\"}}}"}) {
        const About about(broken);
        Corpus with = CorpusFor();
        with.more = {{"broken.json", broken}};
        CHECK(with.Load().errors.size() == 1);
        CHECK(!PortugueseBrazilOffered(with.Load()));
    }
    Corpus twice = CorpusFor();
    twice.more = {{"again.json", "{\"format\": 1, \"table\": \"fms/tips.fms\", \"entries\": {}}"}};
    CHECK(twice.Load().errors.size() == 1);
    CHECK(LoadTextCorpus({}).errors.size() == 1);
}

// The corpus in the program: readable, finished and offered.
void EmbeddedCorpus() {
    const TextCorpus corpus = LoadTextCorpus(EmbeddedCorpusFiles());
    for (const std::string& error : corpus.errors) std::printf("  %s\n", error.c_str());
    CHECK(corpus.errors.empty());
    CHECK(LettersOf(corpus.letters) == LettersOf(kBrazilian));
    CHECK(corpus.released && corpus.size() > 0 && PortugueseBrazilOffered());
    CHECK(PortugueseBrazilUiText().errors.empty());
}

// English words that no Portuguese message of the port has.
bool HasEnglish(const std::string& text) {
    static const std::set<std::string> kWords = {"the", "and", "is", "are", "was", "not", "cannot", "has", "have", "its", "it", "this", "that", "with", "file", "folder", "package", "game", "installed", "nothing", "again", "mod's", "you", "your", "than"};
    std::string word;
    for (const char c : text + " ") {
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '\'' || (c & 0x80)) word += char(std::tolower(static_cast<unsigned char>(c)));
        else if (kWords.contains(std::exchange(word, {}))) return true;
    }
    return false;
}

// The translated batches as the program carries them, and the port's rows for what is composed at run time.
void TranslatedBatches() {
    const TextCorpus corpus = LoadTextCorpus(EmbeddedCorpusFiles());
    CHECK(corpus.errors.empty() && corpus.size() >= 5505 + 8370 + 7583 + 6591 + 2090);
    for (const char* language : {"japanese", "tchinese", "schinese"}) {
        const About about(language);
        REQUIRE(corpus.sources.contains(language) && corpus.own.contains(language));
        CHECK(corpus.sources.at(language).at(kStory).size() > 8000 && !corpus.own.at(language).empty());
        CHECK(!corpus.unlinked.contains(language) || corpus.unlinked.at(language).empty());
    }
    const UiTextTable& rows = PortugueseBrazilUiText();
    CHECK(rows.errors.empty() && rows.rows.size() >= 900);
    SetActiveLanguage(kPortugueseBrazilKey);
    CHECK(Tr("Back") == std::string("Voltar") && Tr("Controls") == std::string("Controles") && Tr("Platinum") == std::string("Platina"));
    CHECK(Tr("Hidden Trophy") == std::string("Troféu oculto"));
    // Pages, buttons and labels of one word, which are no sentences to look for in the sources.
    for (const char* word : {"Play", "Display", "Graphics", "Gameplay", "Cheats", "Trophies", "Bug Report", "About", "Quit", "Save", "Reset", "Cancel", "Remove", "Show", "Preview", "Sending...", "Finishing...", "Loading...",
                             "Controller", "Keyboard", "Diagnostics", "Platform", "Libraries", "Replace", "Home", "Desktop", "Documents", "Computer", "Unavailable", "English", "French", "German", "Italian",
                             "Spanish", "Japanese", "Traditional Chinese", "Simplified Chinese", "Size", "Submitted", "Description", "Updated", "New", "Investigating", "Fixed", "Duplicate", "Closed", "Off", "On",
                             "1. Report the problem", "2. Choose one game log", "3. Preview what will be sent", "4. Send", "Settings saved."}) {
        const About about(word);
        CHECK(std::string(TranslateLauncherText(word)) != word);
    }
    CHECK(!HasEnglish(TranslateLauncherText("Version 1.0")) && std::string(Tr("by")) == "por" && std::string(Tr("for")) == "para");
    CHECK(LogDateText(86400 * 40).find('/') != std::string::npos);
    CHECK(TrValue("Russian Translation cannot be enabled") == "Não foi possível ativar Russian Translation");
    SetActiveLanguage("english");
    CHECK(Tr("Back") == std::string("Back") && LogDateText(86400 * 40).starts_with("Feb "));
}

// Every text of the translation is shown whole, however narrow the place: with a font that has the letters the port adds.
void NothingIsCutInTheGame() {
    const TextCorpus corpus = LoadTextCorpus(EmbeddedCorpusFiles());
    const auto width = [](uint32_t code) { return code > 0xFFFF ? -1 : code >= 0x2E80 ? 48 : code == ' ' ? 10 : 20; };
    size_t texts = 0, wrong = 0;
    for (const auto& [table, entries] : corpus.texts) {
        for (const auto& [id, entry] : entries) {
            for (const int room : {0, 420, 760, 1200}) {
                const game_text::Shown shown = game_text::LayOut(entry.text, width, room);
                const std::string lost = game_text::WhatIsLost(entry.text, shown);
                ++texts;
                if (lost.empty() || ++wrong > 5) continue;
                const About about(id + " in " + std::to_string(room) + ": " + lost);
                CHECK(lost.empty());
            }
        }
    }
    CHECK(texts > 4 * 28000 && wrong == 0);
}

// The comparison notices a word, a line, a letter or a half of the text that is not shown.
void WhatIsCutIsNoticed() {
    const auto width = [](uint32_t code) { return code == ' ' ? 10 : 20; };
    const std::string text = "Uma ação difícil\nque ninguém viu até o fim";
    const auto lost = [&](const std::function<void(game_text::Shown&)>& cut) {
        game_text::Shown shown = game_text::LayOut(text, width, 200);
        cut(shown);
        return game_text::WhatIsLost(text, shown);
    };
    CHECK(lost([](game_text::Shown&) {}).empty());
    CHECK(game_text::LayOut(text, width, 200).lines.size() > 3 && game_text::LayOut(text, width, 200).widest <= 200 + 20);
    CHECK(game_text::LayOut(text, width, 0).lines.size() == 2);
    CHECK(!lost([](game_text::Shown& shown) { shown.lines.pop_back(); }).empty());
    CHECK(!lost([](game_text::Shown& shown) { shown.lines.back().pop_back(); }).empty());
    CHECK(!lost([](game_text::Shown& shown) { shown.lines.front().erase(1, 1); }).empty());
    CHECK(!lost([](game_text::Shown& shown) { shown.lines.erase(shown.lines.begin() + 1); }).empty());
    const auto without = [](uint32_t code) { return code == 0xE7 ? -1 : 20; };
    CHECK(game_text::WhatIsLost(text, game_text::LayOut(text, without, 200)).starts_with("character 5 of "));
    const std::string word(60, 'a');
    CHECK(game_text::LayOut(word, width, 200).lines.size() == 1 && game_text::WhatIsLost(word, game_text::LayOut(word, width, 200)).empty());
    std::string many;
    for (int i = 0; i < 60; ++i) many += "palavras ";
    CHECK(game_text::LayOut(many, width, 100).breaks == game_text::kMostBreaks && game_text::WhatIsLost(many, game_text::LayOut(many, width, 100)).empty());
    CHECK(game_text::LayOut("Use @#(2) aqui", width, 0).widest < game_text::LayOut("Use @x(2) aqui", width, 0).widest);
}

// The program holds the repository's files byte for byte, and its stamps are theirs: no list, text or picture of an older build.
void TheProgramHasTheseResources() {
    const fs::path language = PathFromUtf8(TSR_SOURCE_DIR) / "localization" / "pt-BR";
    const auto in = [&](std::initializer_list<const char*> folders, std::string_view kind) {
        std::map<std::string, std::string> files;
        for (const char* folder : folders) {
            for (const auto& entry : fs::directory_iterator(language / folder)) {
                if (Utf8(entry.path().extension()) == kind) files[Utf8(entry.path().filename())] = Read(entry.path());
            }
        }
        return files;
    };
    const auto same = [&](std::span<const EmbeddedFile> held, std::map<std::string, std::string> files, std::string_view stamp) {
        std::set<std::string> lines;
        for (const auto& [name, contents] : files) lines.insert(Sha256(contents) + " " + name + "\n");
        std::string joined;
        for (const std::string& line : lines) joined += line;
        CHECK(stamp.ends_with(" " + Sha256(joined)));
        CHECK(held.size() == files.size());
        for (const EmbeddedFile& file : held) {
            const About about(file.name);
            const auto found = files.find(file.name);
            CHECK(found != files.end() && found->second == Text(CorpusFileBytes(file)));
        }
    };
    std::map<std::string, std::string> texts = in({"texts", "sources"}, ".json");
    texts["language.json"] = Read(language / "language.json");
    const auto [texts_stamp, pictures_stamp] = EmbeddedStamps();
    same(EmbeddedCorpusFiles(), texts, texts_stamp);
    same(ActiveVisualFiles(), in({"visual"}, ".pic"), pictures_stamp);
    CHECK(PortugueseBrazilOffered() && texts.size() > 20 && ActiveVisualFiles().size() >= 50);
}

// Every way an import can end, with each reason it can give, reads in Portuguese from the first word to the last.
void ImportResultsInPortuguese() {
    CHECK(HasEnglish("Falta the arquivo") && HasEnglish("nada: Nothing") && !HasEnglish("Não há espaço para o mod."));
    const std::vector<std::string> reasons = {
        "", "eboot.bin is missing.", "eboot.bin is damaged.", "The installed game's archives cannot be read.", "It changes more than one language of the game.",
        "It changes the letters of more than one language of the game.", "The folder is one the game uses. Choose a folder outside of it.", "It has links or special files: a/b.lnk",
        "Install the X9 game first.", "ROBO_US.CPK cannot be read.", "ROBO_US.CPK is cut off.", "fms/tips.fms cannot be unpacked.", "fms/tips.fms has an impossible size.",
        "CUSA1 1.00 does not have the language it replaces."};
    SetActiveLanguage(kPortugueseBrazilKey);
    struct Restore {
        ~Restore() { SetActiveLanguage("english"); }
    } restore;
    for (int status = 0; status <= int(mods::ImportStatus::kPathTooLong); ++status) {
        for (const InstallSource source : {InstallSource::kPackage, InstallSource::kFolder}) {
            for (const std::string& reason : reasons) {
                mods::ImportResult result;
                result.status = mods::ImportStatus(status);
                result.source = source;
                result.reason = reason;
                result.name = "X1";
                result.version = "1.0";
                result.region = "X9";
                result.made_for = "X2";
                result.builds = {"X3", "X4"};
                result.installed = {"X5"};
                result.space_needed = 3u << 20;
                const InstallMessage message = mods::DescribeImport(result);
                const std::string title = TranslateLauncherText(message.title.c_str()), text = TranslateLauncherText(message.text.c_str());
                const About about(std::to_string(status) + ": " + title + ": " + text);
                CHECK(title != message.title && !HasEnglish(title));
                CHECK(text != message.text && !HasEnglish(text));
            }
        }
    }
}
// The cheats' names, descriptions and values, as both menus show them.
void CheatsInPortuguese() {
    SetActiveLanguage(kPortugueseBrazilKey);
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const CheatInfo* cheat = cheat_info(CheatId(id));
        const About about(cheat->name);
        CHECK(!HasEnglish(TranslateLauncherText(cheat->name)) && !HasEnglish(TranslateLauncherText(cheat->description)));
        CHECK(std::string(TranslateLauncherText(cheat->description)) != cheat->description);
    }
    SetActiveLanguage("english");
}
// A row holds what the player can read whole: letters of the port's fonts, no broken spacing and no word longer than a button.
void EveryRowIsWellFormed() {
    for (const UiTextRow& row : PortugueseBrazilUiText().rows) {
        const About about(row.english);
        const auto codes = CodePoints(row.text);
        REQUIRE(codes.has_value());
        CHECK(std::ranges::all_of(*codes, [](uint32_t code) { return code == '\n' || (code >= ' ' && code < 0x7F) || (code > 0xA0 && code < 0x100) || (code >= 0x2010 && code <= 0x2026) || code == 0x2190 || code == 0x2192; }));
        CHECK(row.text.find("  ") == std::string::npos || row.english.find("  ") != std::string::npos);
        CHECK(std::isspace(static_cast<unsigned char>(row.english.back())) != 0 || std::isspace(static_cast<unsigned char>(row.text.back())) == 0);
        CHECK(row.text.ends_with(' ') == row.english.ends_with(' ') && row.text.starts_with(' ') == row.english.starts_with(' '));
        CHECK(row.text.ends_with("...") == row.english.ends_with("...") || !row.english.ends_with("..."));
    }
}

// The launcher's trophy page takes the set's names from the corpus, by the text itself.
void TrophyTexts() {
    constexpr const char* kTable = "fms/dbtrophylist.fms";
    Corpus corpus;
    corpus.Add(kTable, "First Step", "Primeiro passo");
    corpus.Add(kTable, "Second Step", "Segundo passo").state = "blocked";
    const TextCorpus loaded = corpus.Load();
    CHECK(CorpusTranslation(loaded, kTable, "First Step") == "Primeiro passo");
    CHECK(CorpusTranslation(loaded, kTable, "Second Step").empty() && CorpusTranslation(loaded, kTable, "Third Step").empty());
    CHECK(CorpusTranslation(loaded, "fms/tips.fms", "First Step").empty());

    UseCorpusForTests(&loaded);
    const auto by_text = [](const char* english) { return TrophyTranslation("NPWR00000_00", 0, TrophyPart::kName, english); };
    CHECK(by_text("First Step") == "Primeiro passo" && by_text("Third Step").empty());
    UseCorpusForTests(nullptr);
    ReleaseTextCorpus();
    CHECK(by_text("First Step").empty() && !TextCorpusIsLoaded()); // the page leaves the large texts alone
    const std::span<const EmbeddedFile> files = EmbeddedCorpusFiles();
    const auto own = std::ranges::find_if(files, [](const EmbeddedFile& file) { return std::string_view(file.name) == "dbtrophylist.json"; });
    REQUIRE(own != files.end());
    const TextCorpus names = LoadTextCorpus({&*own, 1});
    CHECK(names.texts.contains(kTable) && names.size() > 50);
}

// The Asian edition's pack has no English: each trophy's own translation is found by its number, and a hidden one stays hidden.
void TrophiesOfOtherLanguages() {
    constexpr int kTrophies = 56;
    const std::string set = "NPWR16758_00", japanese = "全てのトロフィーを獲得！";
    std::set<std::string> found;
    SetActiveLanguage(kPortugueseBrazilKey);
    for (int id = 0; id < kTrophies; ++id) {
        for (const TrophyPart part : {TrophyPart::kName, TrophyPart::kDetail}) {
            const About about("trophy " + std::to_string(id));
            trophies::TrophyRow row{.id = id, .name = japanese, .detail = japanese};
            const std::string text = TrophyText(set, row, part);
            CHECK(!text.empty() && text != japanese && found.insert(text).second);
            row.masked = true;
            row.name = trophies::kHiddenTrophyName, row.detail = trophies::kHiddenTrophyDetail;
            const std::string hidden = part == TrophyPart::kName ? row.name : row.detail;
            CHECK(TrophyText(set, row, part) == Tr(hidden) && Tr(hidden) != hidden);
        }
    }
    CHECK(TrophyTranslation(set, 0, TrophyPart::kName, japanese) == "13 Sentinels: Aegis Rim");
    CHECK(TrophyTranslation(set, 0, TrophyPart::kDetail, japanese) == "Todos os troféus conquistados!");
    for (const int id : {-1, kTrophies, 1 << 30}) CHECK(TrophyTranslation(set, id, TrophyPart::kName, japanese).empty());
    CHECK(TrophyTranslation("NPWR00001_00", 0, TrophyPart::kName, japanese).empty());
    SetActiveLanguage("japanese");
    CHECK(TrophyText(set, {.id = 1, .name = japanese, .detail = japanese}, TrophyPart::kName) == japanese);
    SetActiveLanguage("english");
}

constexpr int kReadsWhileExiting = 9000, kReadTheSame = 42;
fs::path own_program;

struct ExitReads {
    std::string archive, expected;
    ~ExitReads() {
        if (!expected.empty()) std::_Exit(Game::Guest(archive) == expected ? kReadTheSame : 1);
    }
};
// Made before the port's own objects, so it is destroyed after them.
__attribute__((init_priority(101))) ExitReads exit_reads;

int ReadWhileExiting() {
    crash::Watch();
    Game& game = *new Game;
    const std::string pictures = PicturePackOf(kButtons, {{Texture("buttons"), Texture("buttons", 2048) + std::string(2048, 'P')}});
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, pictures);
    const std::string expected = Game::Guest("ROBO_US.CPK");
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, pictures); // the picture is not made yet
    if (!game.observed()) return 1;
    exit_reads.archive = "ROBO_US.CPK", exit_reads.expected = expected;
    return 0;
}

// The game may call exit() while its other threads read.
void ReadsOutliveTheDestructors() {
    const TempFolder temp;
    const std::string folder = Utf8(temp.path());
    const Environment tmp("TMP", folder), temporary("TEMP", folder), tmpdir("TMPDIR", folder);
    const ChildRun run = RunChild(own_program, {kReadsWhileExiting}, [](const std::string& line) { std::printf("  %s\n", line.c_str()); });
    const About about("code " + std::to_string(run.code));
    CHECK(run.code == kReadTheSame);
}

void UiTexts() {
    const UiTextTable table = ParseUiTextTable("Play\tJogar\nCannot write %s.\tNão foi possível gravar %s.\n%s of %s\t%s de %s\nLine\\nbreak\tQuebra\\nde linha\r\n");
    CHECK(table.errors.empty() && table.rows.size() == 4);
    UseUiTextForTests(&table);
    CHECK(Tr("Play") == std::string("Play"));
    SetActiveLanguage(kPortugueseBrazilKey);
    CHECK(PortugueseBrazilSelected() && Tr("Play") == std::string("Jogar") && Tr("Line\nbreak") == std::string("Quebra\nde linha"));
    const char* own = "Never translated";
    CHECK(Tr(own) == own && Tr(static_cast<const char*>(nullptr)) == nullptr);
    CHECK(TrValue("Cannot write C:\\a%s.txt.") == "Não foi possível gravar C:\\a%s.txt." && TrValue("Cannot write .") == "Cannot write ." && TrValue("2 of 3") == "2 de 3");
    const char* composed = TranslateLauncherText("Cannot write a.");
    CHECK(composed == std::string("Não foi possível gravar a.") && TranslateLauncherText("Cannot write a.") == composed);
    std::vector<std::thread> readers;
    std::atomic<int> wrong{0};
    for (int i = 0; i < 4; ++i) {
        readers.emplace_back([&] {
            for (int k = 0; k < 2000; ++k) wrong += TranslateLauncherText(("Cannot write " + std::to_string(k % 50) + ".").c_str()) != "Não foi possível gravar " + std::to_string(k % 50) + ".";
        });
    }
    for (std::thread& reader : readers) reader.join();
    CHECK(!wrong);
    SetActiveLanguage("english");
    CHECK(Tr("Play") == std::string("Play"));
    UseUiTextForTests(nullptr);
    for (const char* bad : {"Play\n", "Play\tJogar\tmais\n", "Play\t\n", "%s has %d\t%s tem %s\n", "Play\tJogar\nPlay\tTocar\n", "a\\q\tb\n"}) {
        const About about(bad);
        CHECK(ParseUiTextTable(bad).errors.size() == 1);
    }
}

// a + U+0303 as some editors save it, and as the fonts have it.
void Decomposed() {
    CHECK(Composed("Sa\xCC\x83o, ac\xCC\xA7" "a\xCC\x83o, voce\xCC\x82") == "São, ação, você");
    CHECK(Composed("São") == "São" && Composed("x\xCC\x83") == "x\xCC\x83" && Composed("") == "" && Composed("a\xCC") == "a\xCC");
    Game game;
    Corpus corpus;
    corpus.Add(kTips, Tips("English")[3], "Na\xCC\x83o: @#(2)");
    game.Start(corpus);
    CHECK(game.Texts(kTips)[3] == "Não: @#(2)");
}

// A text of any length is laid, and each one that is wider than every official text of its place is noted.
void Lengths() {
    Game game;
    for (const double share : {0.0, 0.10, 0.25, 0.50, 1.00, 20.0}) {
        const About about("longer by " + std::to_string(int(share * 100)) + "%");
        Corpus corpus;
        std::map<size_t, std::string> texts;
        const std::vector<std::string> own = Messages("English");
        for (size_t i = 0; i < own.size(); i += 3) {
            texts[i] = own[i] + std::string(size_t(double(own[i].size()) * share), 'a') + "ã";
            corpus.Add(kMessages, own[i], texts[i]);
        }
        game.Start(corpus);
        CHECK(game.Texts(kMessages) == With(own, texts));
        CHECK(share < 20 || LinesOf(game.log, "PTBR_TEXT_OVERFLOW").size() == texts.size());
    }
}

// Nine builds, each with its own archives and native texts.
void EveryBuild() {
    for (const GameBuild& build : All()) {
        const std::string key = BuildKey(build);
        const About about(key);
        Game game(key);
        const std::string own = game.native == "japanese" ? "Japanese" : game.native == "tchinese" ? "Chinese" : "English";
        const bool english = own == "English";
        const size_t messages = english && key.substr(10) != "1.00" ? kMessages101 : kMessages100;
        Corpus corpus = CorpusFor("English", messages);
        if (!english) {
            for (const auto& [index, text] : kNewTips) corpus.sources[game.native][kTips][IdOf(kTips, Tips(own)[index])] = IdOf(kTips, Tips("English")[index]);
        }
        CHECK(game.Start(corpus) == LanguageNamed(build, game.native)->ps4_id);
        CHECK(game.Texts(kTips) == With(Tips(own), kNewTips));
        CHECK(!english || game.Texts(kMessages) == With(Messages(own, messages), kNewMessages));
        CHECK(game.Entry("gui/title.ftx") == Texture("title") && game.FilesIntact());
        CHECK(FieldOf(SummaryOf(game.Report()), "Build") == key);
    }
}

// Chosen, played, changed to another language and back: nothing of the translation stays behind.
void ChangingTheLanguage() {
    Game game;
    const Corpus corpus = CorpusFor();
    game.Start(corpus);
    CHECK(ShowsTranslation(game, "English").empty());
    game.Start(corpus, {{kTextLanguageKey, "english"}});
    CHECK(ShowsOwnGame(game).empty() && !game.observed() && LinesOf(game.log, "PTBR").empty());
    game.Start(corpus);
    CHECK(ShowsTranslation(game, "English").empty());
    CHECK(LauncherSettings(game.settings_file()).Get(kTextLanguageKey) == "portuguese_brazil");
    Write(game.settings_file(), "text_language = klingon\n");
    CHECK(LauncherSettings(game.settings_file()).Get(kTextLanguageKey) != "klingon");
}

// Asked for in detail, the log tells each file the game reads once and whose it is; of an official language it tells nothing.
void LogOfEveryRead() {
    const Environment asked(kLogVariable, "detail");
    Game game;
    game.Start(CorpusFor());
    CHECK(game.observed());
    // A file is told once, so the first reads are the ones to look at.
    std::string shown;
    const std::string first = game.LogOf([&] { shown = ShowsTranslation(game, "English"); }), again = game.LogOf([&] { game.Entry(kStory); });
    const std::vector<std::string> reads = LinesOf(first, "PTBR_RESOURCE_READ");
    const About about(first);
    CHECK(shown.empty() && reads.size() >= 6);
    CHECK(std::ranges::all_of(reads, [](const std::string& line) { return FieldOf(line, "from") == "translation" || FieldOf(line, "records") == "0"; }));
    CHECK(std::set<std::string>(reads.begin(), reads.end()).size() == reads.size() && LinesOf(again, "PTBR_RESOURCE_READ").empty());
    CHECK(FieldOf(SummaryOf(game.Report()), "EffectiveLanguage") == "portuguese_brazil");
    CHECK(game.Start(CorpusFor(), {{kTextLanguageKey, "english"}}) == -1);
    CHECK(!game.observed() && LinesOf(game.log, "PTBR").empty());
}

// Every official language of every version, chosen after Portuguese (Brazil) and with its log asked for: the game's files,
// letters and code are as they were, nothing watches it, and the port's texts and the title's own labels did not change.
void OfficialLanguagesAreLeftAlone() {
    const Environment asked(kLogVariable, "detail");
    const Corpus corpus = CorpusFor();
    size_t languages = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        Game game(BuildKey(build));
        const std::string ini = Utf8(game.settings_file());
        for (const TextLanguage& language : build.text_languages) {
            const About about(BuildKey(build) + " " + std::string(language.key));
            game.Start(corpus);
            CHECK(SessionLog() != nullptr);
            CHECK(game.Start(corpus, {{kTextLanguageKey, std::string(language.key)}, {kReplacedLanguageKey, ""}}) == -1);
            tsr_ui_language_start(ini.c_str());
            CHECK(laid.empty() && !game.observed() && !SessionLog() && !tsr_ptbr_texts() && LinesOf(game.log, "PTBR").empty());
            CHECK(game.image == game.fonts.image && game.ArchivesAsOnDisk() && game.FilesIntact());
            CHECK(!PortugueseBrazilSelected() && std::string_view(Tr("Text Language")) == "Text Language");
            CHECK(GameLanguagePreference(LauncherSettings(game.settings_file())) == language.key);
            ++languages;
        }
    }
    CHECK(languages >= 5 * 5 + 3 + 2);
    // The labels of the eight official languages, as they were before the translation: the end of the file but its checksum.
    constexpr size_t kOfficialLabels = 621336, kChecksum = 4;
    size_t size = 0;
    const uint8_t* const labels = exit_game_embedded_asset(&size);
    REQUIRE(labels && size > kOfficialLabels + kChecksum);
    CHECK(Sha256Hex(std::span(labels + size - kChecksum - kOfficialLabels, kOfficialLabels)) == "7bb1de9122e01597c31bde1c0d86bbe08eb64f8ad730df87e9ab3cc8800601e5");
}

// The report is made in the middle of a game when it is a partial one, so it has to be a matter of milliseconds.
void CostOfTheReport() {
    std::vector<std::string> own;
    std::map<size_t, std::string> translated;
    for (size_t i = 0; i < 32000; ++i) {
        const std::string number = std::to_string(i);
        own.push_back("English text " + number + (i % 20 ? "" : " with %d values"));
        translated[i] = "Texto em português " + number + (i % 20 ? "" : " com %d valores");
    }
    const TextRequests requests({MadeTable(kStory, own, translated)});
    for (uint32_t i = 0; i < own.size(); i += 2) Ask(requests, 0, i), Show(requests, i % 20 ? translated[i] : "Texto em português " + std::to_string(i) + " com 7 valores");
    const auto from = std::chrono::steady_clock::now();
    const TextRequests::Presented seen = requests.Look();
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from).count();
    std::printf("note: a report on %zu texts takes %lld ms, with %zu KB of at most %zu\n", own.size(), static_cast<long long>(took), requests.memory() >> 10, requests.most_memory() >> 10);
    CHECK(requests.list()->counts->strangers_lost == own.size() / 20 - requests.list()->stranger_places); // more texts with values than are kept
    CHECK(seen.records.asked == own.size() / 2 && seen.records.drawn > own.size() / 2 - 1600 && seen.lines.empty());
    CHECK(took < 2000 && requests.memory() < 5u << 20 && requests.most_memory() < 7u << 20);
    const TextRequests full({MadeTable(kStory, own, translated)});
    for (int i = 0; i < 1000; ++i) Show(full, "um texto comprido que nenhuma tabela do jogo tem, com muitas palavras diferentes para procurar em cada uma delas, de número " + std::to_string(i));
    const auto again = std::chrono::steady_clock::now();
    CHECK(full.Look().Drawn(TextClass::kUnknown) == 1000);
    const auto slowest = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - again).count();
    std::printf("note: a report with 1000 long texts of no table takes %lld ms\n", static_cast<long long>(slowest));
    CHECK(slowest < 4000);
}

// The end of the log is missing after a crash; what was printed before tells the same.
void AbruptEnd() {
    std::vector<std::string> lines;
    TranslationLog log([&](const std::string& line) { lines.push_back(line); });
    log.Start({});
    log.counts().prepared_records = 7;
    log.Add(PtbrEvent::kTextHit, "fms/a.fms", {{"table", "fms/a.fms"}, {"prepared", "7"}});
    CHECK(lines.size() == 3 && FieldOf(lines[2], "prepared") == "7");
    log.Summarize(true);
    REQUIRE(!lines.empty());
    CHECK(FieldOf(lines.back(), "State") == "running" && FieldOf(lines.back(), "PreparedRecords") == "7");
    CHECK(LogValue("a\nPTBR SUMMARY \"x\"") == "\"a?PTBR SUMMARY ?x?\"" && LogValue("") == "\"\"" && LogValue(std::string(500, 'a')).size() == 160);
    CHECK(LogValue(std::string(159, 'a') + "ã") == std::string(159, 'a'));
}

void CountsFromManyThreads() {
    std::vector<std::string> lines; // the log's own lock guards the sink
    TranslationLog log([&](const std::string& line) { lines.push_back(line); });
    std::vector<WatchedFile> files;
    for (int i = 0; i < 200; ++i) files.push_back({"ROBO_US.CPK", "fms/t" + std::to_string(i) + ".fms", uint64_t(i) * 1000, 900, 2, true});
    log.Watch(files);
    std::vector<std::thread> readers;
    for (unsigned seed = 0; seed < 8; ++seed) {
        readers.emplace_back([&, seed] {
            for (unsigned i = 0; i < 20000; ++i) log.OnRead("/app0/robo_us.cpk", (i * 7919ull + seed) % 200 * 1000, 10);
        });
    }
    for (std::thread& reader : readers) reader.join();
    log.OnRead("/app0/other.cpk", 0, 10);
    log.OnRead("/app0/ROBO_US.CPK", 900, 100); // between two files
    log.OnRead("/app0/ROBO_US.CPK", 0, 0);
    CHECK(log.Count(PtbrEvent::kResourceRead) == 200 && log.Count(PtbrEvent::kArchiveRead) == 1);
    log.Summarize();
    REQUIRE(!lines.empty());
    CHECK(FieldOf(lines.back(), "ReadRecords") == "400" && FieldOf(lines.back(), "FilesRead") == "200");
}

// The translation's lines, however many, leave the ones of the mods in a report.
void ModsInAReport() {
    const TempFolder temp;
    const auto noise = [](size_t bytes, const char* what) {
        std::string text;
        for (int i = 0; text.size() < bytes; ++i) text += std::string(what) + " " + std::to_string(i) + " presented, nothing unusual here\n";
        return text;
    };
    std::string log = "13 Sentinels: Aegis Rim\nTSR: game build CUSA19620 1.00\n" + noise(100 * 1024, "early frame");
    for (int i = 0; i < 100; ++i) log += "PTBR_SOURCE table=fms/made-up-" + std::to_string(i) + ".fms records=\"100\" translated=\"100\" validated=\"100\"\n";
    log += "Mods: in use: made-up 1.0\n" + noise(700 * 1024, "late frame");
    GameLog game_log;
    game_log.path = temp.path() / "13_sentinels_aegis_rim_001.log";
    game_log.name = Utf8(game_log.path.filename());
    Write(game_log.path, log);
    ReportFacts facts;
    facts.launcher_version = "0.1.0";
    const auto package = BuildIncidentPackage("A mod does nothing.", game_log, facts, PrivateFacts());
    REQUIRE(package.has_value());
    const std::string& sent = package->Value("log_text");
    CHECK(sent.size() <= kMostLogBytes && !Has(sent, "late frame 0 "));
    CHECK(LinesOf(sent, "Mods: in use: made-up 1.0").size() == 1 && !LinesOf(sent, "PTBR_SOURCE").empty());
}

// A report has the translation's lines, without the list of files read and without the player's folders.
void InAReport() {
    Game game;
    game.Start(CorpusFor());
    std::string log = "13 Sentinels: Aegis Rim\nTSR: game build CUSA19620 1.00\n" + game.log + game.LogOf([&] { game.Entry(kTips); });
    for (int i = 0; log.size() < 700 * 1024; ++i) log += "frame " + std::to_string(i) + " presented, nothing unusual here\n";
    log += game.Report();
    const fs::path file = game.port.temp() / "13_sentinels_aegis_rim_001.log";
    Write(file, log);
    GameLog game_log;
    game_log.path = file;
    game_log.name = Utf8(file.filename());
    ReportFacts facts;
    facts.launcher_version = "0.1.0";
    facts.game_build = game.build.label;
    facts.cusa = game.build.title_id;
    facts.game_version = game.build.version;
    const auto package = BuildIncidentPackage("A dialogue shows the wrong words.", game_log, facts, PrivateFacts());
    REQUIRE(package.has_value());
    const std::string& sent = package->Value("log_text");
    CHECK(sent.size() <= kMostLogBytes && LinesOf(sent, "PTBR SUMMARY").size() == 1);
    for (const char* line : {"PTBR_INIT", "PTBR_BUILD", "PTBR_TEXT_HIT", "PTBR_OVERLAY_READY"}) {
        const About about(line);
        CHECK(!LinesOf(sent, line).empty());
    }
}

// What the disabled language costs a start: no archive opened, no observer, nothing kept.
void CostWhenOff() {
    Game game;
    const auto milliseconds = [&](const std::vector<std::pair<std::string, std::string>>& settings) {
        const auto start = std::chrono::steady_clock::now();
        game.Start(CorpusFor(), settings);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    const double off = milliseconds({{kTextLanguageKey, "english"}});
    CHECK(!game.observed() && laid.empty() && !SessionLog());
    const double on = milliseconds({{kTextLanguageKey, "portuguese_brazil"}});
    CHECK(SessionLog() != nullptr);
    std::printf("note: start of a made-up game: %.1f ms with the translation off, %.1f ms on\n", off, on);
}

constexpr Scenario kScenarios[] = {
    {1, "corpus files, whole and broken", CorpusFiles},
    {2, "the corpus in the program", EmbeddedCorpus},
    {3, "the launcher's and the menus' texts", UiTexts},
    {4, "only the chosen texts change", Holds<OnlyChosenTextsChange>},
    {5, "the files on disk stay as they are", Holds<FilesOnDiskStay>},
    {6, "what is lent to the file layer lives on", Holds<BuffersOutliveTheStart>},
    {7, "each archive is laid once", Holds<EachArchiveOnce>},
    {8, "filled-in values stay", Holds<ArgumentsStay>},
    {9, "and their kinds and order", Holds<ArgumentTypesStay>},
    {10, "markup and control characters", Holds<TokensStay>},
    {11, "characters without a letter, broken UTF-8", Holds<GlyphsAreKnown>},
    {12, "a refused text leaves the game's own", Holds<RefusedTextsStayOriginal>},
    {13, "ids follow the texts", Holds<IdsFollowTheTexts>},
    {14, "texts the version does not have", Holds<UnknownTextsChangeNothing>},
    {15, "Japan and Asia by their maps", Holds<RegionsUseTheirMap>},
    {16, "a text of one version alone", Holds<BuildsHaveTheirOwnText>},
    {17, "the letters western fonts lack", Holds<WesternLetters>},
    {18, "the letters Japanese and Asian fonts lack", Holds<AsianLetters>},
    {19, "the letters reach the game's memory and pictures", Holds<LettersReachTheGame>},
    {20, "a full atlas", Holds<FullAtlasIsRefused>},
    {21, "fonts of another version", Holds<OtherFontsAreRefused>},
    {22, "composed and decomposed letters", Decomposed},
    {23, "translated pictures", Holds<PicturesAreReplaced>},
    {24, "pictures of another version", Holds<PicturesOfOtherVersionsStay>},
    {25, "the title stays the port's", Holds<TitleStaysThePorts>},
    {26, "mods keep their files", Holds<ModsKeepTheirFiles>},
    {27, "translation mods come first", Holds<TranslationModsComeFirst>},
    {28, "no room for overlays", Holds<NoRoomForOverlays>},
    {29, "nothing is left half done", Holds<NothingIsLeftHalfDone>},
    {30, "reads of any part", Holds<PartialReadsAgree>},
    {31, "reads from several threads", Holds<ReadsDoNotDisturbEachOther>},
    {32, "the summary's numbers", Holds<SummaryTellsTheTruth>},
    {33, "a file read again is not logged again", Holds<ReadsAreLoggedOnce>},
    {34, "nothing private in the log", Holds<LogsHoldNothingPrivate>},
    {35, "not offered before the release", Holds<NotOfferedBeforeTheRelease>},
    {36, "texts of any length", Lengths},
    {37, "the nine builds", EveryBuild},
    {38, "another language and back", ChangingTheLanguage},
    {39, "every read in the log, and none in an official language", LogOfEveryRead},
    {40, "a run that ends abruptly", AbruptEnd},
    {41, "counting from many threads", CountsFromManyThreads},
    {42, "the lines in a report", InAReport},
    {43, "the cost of the language that is off", CostWhenOff},
    {44, "dashes the fonts lack", Holds<DashesAreLent>},
    {45, "the states of a translation", Holds<StatesDecideWhatIsShown>},
    {46, "a table that only one version has, with texts of another", Holds<TablesOnlyOneVersionHas>},
    {47, "texts of more lines than the game's", Holds<LargeTextsAreTold>},
    {48, "the texts the game asks for", Holds<RequestsAreTold>},
    {49, "long lists of requests", Holds<LongListsAreWhole>},
    {50, "started and ended many times", Holds<ManyStartsLeaveNothing>},
    {51, "either Chinese in the place of the one chosen before", Holds<BothChineseKeepTheirPlace>},
    {52, "offered as it is distributed", Holds<OfferedAsDistributed>},
    {53, "the numbers the game fills in stay", Holds<FilledNumbersStay>},
    {54, "the translated batches in the program", TranslatedBatches},
    {55, "the trophy page's texts", TrophyTexts},
    {123, "trophies of a pack without English", TrophiesOfOtherLanguages},
    {56, "texts and links of one edition or version", Holds<EditionsHaveTheirOwnTexts>},
    {57, "broken texts of one edition", Holds<BrokenOwnTextsAreErrors>},
    {58, "percent signs of other languages", Holds<PercentSignsOfOtherLanguages>},
    {59, "messages of several sentences", Holds<SentencesAreTranslatedOneByOne>},
    {60, "sentences inside a message", Holds<ValuesThatAreSentencesToo>},
    {61, "short rows take numbers only", Holds<ShortRowsTakeNumbersOnly>},
    {62, "every end of an import in Portuguese", ImportResultsInPortuguese},
    {63, "the cheats in Portuguese", CheatsInPortuguese},
    {64, "every row of the port's texts", EveryRowIsWellFormed},
    {65, "the chosen controller icons on redrawn pictures", Holds<RedrawnPicturesKeepTheChosenIcons>},
    {66, "parts of a redrawn picture", Holds<RedrawnPicturesInParts>},
    {67, "damaged picture packs", Holds<DamagedPacksAreRefused>},
    {68, "the memory of redrawn pictures", Holds<PicturesDoNotFillTheMemory>},
    {69, "a picture that cannot be read", Holds<UnreadablePicturesAreTold>},
    {70, "a mod's font that has every letter", Holds<WholeFontOfAModIsUsed>},
    {71, "a mod's font that lacks letters", Holds<FontOfAModIsCompleted>},
    {72, "letters that a mod's font leaves blank", Holds<BlankLettersOfAModAreAdded>},
    {73, "a mod's font that cannot take the letters", Holds<UnfitFontsAreLeftOut>},
    {74, "font mods turned on, updated and removed", Holds<FontModsComeAndGo>},
    {75, "several font mods", Holds<SeveralFontMods>},
    {76, "a translation mod with its own font", Holds<TranslationModsKeepTheirFont>},
    {77, "letter records of a mod", Holds<LetterRecordsOfAMod>},
    {79, "every translated text shown whole", NothingIsCutInTheGame},
    {80, "what is cut in the game is noticed", WhatIsCutIsNoticed},
    {81, "the resources in the program are the repository's", TheProgramHasTheseResources},
    {82, "marks where the letter's cell has no room for them", Holds<LettersInLowCells>},
    {83, "only Portuguese reads the translation", Holds<OnlyPortugueseReadsTheTranslation>},
    {84, "compressed texts, whole or refused", Holds<CompressedTextsAreWholeOrRefused>},
    {85, "characters proven by the game's own texts", Holds<GlyphsOfTheGamesTexts>},
    {78, "the font the launcher tells about", Holds<TheLauncherKnowsWhichFont>},
    {86, "mods of a running game", Holds<ModsOfARunningGameStayWhole>},
    {87, "a log that cannot read the game's files", Holds<LogFailuresChangeNothing>},
    {90, "tables the log cannot read", Holds<UnreadableTablesChangeNothing>},
    {91, "archives that cannot be read before the translation is in place", Holds<UnreadableGamesAreNotTranslated>},
    {89, "the lines of the mods in a report", ModsInAReport},
    {92, "texts asked for and not drawn", Holds<RequestsAreNotDrawn>},
    {93, "texts that were drawn", Holds<DrawnTextsAreObserved>},
    {94, "names, signs and empty texts", Holds<KeptAndEmptyTextsAreNoProblem>},
    {95, "English on the screen", Holds<EnglishOnTheScreenIsTold>},
    {96, "untranslated texts on the screen", Holds<UntranslatedTextsAreTold>},
    {97, "texts with values", Holds<FilledInTextsAreKnown>},
    {98, "texts of no table", Holds<StrangeTextsAreUnknown>},
    {99, "the same words in two records", Holds<EqualTextsAreNoFalseAlarm>},
    {100, "tables that cannot be told apart", Holds<AlikeTablesAreOne>},
    {101, "the numbers of session 094", Holds<Session094IsExplained>},
    {102, "unknown requests, by table, code and scene", Holds<UnknownRequestsAreIdentified>},
    {103, "problems before the end of a session", Holds<ProblemsAreToldBeforeTheEnd>},
    {104, "a report of thousands of texts", Holds<TheReportHasAnEnd>},
    {105, "no text in the report", Holds<TheReportHoldsNoTexts>},
    {106, "the tables of a started game", Holds<StartedGamesAreObserved>},
    {107, "the texts of another region", Holds<RegionsAreObserved>},
    {108, "refused texts and a refused translation", Holds<FallbacksAreTold>},
    {109, "another language is no problem", Holds<OtherLanguagesHaveNoProblems>},
    {110, "nothing claimed without the hooks", Holds<NothingIsClaimedWithoutHooks>},
    {111, "widths against the official texts of the place", Holds<WidthsAreMeasuredInTheirPlace>},
    {112, "the cost of a report on every text of the game", CostOfTheReport},
    {113, "texts put together from others", Holds<PartsOfTextsAreKnown>},
    {114, "Japanese and Chinese letters", Holds<OtherScriptsAreTold>},
    {115, "transparent, dropped and presented texts", Holds<StagesAreTold>},
    {116, "lost texts are no success", Holds<LostTextsAreNoSuccess>},
    {117, "ids kept as numbers", Holds<IdsAreWhole>},
    {118, "names, signs, technical texts and those of one version", Holds<DecisionsAreToldApart>},
    {119, "a table of one version", Holds<TablesOfOneVersionAreTranslated>},
    {120, "the batch of each text", Holds<OwnersOfTextsAreRead>},
    {121, "the official languages of the nine versions", OfficialLanguagesAreLeftAlone},
    {122, "the sizes of Japanese and Chinese places", Holds<RegionsAreMeasuredByTheirPlace>},
    {88, "reads while the process exits", ReadsOutliveTheDestructors},
};

} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == std::to_string(kReadsWhileExiting)) return ReadWhileExiting();
    own_program = PathFromUtf8(argv[0]);
    return RunAnnounced<kScenarios>("ptbr runtime", argc, argv);
}
