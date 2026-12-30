// Each rule of the Portuguese (Brazil) translation holds, fails with the defect it is there for and holds again without it.
// The defects are in ptbr_defects/. They run in a process of their own, where a crash is a failure and proves nothing.
#include "ptbr_font_rules.h"
#include "ptbr_rules.h"

#include "ptbr_defects/defects.h"
#include "supervised.h"

using namespace ptbr;

extern "C" {
int ptbr_defect = PTBR_SOUND;
uintptr_t runtime_lookup(const void*, size_t, const char*) { return 0; }
int32_t runtime_guest_errno(int error) { return error; }
int32_t* runtime_errno(void) {
    static thread_local int32_t value;
    return &value;
}
}

namespace {

// An exception is a failure of the test's own, never what a rule says about a defect.
struct Answer {
    std::string says;
    bool threw = false;
};
Answer Ask(Rule rule) {
    try {
        return {rule()};
    } catch (const std::exception& error) {
        return {std::string("exception: ") + error.what(), true};
    }
}
bool Proves(const Answer& sound, const Answer& with, std::string_view because) {
    return !sound.threw && sound.says.empty() && !with.threw && !with.says.empty() && Has(with.says, because);
}

// A sound rule is asked once, however many defects it is there for.
Answer AskSound(Rule rule) {
    static std::map<Rule, Answer> asked;
    const auto found = asked.find(rule);
    return found != asked.end() ? found->second : asked.emplace(rule, Ask(rule)).first->second;
}

void Judge(int defect, Rule rule, std::string_view because) {
    const int left = left_behind;
    const Answer sound = AskSound(rule);
    ptbr_defect = defect;
    const Answer with = Ask(rule);
    ptbr_defect = PTBR_SOUND;
    const About about("without the defect: " + (sound.says.empty() ? "nothing" : sound.says) + "; with it: " + (with.says.empty() ? "nothing" : with.says));
    CHECK(sound.says.empty());
    CHECK(!with.threw);
    CHECK(!with.says.empty() && Has(with.says, because));
    CHECK(left_behind == left);
    std::printf("%s %d: %s\n", Proves(sound, with, because) ? "seen" : "not seen", defect, with.says.c_str());
}
template <int defect, Rule rule> void Detects() { Judge(defect, rule, ""); }

inline constexpr char kTold[] = "told.size() == 1", kReason[] = "the reason is", kNothingLaid[] = "laid.empty()", kSlot[] = "slot == ";
template <int defect, Rule rule, const char* because> void DetectsBecause() { Judge(defect, rule, because); }

std::string Notices() { return ptbr_defect ? "the reason" : ""; }
std::string Ignores() { return {}; }
std::string Throws() {
    if (ptbr_defect) throw std::runtime_error("another thing");
    return {};
}
std::string AlwaysThrows() { throw std::runtime_error("another thing"); }
void ExceptionsProveNothing() {
    const auto judged = [](Rule rule, std::string_view because) {
        const Answer sound = Ask(rule);
        ptbr_defect = PTBR_SOUND + 1;
        const Answer with = Ask(rule);
        ptbr_defect = PTBR_SOUND;
        return Proves(sound, with, because);
    };
    CHECK(judged(Notices, "") && judged(Notices, "reason"));
    CHECK(!judged(Notices, "another reason"));
    CHECK(!judged(Ignores, ""));
    CHECK(!judged(Throws, ""));
    CHECK(!judged(AlwaysThrows, ""));
}

// The defects leave nothing behind in the program.
void SoundAgain() {
    CHECK(ptbr_defect == PTBR_SOUND);
    for (const Rule rule : {OnlyChosenTextsChange, FilesOnDiskStay, WesternLetters, SummaryTellsTheTruth, PartialReadsAgree}) {
        const Answer answer = Ask(rule);
        const About about(answer.says);
        CHECK(answer.says.empty());
    }
}

constexpr Scenario kScenarios[] = {
    {101, "a translation on the next record", Detects<PTBR_NEXT_RECORD, OnlyChosenTextsChange>},
    {102, "a picture made for another file", Detects<PTBR_SOURCE_NOT_COMPARED, PicturesOfOtherVersionsStay>},
    {103, "ids shifted by one", Detects<PTBR_SHIFTED_IDS, IdsFollowTheTexts>},
    {104, "ids shifted by one, in the game", Detects<PTBR_SHIFTED_IDS, OnlyChosenTextsChange>},
    {105, "another region's wrong map", Detects<PTBR_WRONG_REGION_MAP, RegionsUseTheirMap>},
    {106, "a value left out", Detects<PTBR_ARGUMENTS_IGNORED, ArgumentsStay>},
    {107, "a value of another kind", Detects<PTBR_ARGUMENT_TYPES_IGNORED, ArgumentTypesStay>},
    {108, "markup changed", Detects<PTBR_TOKENS_IGNORED, TokensStay>},
    {109, "a text cut short", Detects<PTBR_TEXT_CUT, OnlyChosenTextsChange>},
    {110, "an accent lost", Detects<PTBR_ACCENT_LOST, WesternLetters>},
    {111, "a cedilla above its letter", Detects<PTBR_CEDILLA_ABOVE, WesternLetters>},
    {112, "a letter left out", Detects<PTBR_LETTER_LEFT_OUT, WesternLetters>},
    {113, "another letter's cell drawn over", Detects<PTBR_ATLAS_OVERWRITTEN, WesternLetters>},
    {114, "a file laid at another offset", Detects<PTBR_WRONG_OFFSET, OnlyChosenTextsChange>},
    {115, "a table with another number of records", Detects<PTBR_WRONG_RECORD_COUNT, OnlyChosenTextsChange>},
    {116, "a neighbour changed", Detects<PTBR_NEIGHBOUR_CHANGED, OnlyChosenTextsChange>},
    {117, "letters of another font written over", Detects<PTBR_ANY_FONT, OtherFontsAreRefused>},
    {118, "a picture counted and not replaced", Detects<PTBR_PICTURE_DROPPED, PicturesAreReplaced>},
    {119, "an archive not laid", Detects<PTBR_ONE_ARCHIVE_ONLY, EachArchiveOnce>},
    {120, "an archive laid twice", Detects<PTBR_ARCHIVE_TWICE, EachArchiveOnce>},
    {121, "a failure half way not undone", DetectsBecause<PTBR_FAILURE_NOT_UNDONE, NothingIsLeftHalfDone, kNothingLaid>},
    {122, "a full table of overlays not noticed", Detects<PTBR_FULL_TABLE_IGNORED, NoRoomForOverlays>},
    {123, "a part read from the start of its file", Detects<PTBR_PARTIAL_READ, PartialReadsAgree>},
    {124, "a read that moves another one", Detects<PTBR_SHARED_POSITION, ReadsDoNotDisturbEachOther>},
    {125, "bytes gone after the start", Detects<PTBR_BUFFER_GONE, BuffersOutliveTheStart>},
    {126, "a table prepared and not used", Detects<PTBR_PREPARED_NOT_USED, OnlyChosenTextsChange>},
    {127, "a refusal not logged", Detects<PTBR_REFUSAL_NOT_LOGGED, RefusedTextsStayOriginal>},
    {128, "a count that is wrong", Detects<PTBR_WRONG_COUNT, SummaryTellsTheTruth>},
    {129, "a log flooded by reads", Detects<PTBR_LOG_FLOOD, ReadsAreLoggedOnce>},
    {130, "a text in the log", Detects<PTBR_TEXT_IN_LOG, LogsHoldNothingPrivate>},
    {131, "an unfinished translation offered", Detects<PTBR_OFFERED_UNFINISHED, NotOfferedBeforeTheRelease>},
    {132, "a mod's file written over", Detects<PTBR_MOD_OVERWRITTEN, ModsKeepTheirFiles>},
    {133, "a file of the game written", Detects<PTBR_GAME_FILE_WRITTEN, FilesOnDiskStay>},
    {134, "the title taken from the port", Detects<PTBR_TITLE_REPLACED, TitleStaysThePorts>},
    {135, "a full atlas not noticed", Detects<PTBR_ATLAS_LIMIT_IGNORED, FullAtlasIsRefused>},
    {136, "letters not written to the game's memory", Detects<PTBR_LETTERS_NOT_WRITTEN, LettersReachTheGame>},
    {137, "a character no font has", Detects<PTBR_GLYPHS_IGNORED, GlyphsAreKnown>},
    {138, "a version's own text ignored", Detects<PTBR_BUILD_TEXT_IGNORED, BuildsHaveTheirOwnText>},
    {140, "a dash the font lacks left out", Detects<PTBR_DASHES_NOT_LENT, DashesAreLent>},
    {141, "a dash drawn as another mark", Detects<PTBR_DASH_OF_ANOTHER_MARK, DashesAreLent>},
    {142, "a blocked text shown", Detects<PTBR_BLOCKED_SHOWN, StatesDecideWhatIsShown>},
    {143, "a table that only one version has left out", Detects<PTBR_OWN_TABLES_IGNORED, TablesOnlyOneVersionHas>},
    {144, "too many lines not told", Detects<PTBR_LINES_NOT_COUNTED, LargeTextsAreTold>},
    {145, "texts claimed as observed without the hooks", Detects<PTBR_OBSERVED_CLAIMED, RequestsAreTold>},
    {146, "untranslated requests hidden", Detects<PTBR_UNTRANSLATED_HIDDEN, RequestsAreTold>},
    {147, "requests given to one of two alike tables", Detects<PTBR_TWINS_KEPT, RequestsOfTwinsAreUnknown>},
    {148, "the title's layout taken from the port", Detects<PTBR_LAYOUT_REPLACED, TitleStaysThePorts>},
    {149, "the other Chinese taken for the chosen one", Detects<PTBR_OTHER_CHINESE, BothChineseKeepTheirPlace>},
    {150, "the language offered to developers alone", Detects<PTBR_ONLY_IN_DEVELOPMENT, OfferedAsDistributed>},
    {151, "a filled-in number left out", Detects<PTBR_NUMBERS_NOT_MARKUP, FilledNumbersStay>},
    {152, "a text of one edition alone left out", Detects<PTBR_OWN_TEXT_IGNORED, EditionsHaveTheirOwnTexts>},
    {153, "a link of one version alone left out", Detects<PTBR_VERSION_LINK_IGNORED, EditionsHaveTheirOwnTexts>},
    {154, "a text left as it is without its reason", Detects<PTBR_MISSING_NOT_EXPLAINED, EditionsHaveTheirOwnTexts>},
    {155, "another language's percent sign asked for", Detects<PTBR_PERCENT_COUNTED, PercentSignsOfOtherLanguages>},
    {156, "a message of several sentences left in English", Detects<PTBR_SENTENCES_LEFT, SentencesAreTranslatedOneByOne>},
    {157, "a sentence inside a message left in English", Detects<PTBR_NESTED_VALUE_LEFT, ValuesThatAreSentencesToo>},
    {158, "a name taken for a number", Detects<PTBR_ANY_VALUE_TAKEN, ShortRowsTakeNumbersOnly>},
    {159, "PlayStation icons in place of the chosen ones", Detects<PTBR_OWN_ICONS_ONLY, RedrawnPicturesKeepTheChosenIcons>},
    {160, "a part of a picture read from its start", Detects<PTBR_PARTIAL_READ, RedrawnPicturesInParts>},
    {161, "a damaged picture pack used", Detects<PTBR_DAMAGED_PACK_USED, DamagedPacksAreRefused>},
    {162, "every picture kept in memory", Detects<PTBR_PICTURES_ALL_KEPT, PicturesDoNotFillTheMemory>},
    {163, "a refused picture told as drawn", Detects<PTBR_REFUSED_TOLD_APPLIED, PicturesOfOtherVersionsStay>},
    {164, "PlayStation icons on a refused picture", Detects<PTBR_REFUSED_LOSES_ICONS, RedrawnPicturesKeepTheChosenIcons>},
    {165, "a picture that cannot be read taken for another version's", Detects<PTBR_UNREADABLE_TOLD_AS_OTHER, UnreadablePicturesAreTold>},
    {166, "a mod's font written over by the game's", Detects<PTBR_FONT_OF_MOD_IGNORED, FontOfAModIsCompleted>},
    {167, "a letter a mod's font leaves blank", Detects<PTBR_BLANK_LETTER_KEPT, BlankLettersOfAModAreAdded>},
    {168, "a mod's font that lacks the game's characters used", DetectsBecause<PTBR_UNFIT_FONT_USED, UnfitFontsAreLeftOut, kReason>},
    {169, "the whole translation off for a mod's font", DetectsBecause<PTBR_UNFIT_FONT_REFUSES_ALL, UnfitFontsAreLeftOut, kTold>},
    {170, "the letters of a font that is left out", Detects<PTBR_LEFT_OUT_RECORDS_KEPT, LetterRecordsOfAMod>},
    {171, "a mod's letter records not seen", Detects<PTBR_MOD_RECORDS_IGNORED, LetterRecordsOfAMod>},
    {172, "a font left out and not told", DetectsBecause<PTBR_LEFT_OUT_NOT_TOLD, UnfitFontsAreLeftOut, kTold>},
    {173, "the mod's own file laid in place of the completed one", Detects<PTBR_MOD_FILE_FIRST, FontOfAModIsCompleted>},
    {174, "a letter pressed flat over its cedilla", Detects<PTBR_LETTER_FLATTENED, LettersInLowCells>},
    {175, "a letter that moved in its cell and stays there on the screen", Detects<PTBR_LETTER_OFF_THE_LINE, LettersInLowCells>},
    {176, "the texts of the translation kept while the game runs", Detects<PTBR_TEXTS_KEPT, OnlyPortugueseReadsTheTranslation>},
    {177, "the texts of the translation read in another language", Detects<PTBR_TEXTS_FOR_EVERYONE, OnlyPortugueseReadsTheTranslation>},
    {178, "damaged texts used", Detects<PTBR_DAMAGED_TEXTS_USED, CompressedTextsAreWholeOrRefused>},
    {179, "a picture that was made and not counted", Detects<PTBR_LOADS_NOT_COUNTED, PicturesAreReplaced>},
    {180, "a character only the game's own texts prove refused", Detects<PTBR_ONLY_KNOWN_PAGES, GlyphsOfTheGamesTexts>},
    {181, "a letter without a record taken because a text has it", Detects<PTBR_SHOWN_LETTER_TAKEN, GlyphsOfTheGamesTexts>},
    {182, "an exception is no detection", ExceptionsProveNothing},
    {184, "files that could not be laid over the game's kept and watched", Detects<PTBR_FAILED_OVERLAY_KEPT, NoRoomForOverlays>},
    {185, "a start that ends because its log cannot read a file", DetectsBecause<PTBR_WATCH_STOPS_THE_START, LogFailuresChangeNothing, kSlot>},
    {139, "sound again after them", SoundAgain},
};

} // namespace

int main(int argc, char** argv) {
    if (argc > 1) return RunAnnounced<kScenarios>("ptbr counterproofs", argc, argv);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::vector<int> numbers;
    const std::vector<std::string> only = OnlyFor(argv[0]);
    for (const Scenario& scenario : kScenarios) {
        if (only.empty() || std::ranges::count(only, std::to_string(scenario.number))) numbers.push_back(scenario.number);
    }
    if (!only.empty() && numbers.size() != only.size()) {
        std::printf("TSR_TEST_ONLY names a scenario that is not here\n");
        return 1;
    }
    std::set<int> seen;
    int all_checks = 0, failed = 0;
    failed += RunSupervised(PathFromUtf8(argv[0]), numbers, [&](const std::string& line) {
        int defect = 0, checked = 0, wrong = 0;
        if (std::sscanf(line.c_str(), "seen %d:", &defect) == 1 || std::sscanf(line.c_str(), "not seen %d:", &defect) == 1) seen.insert(defect);
        if (std::sscanf(line.c_str(), "ptbr counterproofs: %d checks, %d failed", &checked, &wrong) == 2) {
            all_checks += checked, failed += wrong;
            return;
        }
        std::printf("%s\n", line.c_str());
    });
    for (int defect = PTBR_SOUND + 1; only.empty() && defect < PTBR_DEFECTS; ++defect) {
        if (seen.contains(defect)) continue;
        std::printf("FAIL defect %d was not asked about\n", defect);
        ++failed;
    }
    std::printf("ptbr counterproofs: %d checks, %d failed\n", all_checks, failed);
    return failed ? 1 : 0;
}
