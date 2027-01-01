// What the Portuguese (Brazil) translation has to do, as rules that say what is wrong or nothing. ptbr_runtime_tests.cpp asks
// them of the port and ptbr_counterproofs.cpp of the port with a defect.
#pragma once

#include "ptbr_lab.h"

#include <atomic>
#include <random>
#include <thread>

namespace ptbr {

#define WANT(condition) \
    do { \
        if (!(condition)) return "line " + std::to_string(__LINE__) + ": " + #condition; \
    } while (false)

using Rule = std::string (*)();

inline std::vector<std::string> With(std::vector<std::string> records, const std::map<size_t, std::string>& texts) {
    for (const auto& [index, text] : texts) records.at(index) = text;
    return records;
}

// ------------------------------------------------------- a run with texts ---

inline const std::map<size_t, std::string> kNewMessages = {{0, "São Paulo: ação e proteção"}, {5, "%d de %05d: coração, difícil, frequência, um texto bem mais longo que o do jogo"}, {77, "AÇÃO"}};
inline const std::map<size_t, std::string> kNewTips = {{0, "Dica com @c(10)cor@/c"}, {3, "Use @#(2) para abrir o mapa: não há informações"}};
inline constexpr char kSaidAgain[] = "Não, outra vez";
inline constexpr size_t kSaidAgainAt = 30; // of the lines that are all the same

inline Corpus CorpusFor(const std::string& reference = "English", size_t messages = kMessages100) {
    Corpus corpus;
    const auto add = [&](const char* table, const std::vector<std::string>& records, const std::map<size_t, std::string>& texts) {
        for (const auto& [index, text] : texts) corpus.Add(table, records.at(index), text);
    };
    add(kMessages, Messages(reference, messages), kNewMessages);
    add(kTips, Tips(reference), kNewTips);
    corpus.Add(kStory, Story(reference)[0], kSaidAgain, int(kSaidAgainAt) - 1); // the line said once stands before it
    return corpus;
}
inline size_t TextsOf(const Corpus& corpus) {
    size_t count = 0;
    for (const auto& [table, entries] : corpus.texts) count += entries.size();
    return count;
}

inline std::string ShowsTranslation(const Game& game, const std::string& own, size_t messages = kMessages100) {
    WANT(game.Texts(kMessages) == With(Messages(own, messages), kNewMessages));
    WANT(game.Texts(kTips) == With(Tips(own), kNewTips));
    WANT(game.Texts(kStory) == With(Story(own), {{kSaidAgainAt, kSaidAgain}}));
    return {};
}
inline std::string ShowsOwnGame(const Game& game, const std::string& own = "English", size_t messages = kMessages100) {
    WANT(game.Texts(kMessages) == Messages(own, messages));
    WANT(game.Texts(kTips) == Tips(own) && game.Texts(kStory) == Story(own));
    WANT(game.image == game.fonts.image);
    WANT(laid.empty());
    return {};
}
inline std::string OtherFilesAsTheyWere(const Game& game) {
    WANT(game.Entry(kButtons) == Texture("buttons"));
    WANT(game.Entry("gui/title.ftx") == Texture("title") && game.Entry("gui/title.mbs").starts_with("sprites of the title"));
    WANT(game.Entry("other/fontdigi.ftx") == Texture("digits"));
    WANT(game.Entry(kFontFile) == FontFile("game") && game.Entry("script/start.bin") == "code of the game");
    return {};
}

inline std::string OnlyChosenTextsChange() {
    Game game;
    const int slot = game.Start(CorpusFor());
    WANT(slot == LanguageNamed(game.build, "english")->ps4_id);
    if (const std::string problem = ShowsTranslation(game, "English"); !problem.empty()) return problem;
    if (const std::string problem = OtherFilesAsTheyWere(game); !problem.empty()) return problem;
    WANT(LinesOf(game.log, "PTBR_OVERLAY_READY").size() == 1);
    return {};
}
inline std::string FilesOnDiskStay() {
    Game game;
    game.Start(CorpusFor());
    game.Entry(kMessages);
    WANT(game.FilesIntact());
    game.Stop();
    WANT(game.FilesIntact() && game.Texts(kMessages) == Messages("English"));
    return {};
}
// What the port lent the file layer still holds the same bytes when the game reads it much later.
inline std::string BuffersOutliveTheStart() {
    Game game;
    game.Start(CorpusFor());
    WANT(!laid.empty());
    std::vector<std::string> churn;
    for (int i = 0; i < 2000; ++i) churn.emplace_back(size_t(1000 + i * 7), char(i));
    for (const Laid& archive : laid) {
        for (const auto& [data, bytes] : archive.borrowed) WANT(std::memcmp(data, bytes.data(), bytes.size()) == 0);
    }
    return ShowsTranslation(game, "English");
}
inline std::string EachArchiveOnce() {
    Game game("CUSA19610-1.02");
    game.Start(CorpusFor("English", kMessages101));
    std::set<std::string> archives;
    for (const Laid& archive : laid) WANT(archives.insert(archive.guest).second);
    WANT(!archives.empty());
    return ShowsTranslation(game, "English", kMessages101);
}

// ---------------------------------------------------- texts that are refused ---

inline std::string RefusalOf(std::string_view source, std::string_view text, bool same_language = true) {
    TextRules rules;
    rules.drawable = [](uint32_t code) { return code < 0x100; };
    rules.translated_from_source = same_language;
    const auto problem = CheckText(source, text, rules);
    static constexpr const char* kNames[] = {"encoding", "argument", "token", "glyph"};
    return problem ? kNames[size_t(problem->fault)] : "accepted";
}
inline std::string ArgumentsStay() {
    WANT(RefusalOf("%s has %d", "%s tem %d") == "accepted");
    WANT(RefusalOf("%s has %d", "%s tem") == "argument" && RefusalOf("has", "tem %n%d") == "argument");
    return {};
}
inline std::string ArgumentTypesStay() {
    WANT(RefusalOf("%s has %d", "%s tem %s") == "argument" && RefusalOf("%05d", "%5d") == "argument");
    WANT(RefusalOf("%s has %d", "%d de %s") == "argument"); // the order
    WANT(RefusalOf("100%%", "100%") == "argument");
    return {};
}
inline std::string TokensStay() {
    WANT(RefusalOf("@c(10)red@/c @#(2)", "@#(2) @c(10)vermelho@/c") == "accepted");
    WANT(RefusalOf("plain", "@iliso@/i") == "accepted"); // italics are the translator's choice
    for (const char* text : {"vermelho @#(2)", "@c(11)vermelho@/c @#(2)", "@c(10)vermelho @#(2)", "@c(10)vermelho@/c @#(3)", "@/c@c(10)vermelho @#(2)"}) {
        if (RefusalOf("@c(10)red@/c @#(2)", text) != "token") return std::string("accepted: ") + text;
    }
    WANT(RefusalOf("plain", "a@ b") == "token" && RefusalOf("plain", "a\tb") == "token" && RefusalOf("plain", "@iliso") == "token");
    WANT(RefusalOf("@c(1)赤@/c", "vermelho", false) == "accepted" && RefusalOf("@c(1)赤", "@c(1)vermelho@/c@/c", false) == "token");
    return {};
}
inline std::string GlyphsAreKnown() {
    WANT(RefusalOf("plain", "ação") == "accepted" && RefusalOf("plain", "ação…") == "glyph" && RefusalOf("plain", "日") == "glyph");
    WANT(RefusalOf("plain", "a\xC3") == "encoding" && RefusalOf("plain", "\xC0\xAF") == "encoding" && RefusalOf("plain", "\xED\xA0\x80") == "encoding");
    return {};
}
// A character beyond the pages the port knows can be drawn when the game's own texts show it; a letter needs its record in the font.
inline std::string GlyphsOfTheGamesTexts() {
    const std::string table = "battlescript/made_up.fms";
    const std::vector<std::string> own = {"\u6e83\u706d 25\u2103", "\u00f0"}, messages = Messages("Japanese");
    const std::map<size_t, std::string> wanted = {{1, "Passa de 25\u2103"}, {2, "Colapso \u6e83\u706d"}};
    std::set<uint32_t> absent = kWesternAbsent;
    absent.insert(0xF0);
    Corpus corpus;
    corpus.Add(kTips, Tips("English")[0], "Vit\u00f3ria");
    corpus.Add(kMessages, Messages("English")[0], "A\u00e7\u00e3o");
    corpus.sources["japanese"][table] = {{IdOf(table, own[0]), IdOf(kTips, Tips("English")[0])}};
    const auto add = [&](size_t index, const std::string& text) { corpus.own["japanese"][kMessages][IdOf(kMessages, messages[index])] = {text, "translated", {}}; };
    for (const auto& [index, text] : wanted) add(index, text);
    add(3, "sem registro: \u00f0");
    add(4, "nunca visto: \u2603");
    Game game("CUSA10602-1.00", Fonts(absent), {}, {{"BattleScript/made_up.fms", Table(own)}});
    game.Start(corpus);
    WANT(game.Texts(kMessages) == With(messages, wanted));
    WANT(LinesOf(game.log, "PTBR_MISSING_GLYPH").size() == 2 && FieldOf(SummaryOf(game.Report()), "MissingGlyphs") == "2");
    return {};
}
// Refused texts leave the game's own, are counted and logged by their id, and the others are used.
inline std::string RefusedTextsStayOriginal() {
    Game game;
    Corpus corpus = CorpusFor();
    const std::vector<std::string> tips = Tips("English");
    corpus.Add(kTips, tips[2], "Dica sem o valor");
    corpus.Add(kMessages, Messages("English")[9], "sem letra: 日");
    corpus.Add(kMessages, Messages("English")[10], "@c(3)cor nova@/c");
    game.Start(corpus);
    if (const std::string problem = ShowsTranslation(game, "English"); !problem.empty()) return problem;
    const std::string report = SummaryOf(game.Report());
    WANT(FieldOf(report, "RejectedRecords") == "3" && FieldOf(report, "InvalidArguments") == "1" && FieldOf(report, "InvalidTokens") == "1" && FieldOf(report, "MissingGlyphs") == "1");
    const std::vector<std::string> arguments = LinesOf(game.log, "PTBR_INVALID_ARGUMENT");
    WANT(arguments.size() == 1 && Has(arguments[0], IdOf(kTips, tips[2])));
    WANT(LinesOf(game.log, "PTBR_MISSING_GLYPH").size() == 1 && LinesOf(game.log, "PTBR_INVALID_TOKEN").size() == 1);
    return {};
}

// ---------------------------------------------------------- ids and regions ---

inline std::string IdsFollowTheTexts() {
    const std::vector<std::string> records = {"one", "", "two", "one", "três"};
    const std::vector<std::string> ids = RecordIds("fms/tips.fms", records);
    const std::vector<std::string> wanted = {IdOf(kTips, "one"), IdOf(kTips, ""), IdOf(kTips, "two"), IdOf(kTips, "one", 1), IdOf(kTips, "três")};
    return SameItems(ids, wanted) ? std::string() : "other ids than the tools give";
}
// A text the installed game does not have changes nothing and is counted.
inline std::string UnknownTextsChangeNothing() {
    Game game;
    Corpus corpus;
    corpus.Add(kTips, "a text of another version", "Texto de outra versão");
    corpus.Add(kTips, Tips("English")[0], "Dica com @c(10)cor@/c");
    corpus.Add("fms/absent.fms", "x", "y");
    game.Start(corpus);
    WANT(game.Texts(kTips) == With(Tips("English"), {{0, "Dica com @c(10)cor@/c"}}));
    WANT(FieldOf(SummaryOf(game.Report()), "OtherVersionRecords") == "2");
    return {};
}
// Another region's texts take the translation of the English text they are linked to, and only those.
inline std::string RegionsUseTheirMap() {
    for (const char* key : {"CUSA10602-1.00", "CUSA18093-1.00"}) {
        Game game(key);
        const std::string own = game.native == "japanese" ? "Japanese" : "Chinese";
        Corpus corpus = CorpusFor();
        const auto link = [&](const char* table, const std::vector<std::string>& theirs, const std::vector<std::string>& english, const std::map<size_t, std::string>& texts) {
            for (const auto& [index, text] : texts) corpus.sources[game.native][table][IdOf(table, theirs[index])] = IdOf(table, english[index]);
        };
        link(kMessages, Messages(own), Messages("English"), kNewMessages);
        link(kTips, Tips(own), Tips("English"), kNewTips);
        corpus.sources[game.native][kStory][IdOf(kStory, Story(own)[0], int(kSaidAgainAt) - 1)] = IdOf(kStory, Story("English")[0], int(kSaidAgainAt) - 1);
        const int slot = game.Start(corpus);
        WANT(slot == LanguageNamed(game.build, game.native)->ps4_id);
        if (const std::string problem = ShowsTranslation(game, own); !problem.empty()) return std::string(key) + ": " + problem;
        // Without the map nothing is guessed from the positions.
        corpus.sources.clear();
        game.Start(corpus);
        if (const std::string problem = ShowsOwnGame(game, own); !problem.empty()) return std::string(key) + " without a map: " + problem;
        WANT(LinesOf(game.log, "PTBR_REGION_MISMATCH").size() == 1);
    }
    return {};
}
// Japan's first version keeps battle texts beside its scripts; everyone else has them in another table of the corpus.
inline std::string TablesOnlyOneVersionHas() {
    const std::string table = "battlescript/made_up.fms";
    const std::vector<std::string> own = {"勝利条件", "", "敗北条件 @#(2)", "敗北条件"};
    Corpus corpus = CorpusFor();
    corpus.sources["japanese"][table] = {{IdOf(table, own[0]), IdOf(kTips, Tips("English")[0])}, {IdOf(table, own[2]), IdOf(kTips, Tips("English")[3])}};
    corpus.Add(kTips, Tips("English")[0], "Vitória");
    corpus.Add(kTips, Tips("English")[3], "Derrota @#(2)");
    for (const char* key : {"CUSA10602-1.00", "CUSA10602-1.04"}) {
        const bool first = std::string_view(key).ends_with("1.00");
        Game game(key, Fonts(), {}, {{"BattleScript/made_up.fms", Table(first ? own : std::vector<std::string>())}});
        game.Start(corpus);
        WANT(game.Texts(table) == (first ? With(own, {{0, "Vitória"}, {2, "Derrota @#(2)"}}) : std::vector<std::string>()));
        WANT(game.Texts(kTips) == Tips("Japanese"));
        WANT(FieldOf(SummaryOf(game.Report()), "PreparedRecords") == (first ? "2" : "0"));
    }
    return {};
}
// A text only one edition has is translated by itself, a link of one version is used in that version alone, and each text left
// as it is says why.
inline std::string EditionsHaveTheirOwnTexts() {
    const std::vector<std::string> tips = Tips("Japanese");
    const std::string sysmsg = Messages("Japanese")[0], version = std::string(kMessages) + "@" + std::to_string(kMessages100);
    Corpus corpus = CorpusFor();
    corpus.texts[kTips][IdOf(kTips, Tips("English")[3])].state = "ignored";
    corpus.own["japanese"][kTips][IdOf(kTips, tips[0])] = {"Só no @c(10)Japão@/c", "translated", {}};
    corpus.sources["japanese"][kTips][IdOf(kTips, tips[3])] = IdOf(kTips, Tips("English")[3]);
    corpus.unlinked["japanese"] = {IdOf(kTips, tips[2])};
    corpus.sources["japanese"][kMessages][IdOf(kMessages, sysmsg)] = IdOf(kMessages, Messages("English")[77]);
    corpus.sources["japanese"][version][IdOf(kMessages, sysmsg)] = IdOf(kMessages, Messages("English")[0]);
    Game game("CUSA10602-1.00");
    game.Start(corpus);
    WANT(game.Texts(kTips) == With(tips, {{0, "Só no @c(10)Japão@/c"}}));
    WANT(game.Texts(kMessages) == With(Messages("Japanese"), {{0, kNewMessages.at(0)}}));
    const std::string all = game.log + game.Report(), report = SummaryOf(all);
    WANT(FieldOf(report, "PreparedRecords") == "2" && FieldOf(report, "KeptRecords") == "1" && FieldOf(report, "UnlinkedRecords") == "1" && FieldOf(report, "HeldRecords") == "0");
    WANT(FieldOf(report, "PendingRecords") == std::to_string(kMessages100 - 1 + Story("Japanese").size()));
    std::set<std::string> reasons;
    for (const std::string& line : LinesOf(all, "PTBR_TEXT_MISSING")) {
        if (FieldOf(line, "table") == kTips) reasons.insert(FieldOf(line, "reason"));
    }
    WANT(reasons.size() == 2);

    // The same link for a version whose table has another number of texts is not taken.
    corpus.sources["japanese"].erase(version);
    corpus.sources["japanese"][std::string(kMessages) + "@7"][IdOf(kMessages, sysmsg)] = IdOf(kMessages, Messages("English")[0]);
    game.Start(corpus);
    WANT(game.Texts(kMessages) == With(Messages("Japanese"), {{0, kNewMessages.at(77)}}));
    return {};
}
inline std::string BrokenOwnTextsAreErrors() {
    Corpus corpus = CorpusFor();
    corpus.sources["japanese"];
    corpus.own["japanese"][kTips]["tips-0000000000-0"] = {"Só no Japão", "translated", {}};
    WANT(corpus.Load().errors.empty() && corpus.Load().own.at("japanese").at(kTips).size() == 1);
    corpus.own["japanese"][kTips]["tips-0000000000-0"].text.clear();
    WANT(corpus.Load().errors.size() == 1 && !PortugueseBrazilOffered(corpus.Load()));
    return {};
}
// Asian texts write the full-width sign, so %% is compared between texts of one language only.
inline std::string PercentSignsOfOtherLanguages() {
    WANT(RefusalOf("威力10\uFF05", "10%% de dano", false) == "accepted" && RefusalOf("威力%d", "10%% de dano", false) == "argument");
    WANT(RefusalOf("damage", "10%% de dano") == "argument");
    return {};
}

// ------------------------------------------------- texts made at run time ---

struct InPortuguese {
    explicit InPortuguese(const char* rows) : table(ParseUiTextTable(rows)) {
        UseUiTextForTests(&table);
        SetActiveLanguage(kPortugueseBrazilKey);
    }
    ~InPortuguese() {
        SetActiveLanguage("english");
        UseUiTextForTests(nullptr);
    }
    UiTextTable table;
};
inline std::string SentencesAreTranslatedOneByOne() {
    const InPortuguese text("It failed.\tFalhou.\nThe file %s is missing.\tFalta o arquivo %s.\n%s of %s\t%s de %s\n");
    WANT(TrValue("The file a.pkg is missing. It failed.") == "Falta o arquivo a.pkg. Falhou.");
    WANT(TrValue("It failed.\n\nThe file v1.0.bin is missing.") == "Falhou.\n\nFalta o arquivo v1.0.bin.");
    WANT(TrValue("It failed. Nobody wrote this.") == "Falhou. Nobody wrote this.");
    return {};
}
inline std::string ValuesThatAreSentencesToo() {
    const InPortuguese text("Error: %s\tErro: %s\nno room for %s\tsem espaço para %s\n");
    WANT(TrValue("Error: no room for a.pkg") == "Erro: sem espaço para a.pkg");
    WANT(TrValue("Error: C:/no room") == "Erro: C:/no room");
    return {};
}
// "%s of %s" is for "2 of 3" and not for a name.
inline std::string ShortRowsTakeNumbersOnly() {
    const InPortuguese text("%s of %s\t%s de %s\n");
    WANT(TrValue("2 of 3") == "2 de 3" && TrValue("Eye of Horus") == "Eye of Horus");
    return {};
}

inline std::string TrophiesAreKnownByTheirNumber() {
    TextCorpus corpus;
    corpus.texts["fms/dbtrophylist.fms"]["dbtrophylist-41c00ce4e5-0"] = {"Terceiro", "reviewed", {}, {}, 1};
    UseCorpusForTests(&corpus);
    const std::string own = TrophyTranslation("NPWR16758_00", 2, TrophyPart::kName, "三番目"), other = TrophyTranslation("NPWR16758_00", 1, TrophyPart::kName, "二番目");
    UseCorpusForTests(nullptr);
    WANT(own == "Terceiro" && other.empty());
    return {};
}

inline std::string BuildsHaveTheirOwnText() {
    Corpus corpus;
    corpus.Add(kTips, Tips("English")[3], "Para todos: @#(2)").builds["CUSA19620-1.01"] = "Só para 1.01: @#(2)";
    for (const auto& [key, text] : {std::pair("CUSA19620-1.00", "Para todos: @#(2)"), std::pair("CUSA19620-1.01", "Só para 1.01: @#(2)")}) {
        Game game(key);
        game.Start(corpus);
        WANT(game.Texts(kTips) == With(Tips("English"), {{3, text}}));
    }
    return {};
}

// -------------------------------------------------------------------- fonts ---

// Every letter drawn: its own cell, the whole body of its base letter on its line, a mark on the right side, and no other cell
// of the atlas touched.
inline std::string LettersAreDrawn(const std::set<uint32_t>& absent, int bottom = 40) {
    const Fonts fonts(absent, 0, bottom);
    const MadeFont& font = fonts.made;
    std::string why;
    const auto composed = ComposeLetters(Bytes(font.texture), Bytes(font.page), LettersOf(kBrazilian), fonts.places[0].geometry, why);
    if (!composed) return "nothing was drawn: " + why;
    WANT(composed->records.size() == absent.size() && composed->texture.size() == font.texture.size());
    const Picture before = PictureOf(Bytes(font.texture)), after = PictureOf(composed->texture);
    std::set<int> used;
    for (const uint32_t code : absent) {
        const auto found = composed->records.find(uint8_t(code));
        if (found == composed->records.end()) return "no record for U+00" + Hex(reinterpret_cast<const uint8_t*>(&code), 1);
        const std::string name = "U+00" + Hex(reinterpret_cast<const uint8_t*>(&code), 1);
        const int cell = found->second[0] | found->second[1] << 8;
        if (cell < font.letters || !used.insert(cell).second) return name + " has no cell of its own";
        const auto [base, mark] = PartsOf(code);
        const bool ordinal = code == 0xAA || code == 0xBA;
        const Record plain = RecordAt(Bytes(font.page), ordinal ? (code == 0xAA ? 'a' : 'o') : uint32_t(uint8_t(base)));
        const int moved = int8_t(found->second[4]) - int8_t(font.page[size_t(ordinal ? (code == 0xAA ? 'a' : 'o') : uint8_t(base)) * 8 + 4]);
        int above = 0, below = 0, body = 0, lost = 0;
        for (int y = 0; y < kCellHigh; ++y) {
            for (int x = 0; x < kCellWide; ++x) {
                const bool drawn = after.At(cell, x, y) != 0;
                const int line = y + moved;
                above += drawn && line < plain.top;
                below += drawn && line >= plain.top + plain.height;
                body += drawn && line >= plain.top && line < plain.top + plain.height;
                lost += !drawn && line >= 0 && line < kCellHigh && before.At(plain.cell, x, line) != 0;
            }
        }
        if (!body) return name + " is blank";
        if (lost && !ordinal) return name + " is not its whole letter on the line";
        if (after.Cell(cell) == before.Cell(plain.cell)) return name + " is only its base letter";
        if (mark == ',' && (!below || above)) return name + " has its cedilla in the wrong place";
        if (mark && mark != ',' && (!above || below)) return name + " has its accent in the wrong place";
        if (ordinal && found->second[2] >= plain.width) return name + " is no smaller than its letter";
        if (!ordinal && found->second[2] != plain.width) return name + " has another width";
    }
    for (int cell = 0; cell < kCellsAcross * (kAtlasHeight / kCellHigh); ++cell) {
        if (!used.contains(cell) && after.Cell(cell) != before.Cell(cell)) return "cell " + std::to_string(cell) + " of another letter changed";
    }
    return {};
}
inline std::string WesternLetters() { return LettersAreDrawn(kWesternAbsent); }
inline std::string AsianLetters() { return LettersAreDrawn(LettersOf(kBrazilian)); }
// Letters that reach the end of their cells leave no room below: they move up in the cell and are drawn that much lower.
inline std::string LettersInLowCells() { return LettersAreDrawn(LettersOf(kBrazilian), 52); }
// The records reach the game's memory for both text fonts, the pictures its archive; nothing else in the memory changes.
inline std::string LettersReachTheGame() {
    Game game;
    game.Start(CorpusFor());
    std::vector<uint8_t> image = game.fonts.image;
    for (size_t font = 0; font < 2; ++font) {
        const size_t at = size_t(game.fonts.places[font].address);
        const Picture picture = PictureOf(Bytes(game.Entry(Fonts::kTextures[font])));
        for (const uint32_t code : LettersOf(kBrazilian)) {
            const Record record = RecordAt(game.fonts.Page(font, game.image), code);
            const std::vector<uint8_t> cell = picture.Cell(record.cell);
            WANT(record.cell > 0 && std::any_of(cell.begin(), cell.end(), [](uint8_t value) { return value != 0; }));
            std::copy_n(game.image.begin() + std::ptrdiff_t(at + code * 8), 8, image.begin() + std::ptrdiff_t(at + code * 8));
        }
    }
    WANT(image == game.image);
    return {};
}
// A dash the font lacks is drawn as the hyphen or the long bar, by its record alone; without either the text is refused.
inline std::string DashesAreLent() {
    const std::string text = "Dica \u2013 @c(10)cor@/c \u2014 fim";
    enum { kOwn, kLent, kNone };
    for (const int dashes : {kOwn, kLent, kNone}) {
        Fonts fonts;
        const auto mark = [&](size_t font, uint32_t code) { return fonts.image.begin() + std::ptrdiff_t(fonts.places[font].address + kPunctuationPage + code * kGlyphRecordSize); };
        const auto letter = [&](size_t font, uint32_t code) { return fonts.image.begin() + std::ptrdiff_t(fonts.places[font].address + code * kGlyphRecordSize); };
        for (size_t font = 0; font < 2 && dashes != kOwn; ++font) {
            std::fill_n(mark(font, 0x13), 2 * kGlyphRecordSize, uint8_t(0));
            if (dashes == kLent) std::copy_n(letter(font, 'L'), kGlyphRecordSize, mark(font, 0x15));
        }
        std::vector<uint8_t> wanted = fonts.image;
        for (size_t font = 0; font < 2 && dashes == kLent; ++font) {
            const auto at = wanted.begin() + (mark(font, 0x13) - fonts.image.begin());
            std::copy_n(letter(font, '-'), kGlyphRecordSize, at);
            std::copy_n(letter(font, 'L'), kGlyphRecordSize, at + std::ptrdiff_t(kGlyphRecordSize));
        }
        Game game("CUSA19620-1.00", fonts);
        Corpus corpus;
        corpus.Add(kTips, Tips("English")[0], text);
        game.Start(corpus);
        WANT(game.Texts(kTips) == (dashes == kNone ? Tips("English") : With(Tips("English"), {{0, text}})));
        WANT(game.image == wanted);
        WANT(LinesOf(game.log, "PTBR_MISSING_GLYPH").size() == (dashes == kNone ? 1u : 0u));
    }
    return {};
}
// The states a translator's tools know, and which of them the game shows: beside a text that is shown, and alone, where a text
// that is not leaves nothing to offer and the run keeps no log.
inline std::string StatesDecideWhatIsShown() {
    const std::string text = "Dica com @c(10)cor@/c", other = "São Paulo: ação e proteção";
    for (const auto& [state, shown] : std::map<std::string, bool>{{"pending", false}, {"translated", true}, {"needs_review", true}, {"reviewed", true}, {"validated", true}, {"approved", true},
                                                                  {"stale", false}, {"rejected", false}, {"blocked", false}, {"ignored", false}, {"unsupported", false}}) {
        const auto wrong = [&state](const std::string& what) { return "a " + state + " text: " + what; };
        const std::string reviewed = state == "reviewed" || state == "validated" || state == "approved" ? "1" : "0";
        const std::vector<std::string> tips = shown ? With(Tips("English"), {{0, text}}) : Tips("English");
        Corpus alone;
        alone.Add(kTips, Tips("English")[0], text);
        alone.texts[kTips].begin()->second.state = state;
        Corpus beside = alone;
        beside.Add(kMessages, Messages("English")[0], other);

        Game game;
        game.Start(beside);
        if (game.Texts(kTips) != tips || game.Texts(kMessages) != With(Messages("English"), {{0, other}})) return wrong("other texts than those of its state, beside a shown one");
        const std::string summary = SummaryOf(game.Report());
        if (FieldOf(summary, "ReviewedRecords") != reviewed || FieldOf(summary, "PreparedRecords") != (shown ? "2" : "1")) return wrong("counted wrongly: " + summary);

        const int slot = game.Start(alone);
        if (game.Texts(kTips) != tips) return wrong("other texts than those of its state, alone");
        if (shown) {
            if (FieldOf(SummaryOf(game.Report()), "ReviewedRecords") != reviewed) return wrong("counted wrongly, alone");
        } else if (slot != -1 || game.observed() || !laid.empty() || LinesOf(game.log, "PTBR_DISABLED").size() != 1 || !LinesOf(game.Report(), "PTBR").empty()) {
            return wrong("a translation with nothing to show was started");
        }
    }
    return {};
}
// Started and ended many times in one process, with and without something to show: nothing of the run before is left.
inline std::string ManyStartsLeaveNothing() {
    Game game;
    Corpus blocked;
    blocked.Add(kTips, Tips("English")[0], "Dica com @c(10)cor@/c");
    blocked.texts[kTips].begin()->second.state = "blocked";
    for (int round = 0; round < 4; ++round) {
        game.Start(CorpusFor());
        if (const std::string problem = ShowsTranslation(game, "English"); !problem.empty()) return "round " + std::to_string(round) + ": " + problem;
        SummaryOf(game.Report());
        game.Start(blocked);
        WANT(!SessionLog() && !tsr_ptbr_texts() && !game.observed() && game.Report().empty());
        if (const std::string problem = ShowsOwnGame(game); !problem.empty()) return "round " + std::to_string(round) + ", nothing to show: " + problem;
        game.Start(CorpusFor(), {{kTextLanguageKey, "english"}});
        WANT(!SessionLog() && game.Report().empty());
        game.Stop();
        game.Stop();
        WANT(!SessionLog() && !tsr_ptbr_texts() && game.FilesIntact());
    }
    return {};
}
// The translation takes the place of the Chinese that was chosen before it, with that one's own map; the texts it lacks stay in it.
inline std::string BothChineseKeepTheirPlace() {
    const std::string traditional = "Traditional", simplified = "Simplified";
    Corpus corpus;
    corpus.Add(kTips, Tips("English")[0], "Dica com @c(10)cor@/c");
    corpus.Add(kTips, Tips("English")[3], "Use @#(2) para abrir o mapa");
    corpus.sources["tchinese"][kTips][IdOf(kTips, Tips(traditional)[0])] = IdOf(kTips, Tips("English")[0]);
    corpus.sources["schinese"][kTips][IdOf(kTips, Tips(simplified)[3])] = IdOf(kTips, Tips("English")[3]);
    const std::map<std::string, std::vector<std::string>> wanted = {{"tchinese", With(Tips(traditional), {{0, "Dica com @c(10)cor@/c"}})},
                                                                    {"schinese", With(Tips(simplified), {{3, "Use @#(2) para abrir o mapa"}})},
                                                                    {"", With(Tips(traditional), {{0, "Dica com @c(10)cor@/c"}})}};
    for (const std::vector<std::string>& order : {std::vector<std::string>{"tchinese", "schinese", "", "tchinese"}, {"schinese", "tchinese", "schinese"}}) {
        AsianGame game(traditional, simplified);
        for (const std::string& language : order) {
            const std::string slot = language.empty() ? "tchinese" : language;
            const int told = game.Start(corpus, {{kTextLanguageKey, "portuguese_brazil"}, {kReplacedLanguageKey, language}});
            game.native = slot;
            if (told != LanguageNamed(game.build, slot)->ps4_id) return "the game is told another language than " + slot;
            if (game.Texts(kTips) != wanted.at(language)) return "other tips in the place of " + slot;
            const std::string summary = SummaryOf(game.Report());
            if (FieldOf(summary, "NativeSlot") != slot || FieldOf(summary, "PreparedRecords") != "1" || !LinesOf(game.log, "PTBR_REGION_MISMATCH").empty()) return "the log of " + slot + ": " + summary;
        }
        WANT(game.FilesIntact());
    }
    // Another version has no Chinese to replace: its first language is.
    Game japan("CUSA10602-1.00");
    japan.Start(corpus, {{kTextLanguageKey, "portuguese_brazil"}, {kReplacedLanguageKey, "schinese"}});
    WANT(japan.Texts(kTips) == Tips("Japanese"));
    return {};
}
// Longer texts are laid whole. The log tells the ones larger than all of the game's own, and says that it is an estimate.
inline std::string LargeTextsAreTold() {
    const std::vector<std::string> own = Tips("English");
    const auto most = std::ranges::max(own, {}, [](const std::string& text) { return std::ranges::count(text, '\n'); });
    const auto told = [](const Game& game, const char* event) {
        const std::vector<std::string> lines = LinesOf(game.log, event);
        return std::ranges::count_if(lines, [](const std::string& line) { return line.find("estimate") != std::string::npos; });
    };
    for (const int more : {0, 1, 5}) {
        const std::string text = "Uma" + std::string(size_t(std::ranges::count(most, '\n') + more), '\n') + "@c(10)dica@/c";
        Game game;
        Corpus corpus;
        corpus.Add(kTips, own[0], text);
        game.Start(corpus);
        WANT(game.Texts(kTips) == With(own, {{0, text}}));
        WANT(told(game, "PTBR_TEXT_CLIPPED") == (more ? 1 : 0) && told(game, "PTBR_TEXT_OVERFLOW") == 0);
    }
    return {};
}
inline std::string FullAtlasIsRefused() {
    const int free = (kAtlasHeight / kCellHigh - kFirstFreeRow) * kCellsAcross;
    Game game("CUSA19620-1.00", Fonts(kWesternAbsent, free));
    game.Start(CorpusFor());
    WANT(LinesOf(game.log, "PTBR_ATLAS_FULL").size() == 1);
    return ShowsOwnGame(game);
}
// Letters of another version are never written over: the whole translation is left out.
inline std::string OtherFontsAreRefused() {
    Game game;
    game.fonts.image[size_t(game.fonts.places[1].address) + 'A' * 8] ^= 1;
    game.Start(CorpusFor());
    WANT(LinesOf(game.log, "PTBR_FONT_FAILED").size() == 1 && LinesOf(game.log, "PTBR_FALLBACK").size() == 1);
    return ShowsOwnGame(game);
}

// ----------------------------------------------------------------- pictures ---

inline std::string PicturesAreReplaced() {
    Game game;
    const GeneratedFile::Totals before = GeneratedFile::SinceStart();
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, PicturePackOf(kButtons, {{Texture("buttons"), Texture("buttons", 2048) + std::string(2048, 'P')}}));
    std::string drawn;
    const std::string reads = game.LogOf([&] { drawn = game.Entry(kButtons); });
    WANT(drawn == Texture("buttons", 2048) + std::string(2048, 'P'));
    WANT(LinesOf(reads, "PTBR_VISUAL_APPLIED").size() == 1);
    const std::string summary = SummaryOf(game.Report());
    const GeneratedFile::Totals totals = GeneratedFile::SinceStart();
    WANT(totals.made == before.made + 1 && totals.made_bytes == before.made_bytes + 4096 && totals.reads > before.reads);
    WANT(FieldOf(summary, "VisualsMade") == std::to_string(totals.made) && FieldOf(summary, "VisualBytesMade") == std::to_string(totals.made_bytes));
    WANT(FieldOf(summary, "VisualReads") == std::to_string(totals.reads) && FieldOf(summary, "VisualBytesKept") == std::to_string(GeneratedFile::KeptBytes()));
    WANT(FieldOf(summary, "VisualReplacements") == "1" && FieldOf(summary, "VisualsApplied") == "1" && FieldOf(summary, "VisualsRejected") == "0");
    return ShowsTranslation(game, "English");
}
inline std::string PicturesOfOtherVersionsStay() {
    Game game;
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, PicturePackOf(kButtons, {{Texture("other art"), Texture("translated")}}));
    std::string drawn;
    std::string reads = game.LogOf([&] { drawn = game.Entry(kButtons); });
    WANT(drawn == Texture("buttons"));
    WANT(LinesOf(reads, "PTBR_VISUAL_REJECTED").size() == 1 && LinesOf(reads, "PTBR_SOURCE_MISMATCH").size() == 1);
    WANT(LinesOf(reads, "PTBR_VISUAL_APPLIED").empty() && FieldOf(SummaryOf(game.Report()), "VisualsApplied") == "0");
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, PicturePackOf(kButtons, {{Texture("other size", 2048), std::string(2048, 'P')}}));
    WANT(game.Entry(kButtons) == Texture("buttons"));
    WANT(LinesOf(game.log, "PTBR_VISUAL_REJECTED").size() == 1 && LinesOf(game.log, "PTBR_SOURCE_MISMATCH").size() == 1);
    return ShowsTranslation(game, "English");
}
// The icons chosen in the launcher stay the chosen ones on a redrawn picture.
inline std::string RedrawnPicturesKeepTheChosenIcons() {
    Game game;
    const std::string own = Texture("buttons"), words = std::string(own).replace(1024, 16, std::string(16, 'P'));
    std::string icons = own, both = words;
    for (std::string* art : {&icons, &both}) art->replace(2048, 16, std::string(16, 'X'));
    const fs::path archive = game.port.Paths(game.build).app0 / "ROBO_US.CPK";
    BlockPatchTarget target{"ROBO_US.CPK", "GUI/Interface.ftx", uint32_t(own.size()), Crc32(Bytes(own)), Crc32(Bytes(icons)), {}};
    BlockRun& run = target.runs.emplace_back();
    run.offset = 2048;
    run.data.fill('X');
    const std::string all = PicturePackOf(kButtons, {{own, words}, {own, both, PictureIcons::kXbox}}), one = PicturePackOf(kButtons, {{own, words}});
    const auto shown = [&](const std::string& pictures) {
        game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, pictures);
        return game.Entry(kButtons);
    };
    WANT(shown(all) == words);
    WANT(ApplyBlockPatch(archive, {{target}}).ok);
    WANT(shown(all) == both);
    WANT(shown(one) == icons && LinesOf(game.log, "PTBR_VISUAL_REJECTED").size() == 1);
    const std::string other = Texture("other art");
    WANT(shown(PicturePackOf(kButtons, {{other, words}, {other, both, PictureIcons::kXbox}})) == icons);
    game.Stop();
    WANT(RevertBlockPatch(archive).ok);
    WANT(shown(all) == words);
    return {};
}
// A picture that cannot be read is a read error, told as what it is and not as a picture of another version.
inline std::string UnreadablePicturesAreTold() {
    Game game;
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, PicturePackOf(kButtons, {{Texture("buttons"), Texture("buttons", 2048) + std::string(2048, 'P')}}));
    const std::string whole = Game::Guest("ROBO_US.CPK");
    const size_t at = whole.find(Texture("buttons", 2048) + std::string(2048, 'P'));
    WANT(at != std::string::npos);
    char byte = 0;
    const GeneratedFile large(GeneratedFile::kKeptBytes, [] { return std::vector<uint8_t>(GeneratedFile::kKeptBytes); });
    WANT(large.Read(0, &byte, 1)); // the picture just read is not kept any more
    fs::resize_file(game.port.Paths(game.build).app0 / "ROBO_US.CPK", 64);
    int64_t got = 0;
    const std::string reads = game.LogOf([&] {
        const int fd = int(runtime_file_open("/app0/ROBO_US.CPK", 0, 0));
        got = runtime_file_pread(fd, &byte, 1, int64_t(at));
        runtime_file_close(fd);
    });
    WANT(got < 0);
    WANT(LinesOf(reads, "PTBR_VISUAL_REJECTED").size() == 1 && reads.find("cannot be read") != std::string::npos);
    WANT(LinesOf(reads, "PTBR_SOURCE_MISMATCH").empty() && LinesOf(reads, "PTBR_VISUAL_APPLIED").empty());
    return {};
}
// Any part of a picture made while the game reads it is the same part of the whole one.
inline std::string RedrawnPicturesInParts() {
    Game game;
    const std::string words = Texture("buttons", 2048) + std::string(2048, 'P');
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, PicturePackOf(kButtons, {{Texture("buttons"), words}}));
    const std::string whole = Game::Guest("ROBO_US.CPK");
    const size_t at = whole.find(words);
    WANT(at != std::string::npos);
    const int fd = int(runtime_file_open("/app0/ROBO_US.CPK", 0, 0));
    bool same = true;
    for (const auto& [from, size] : {std::pair<size_t, size_t>(0, 1), {1, 100}, {2040, 16}, {4095, 1}, {3000, 1096}}) {
        std::string part(size, '\0');
        same = same && runtime_file_pread(fd, part.data(), size, int64_t(at + from)) == int64_t(size) && part == words.substr(from, size);
    }
    runtime_file_close(fd);
    WANT(same);
    return {};
}
// A pack that was cut, changed or does not fit itself is refused before the game starts.
inline std::string DamagedPacksAreRefused() {
    const std::string before = Texture("buttons"), after = Texture("buttons", 2048) + std::string(2048, 'P');
    const std::string sound = PicturePackOf(kButtons, {{before, after}}), plain = PlainPictures(kButtons, {{before, after}});
    const auto taken = [](const std::string& bytes) { return ParsePicturePack(Bytes(bytes)).has_value(); };
    WANT(taken(sound) && !taken("") && !taken(sound.substr(0, sound.size() - 1)) && !taken(Packed(plain + "x")) && !taken(Packed(plain.substr(0, plain.size() - 1))));
    std::string crc = sound, outside = plain;
    crc[12] = char(crc[12] ^ 1);
    WANT(!taken(crc));
    outside[outside.size() - 3 * (2048 / 16) - 1 - 21 + 2] = 8; // the file is said to end where its first run starts
    WANT(!taken(Packed(outside)));
    Game game;
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, crc);
    WANT(game.Entry(kButtons) == before && LinesOf(game.log, "PTBR_VISUAL_REJECTED").size() == 1);
    return ShowsTranslation(game, "English");
}
// Large pictures are made when they are read, and only the last ones stay in memory.
inline std::string PicturesDoNotFillTheMemory() {
    int made = 0;
    std::vector<std::unique_ptr<GeneratedFile>> files;
    constexpr size_t kSize = size_t(30) << 20;
    for (int i = 0; i < 4; ++i) files.push_back(std::make_unique<GeneratedFile>(kSize, [&made, i] { return ++made, std::vector<uint8_t>(kSize, uint8_t('a' + i)); }));
    WANT(made == 0 && GeneratedFile::KeptBytes() == 0);
    char byte = 0;
    for (int i = 0; i < 4; ++i) {
        for (const uint64_t offset : {uint64_t(0), uint64_t(kSize - 1)}) WANT(files[size_t(i)]->Read(offset, &byte, 1) && byte == char('a' + i));
    }
    WANT(made == 4 && GeneratedFile::KeptBytes() <= GeneratedFile::kKeptBytes);
    WANT(!files[0]->Read(kSize, &byte, 1) && files[0]->Read(5, &byte, 1) && byte == 'a' && made == 5);
    const GeneratedFile short_one(100, [] { return std::vector<uint8_t>(99); }), failing(100, []() -> std::vector<uint8_t> { throw std::runtime_error("made up"); });
    WANT(!short_one.Read(0, &byte, 1) && !failing.Read(0, &byte, 1));
    files.clear();
    WANT(GeneratedFile::KeptBytes() == 0);
    return {};
}
// Exit Game and True Ultrawide work on the title: its layout stays, and a picture whose letters they do not know too.
inline std::string TitleStaysThePorts() {
    Game game;
    for (const auto& [path, art] : {std::pair(std::string("GUI/Title.ftx"), Texture("title")), std::pair(std::string("GUI/Title.mbs"), "sprites of the title" + std::string(200, 's'))}) {
        std::string other = art;
        other.replace(64, 16, std::string(16, 'P'));
        game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}}, PicturePackOf(LowerCase(path), {{art, other}}));
        std::string drawn;
        const std::string reads = game.LogOf([&] { drawn = game.Entry(path); });
        WANT(drawn == art);
        WANT(LinesOf(game.log + reads, "PTBR_VISUAL_REJECTED").size() == 1);
    }
    return OtherFilesAsTheyWere(game);
}

// --------------------------------------------------------------------- mods ---

inline std::string ModsKeepTheirFiles() {
    Game game;
    ModSource mod = EmptyMod("other-tips");
    const std::string theirs = Table(Tips("Modded"));
    AddFile(mod, kTips, theirs, Table(Tips("English")));
    PutMod(game.mods, mod);
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}, {kEnabledModsKey, "other-tips"}});
    WANT(game.Texts(kTips) == Tips("Modded"));
    WANT(game.Texts(kMessages) == With(Messages("English"), kNewMessages));
    const std::vector<std::string> conflicts = LinesOf(game.log, "PTBR_MOD_CONFLICT");
    WANT(conflicts.size() == 1 && FieldOf(conflicts[0], "path") == kTips && FieldOf(conflicts[0], "mod") == "other-tips");
    WANT(FieldOf(SummaryOf(game.Report()), "Conflicts") == "1" && !LinesOf(game.log, "Mods: in use: other-tips").empty());
    return {};
}
inline std::string TranslationModsComeFirst() {
    Game game;
    PutMod(game.mods, MadeUpTranslation());
    game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}, {kEnabledModsKey, "made-up-translation"}});
    WANT(game.Texts(kTips) == Tips("Synthetic") && game.Texts(kMessages) == Messages("Synthetic"));
    WANT(LinesOf(game.log, "PTBR_MOD_CONFLICT").size() == 1);
    WANT(FieldOf(SummaryOf(game.Report()), "EffectiveLanguage") == "mod:made-up-translation");
    return {};
}

// ------------------------------------------------- failures of the file layer ---

// The file layer's table is full before the first file of the translation is laid.
inline std::string NoRoomForOverlays() {
    Game game;
    game.crowd = 16;
    game.Start(CorpusFor());
    WANT(LinesOf(game.log, "PTBR_OVERLAY_FAILED").size() == 1 && game.language == -1);
    const std::vector<std::string> reads = LinesOf(game.LogOf([&] { Game::Guest("ROBO_US.CPK"); }), "PTBR_RESOURCE_READ");
    for (const char* table : {kMessages, kTips, kStory}) {
        WANT(std::ranges::count_if(reads, [&](const std::string& line) { return LowerCase(FieldOf(line, "path")) == table && FieldOf(line, "from") == "game"; }) == 1);
    }
    WANT(FieldOf(SummaryOf(game.Report()), "PreparedRecords") == "0");
    return ShowsOwnGame(game);
}
// The archives as the launcher's code opens them stop being readable; the running game reads through the file layer.
struct ArchivesFail {
    ~ArchivesFail() { Restore(); }
    static void Restore() { on_laid = nullptr, UseArchivesForTests({}); }
    static void Throwing() {
        UseArchivesForTests([](const fs::path&) -> std::unique_ptr<std::istream> {
            ++asked;
            throw std::runtime_error("the drive is gone");
        });
    }
    static void Unreadable() {
        UseArchivesForTests([](const fs::path&) -> std::unique_ptr<std::istream> {
            ++asked;
            auto in = std::make_unique<std::istringstream>();
            in->setstate(std::ios::failbit);
            return in;
        });
    }
    static inline int asked = 0;
};
// Once the translation is in place only the log needs the archives, for the tables that are not translated.
inline std::string StartsWithoutTheLogsFiles(void (*fail)(), size_t warnings) {
    ArchivesFail failing;
    Game game("CUSA19620-1.00", Fonts(), {}, {{"FMS/names.fms", Table(Tips("Untranslated"))}});
    ArchivesFail::asked = 0;
    on_laid = fail;
    const int slot = game.Start(CorpusFor());
    ArchivesFail::Restore();
    WANT(ArchivesFail::asked > 0);
    WANT(slot == LanguageNamed(game.build, "english")->ps4_id);
    WANT(LinesOf(game.log, "mods: the game's reads are not told in the log: the drive is gone").size() == warnings);
    WANT(LinesOf(game.log, "PTBR_FALLBACK").empty() && LinesOf(game.log, "PTBR_OVERLAY_FAILED").empty());
    WANT(FieldOf(SummaryOf(game.Report()), "EffectiveLanguage") == "portuguese_brazil");
    return ShowsTranslation(game, "English");
}
inline std::string LogFailuresChangeNothing() { return StartsWithoutTheLogsFiles(ArchivesFail::Throwing, 1); }
inline std::string UnreadableTablesChangeNothing() { return StartsWithoutTheLogsFiles(ArchivesFail::Unreadable, 0); }
// Archives that are unreadable before the translation is in place are no matter of the log.
inline std::string UnreadableGamesAreNotTranslated() {
    ArchivesFail failing;
    Game game;
    ArchivesFail::Unreadable();
    const int slot = game.Start(CorpusFor());
    ArchivesFail::Restore();
    WANT(slot == -1);
    const std::vector<std::string> told = LinesOf(game.log, "PTBR_FALLBACK");
    WANT(told.size() == 1 && FieldOf(told[0], "reason") == "the game's archives cannot be read");
    WANT(FieldOf(SummaryOf(game.Report()), "PreparedRecords") == "0");
    return ShowsOwnGame(game);
}
// Two archives, the second of which is refused: the first one is not left half translated.
inline std::string NothingIsLeftHalfDone() {
    Game game("CUSA19610-1.02");
    struct Restore {
        ~Restore() { fail_overlay_after = -1; }
    } restore;
    game.Start(CorpusFor("English", kMessages101));
    WANT(laid.size() > 1);
    fail_overlay_after = 1;
    game.Start(CorpusFor("English", kMessages101));
    fail_overlay_after = -1;
    WANT(laid.empty()); // before any read: what is left would point into memory that is gone
    WANT(game.ArchivesAsOnDisk());
    return ShowsOwnGame(game, "English", kMessages101);
}

// -------------------------------------------------------------------- reads ---

// Any part of the archive, in any order, is the part of the whole.
inline std::string PartialReadsAgree() {
    Game game;
    game.Start(CorpusFor());
    const std::string whole = Game::Guest("ROBO_US.CPK");
    const int fd = int(runtime_file_open("/app0/ROBO_US.CPK", 0, 0));
    std::mt19937 random(7);
    std::string part(70000, '\0');
    std::string problem;
    for (int i = 0; i < 4000 && problem.empty(); ++i) {
        const size_t at = random() % whole.size(), size = 1 + random() % (i % 2 ? 40 : part.size() - 1), wanted = std::min(size, whole.size() - at);
        if (runtime_file_pread(fd, part.data(), size, int64_t(at)) != int64_t(wanted) || whole.compare(at, wanted, part, 0, wanted) != 0) problem = "a part read at " + std::to_string(at) + " differs";
    }
    // Every edge of what is laid on top, one byte to either side.
    std::istringstream in(whole);
    CpkArchive archive;
    WANT(archive.OpenStream(in));
    for (const CpkEntry& entry : archive.entries()) {
        for (const uint64_t edge : {entry.offset, entry.offset + entry.size}) {
            for (uint64_t at = edge ? edge - 1 : 0; at <= edge && at + 2 <= whole.size(); ++at) {
                if (runtime_file_pread(fd, part.data(), 2, int64_t(at)) != 2 || whole.compare(size_t(at), 2, part, 0, 2) != 0) problem = "the edge of " + entry.path + " differs";
            }
        }
    }
    runtime_file_close(fd);
    return problem;
}
// Reads at a position leave the descriptor's own position alone, also from other threads.
inline std::string ReadsDoNotDisturbEachOther() {
    Game game;
    game.Start(CorpusFor());
    const std::string whole = Game::Guest("ROBO_US.CPK");
    const int fd = int(runtime_file_open("/app0/ROBO_US.CPK", 0, 0));
    std::atomic<int> wrong{0};
    std::atomic<bool> stop{false};
    std::vector<std::thread> readers;
    for (unsigned seed = 1; seed <= 4; ++seed) {
        readers.emplace_back([&, seed] {
            std::mt19937 random(seed);
            std::string part(5000, '\0');
            while (!stop) {
                const size_t at = random() % (whole.size() - part.size());
                wrong += runtime_file_pread(fd, part.data(), part.size(), int64_t(at)) != int64_t(part.size()) || whole.compare(at, part.size(), part) != 0;
            }
        });
    }
    std::string streamed, part(9000, '\0');
    for (int64_t got; streamed.size() < whole.size() && (got = runtime_file_read(fd, part.data(), part.size())) > 0;) {
        streamed.append(part, 0, size_t(got));
        std::array<char, 16> other{};
        wrong += runtime_file_pread(fd, other.data(), other.size(), 3) != 16;
    }
    stop = true;
    for (std::thread& reader : readers) reader.join();
    runtime_file_close(fd);
    WANT(!wrong);
    WANT(streamed == whole);
    return {};
}

// ---------------------------------------------------------------- telemetry ---

inline std::string SummaryTellsTheTruth() {
    Game game;
    const Corpus corpus = CorpusFor();
    game.Start(corpus);
    const std::string translated = std::to_string(TextsOf(corpus));
    WANT(game.observed());
    std::string report = SummaryOf(game.Report());
    WANT(FieldOf(report, "TranslatedRecords") == translated && FieldOf(report, "PreparedRecords") == translated && FieldOf(report, "ReadRecords") == "0");
    const std::string reads = game.LogOf([&] { game.Entry(kTips); });
    report = SummaryOf(game.Report());
    WANT(FieldOf(report, "ReadRecords") == translated); // a whole archive was read
    const auto count = [](const std::vector<std::string>& records) { return size_t(std::count_if(records.begin(), records.end(), [](const std::string& r) { return !r.empty(); })); };
    const size_t all = count(Messages("English")) + count(Tips("English")) + count(Story("English"));
    WANT(FieldOf(report, "SourceRecords") == std::to_string(all) && FieldOf(report, "MissingRecords") == std::to_string(all - TextsOf(corpus)));
    WANT(FieldOf(report, "Build") == "CUSA19620-1.00" && FieldOf(report, "NativeSlot") == "english" && FieldOf(report, "EffectiveLanguage") == "portuguese_brazil");
    WANT(FieldOf(report, "ObservedRecords") == "unknown" && FieldOf(report, "State") == "ended" && FieldOf(report, "SourcesFound") == "3");
    WANT(FieldOf(report, "MemoryBytes") != "0" && FieldOf(report, "Fallbacks") == "0" && FieldOf(report, "RejectedRecords") == "0");
    WANT(LinesOf(reads, "PTBR_RESOURCE_READ").size() >= 4 && LinesOf(reads, "PTBR_ARCHIVE_READ").size() == 1);
    return {};
}
inline std::string ReadsAreLoggedOnce() {
    Game game;
    game.Start(CorpusFor());
    const std::string reads = game.LogOf([&] {
        const int fd = int(runtime_file_open("/app0/ROBO_US.CPK", 0, 0));
        std::array<char, 64> part{};
        for (int i = 0; i < 20000; ++i) runtime_file_pread(fd, part.data(), part.size(), i % 5000 * 400);
        runtime_file_close(fd);
    });
    const std::vector<std::string> lines = LinesOf(reads, "PTBR_");
    WANT(!lines.empty() && lines.size() < 40);
    WANT(std::set<std::string>(lines.begin(), lines.end()).size() == lines.size());
    return {};
}
// The records the game's code asks for, as src/text_watch.c marks them, by what each one is. Without the hooks nothing is claimed.
inline std::string RequestsAreTold() {
    Game game;
    Corpus corpus;
    corpus.Add(kTips, Tips("English")[0], "Dica com @c(10)cor@/c");
    game.Start(corpus);
    const TextWatchList* list = tsr_ptbr_texts();
    WANT(list && list->count == 3);
    std::string report = SummaryOf(game.Report());
    WANT(FieldOf(report, "TextWatch") == "off" && FieldOf(report, "RequestedRecords") == "unknown" && FieldOf(report, "ObservedRecords") == "unknown");
    tsr_ptbr_texts_watched(1);
    report = SummaryOf(game.Report());
    WANT(FieldOf(report, "TextWatch") == "on" && FieldOf(report, "ObservedRecords") == "unknown");

    const std::string file = game.Entry(kTips);
    const auto number = [&](size_t at) { return uint32_t(uint8_t(file[at]) | uint8_t(file[at + 1]) << 8 | uint8_t(file[at + 2]) << 16); };
    const TextWatchTable* tips = std::find_if(list->tables, list->tables + list->count, [&](const TextWatchTable& t) { return t.bytes == number(4) && t.records == number(0x14); });
    WANT(tips != list->tables + list->count);
    tips->asked[0] = 0b1111;
    list->counts->unknown_asked = 5;
    const std::string all = game.Report();
    report = SummaryOf(all);
    WANT(FieldOf(report, "RequestedRecords") == "4" && FieldOf(report, "RequestedTranslated") == "1" && FieldOf(report, "RequestedEmpty") == "1");
    WANT(FieldOf(report, "RequestedUntranslated") == "2" && FieldOf(report, "ObservedRecords") == "0" && FieldOf(report, "UnknownRequests") == "5");
    const std::vector<std::string> lines = LinesOf(all, "PTBR_TEXT_REQUESTED");
    WANT(lines.size() == 1 && FieldOf(lines[0], "table") == kTips && FieldOf(lines[0], "asked") == "0-3");
    return {};
}
// Long lists take several lines that a log can hold.
inline std::string LongListsAreWhole() {
    const std::vector<std::string> records(200, "again");
    const TextRequests requests({RequestedTable{"c", 64, 200, std::vector<TextClass>(200, TextClass::kTranslated), {}, records, records}});
    for (int word = 0; word < 4; ++word) requests.list()->tables[0].asked[word] = word < 3 ? 0x5555555555555555u : 0x55;
    const TextRequests::Counts counts = requests.Look().records;
    WANT(counts.asked == 100 && !counts.given && !counts.drawn && counts.Asked(TextClass::kTranslated) == 100);
    std::string joined;
    for (const TextRequests::Asked& item : requests.Ranges()) {
        WANT(item.path == "c" && item.asked.size() <= 160 && item.drawn.empty());
        joined += item.asked + ",";
    }
    std::string wanted;
    for (int record = 0; record < 200; record += 2) wanted += std::to_string(record) + ",";
    WANT(joined == wanted);
    RequestedTable head;
    WANT(!ReadTableHead(std::vector<uint8_t>(20), head) && !ReadTableHead(std::vector<uint8_t>(64), head));
    return {};
}
// Neither texts nor folders of this PC, in any line.
inline std::string LogsHoldNothingPrivate() {
    Game game;
    Corpus corpus = CorpusFor();
    corpus.Add(kTips, Tips("English")[2], "Texto secreto sem valor");
    game.Start(corpus);
    const std::string all = game.log + game.LogOf([&] { game.Entry(kTips); }) + game.Report();
    WANT(LinesOf(all, "PTBR_").size() > 8);
    for (const auto& [table, entries] : corpus.texts) {
        for (const auto& [id, entry] : entries) WANT(!Has(all, entry.text));
    }
    for (const std::string& text : Tips("English")) WANT(text.empty() || !Has(all, text));
    WANT(!Has(all, "secreto") && !Has(all, Utf8(game.port.folder())) && !Has(all, Utf8(game.port.temp())));
    return {};
}

// ------------------------------------------------------- before the release ---

// The variable the local run scripts set, for as long as this lives.
// The program as it is distributed offers its translation: no variable, tool or mod is part of the choice.
inline std::string OfferedAsDistributed() {
    for (const char* name : {"TSR_PTBR_PREVIEW", "TSR_PTBR_LOG"}) WANT(!std::getenv(name));
    WANT(PortugueseBrazilOffered(LoadTextCorpus(EmbeddedCorpusFiles())));
    Game game;
    WANT(game.Start(CorpusFor()) != -1);
    WANT(LauncherSettings(game.settings_file()).Get(kTextLanguageKey) == "portuguese_brazil");
    return ShowsTranslation(game, "English");
}

// Another language opens no text and no picture of the translation, in the launcher and in the game, and a game in Portuguese
// keeps the texts only until its tables are made.
inline std::string OnlyPortugueseReadsTheTranslation() {
    ReleaseTextCorpus();
    const GeneratedFile::Totals before = GeneratedFile::SinceStart();
    WANT(PortugueseBrazilOffered() && LettersOf(ActiveCorpusLetters()) == LettersOf(kBrazilian) && !TextCorpusIsLoaded());
    Game game;
    for (const std::string language : {"english", "spanish", "japanese", ""}) {
        game.StartAsBuilt({{kTextLanguageKey, language}});
        WANT(!game.observed() && LinesOf(game.log, "PTBR_").empty() && laid.empty() && !TextCorpusIsLoaded());
    }
    WANT(game.Texts(kTips) == Tips("English") && GeneratedFile::SinceStart().made == before.made);
    game.StartAsBuilt({{kTextLanguageKey, "portuguese_brazil"}});
    WANT(game.observed() && LinesOf(game.log, "PTBR_CORPUS ").size() == 1 && !TextCorpusIsLoaded());
    game.StartAsBuilt({{kTextLanguageKey, "english"}});
    WANT(!game.observed() && LinesOf(game.log, "PTBR_").empty() && !TextCorpusIsLoaded());
    return {};
}

// The large texts are compressed in the program, whole or refused; the package tools read the settings in it as they are.
inline std::string CompressedTextsAreWholeOrRefused() {
    const std::span<const EmbeddedFile> files = EmbeddedCorpusFiles();
    WANT(!files.empty() && std::string_view(files.front().name) == "language.json");
    WANT(Has(Text({files.front().data, files.front().size}), "\"released\": true,"));
    size_t stored = 0, plain = 0;
    for (const EmbeddedFile& file : files) {
        const size_t size = CorpusFileBytes(file).size();
        if (size < file.size || (size > 4096 && size == file.size)) return std::string(file.name) + " is not compressed";
        stored += file.size, plain += size;
    }
    WANT(stored * 3 < plain);
    const EmbeddedFile& large = *std::ranges::max_element(files, {}, &EmbeddedFile::size);
    const std::string sound = Text({large.data, large.size});
    const auto bytes_of = [&](const std::string& held) { return CorpusFileBytes({large.name, reinterpret_cast<const uint8_t*>(held.data()), held.size()}).size(); };
    WANT(bytes_of(sound) > sound.size());
    std::string changed = sound, longer = sound, shorter = sound;
    changed[sound.size() / 2] = char(changed[sound.size() / 2] ^ 0x55);
    longer[sound.size() - 4] = char(longer[sound.size() - 4] + 1);
    shorter[sound.size() - 1] = char(0x7F);
    for (const std::string& damaged : {changed, longer, shorter, sound.substr(0, sound.size() - 1), sound.substr(0, 12), sound + "x"}) WANT(bytes_of(damaged) == 0);
    const EmbeddedFile damaged{large.name, reinterpret_cast<const uint8_t*>(changed.data()), changed.size()};
    WANT(LoadTextCorpus(std::span(&damaged, 1)).errors.size() == 2); // and no language.json
    return {};
}

// ##(NAME) is where the game puts a number.
inline std::string FilledNumbersStay() {
    WANT(RefusalOf("POW ##(POW) x ##(AMMO)", "##(AMMO) x POW ##(POW)") == "accepted");
    WANT(RefusalOf("POW ##(POW)", "POW ##(WT)") == "token" && RefusalOf("##(AMMO) left", "nada") == "token");
    return {};
}

inline std::string NotOfferedBeforeTheRelease() {
    Corpus corpus = CorpusFor();
    corpus.released = false;
    WANT(!PortugueseBrazilOffered(corpus.Load()));
    Game game;
    WANT(game.Start(corpus) == -1 && !game.observed());
    WANT(LinesOf(game.log, "PTBR_").size() == 1 && LinesOf(game.log, "PTBR_DISABLED").size() == 1);
    WANT(LauncherSettings(game.settings_file()).Get(kTextLanguageKey) == "portuguese_brazil");
    return ShowsOwnGame(game);
}

} // namespace ptbr
