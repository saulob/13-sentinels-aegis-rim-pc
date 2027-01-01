// What the log tells of the texts the game asked for, gave to an element and sent to be drawn, as rules like those of
// ptbr_rules.h. The notes src/text_watch.c makes are made here by hand; tests/text_watch_tests.c runs the real hooks.
#pragma once

#include "ptbr_rules.h"

#include <cstring>

namespace ptbr {

inline size_t Letters(std::string_view text) { return size_t(std::ranges::count_if(text, [](unsigned char c) { return std::isalpha(c) != 0; })); }

inline void Ask(const TextRequests& requests, size_t table, uint32_t record) {
    requests.list()->tables[table].asked[record / 64] |= uint64_t(1) << record % 64;
    ++requests.list()->counts->asked;
}

struct Shown {
    uint32_t given = 1, drawn = 1, clear = 0, dropped = 0;
    TextWatchTimes when{10, 20, 0, 0};
};
// As the hooks note a text that an element was given and that was sent to be drawn; a new one is lost when no place is left.
inline void Show(const TextRequests& requests, std::string_view text, const Shown& how = {}) {
    const TextWatchList& list = *requests.list();
    const uint64_t hash = text_watch_hash(text.data(), text.size());
    const auto note = [&](TextWatchSeen& place) {
        place.given += how.given, place.drawn += how.drawn, place.clear += how.clear, place.dropped += how.dropped;
        place.when = how.when;
    };
    list.counts->given += how.given, list.counts->drawn += how.drawn, list.counts->clear += how.clear, list.counts->dropped += how.dropped;
    for (size_t at = text_watch_place(hash, list.content_places);; at = (at + 1) % list.content_places) {
        TextWatchContent& content = list.contents[at];
        if (!content.hash) break;
        if (content.hash != hash) continue;
        if (!content.seen) content.seen = ++list.counts->seen_used;
        return note(list.seen[content.seen - 1]);
    }
    for (size_t tried = 0; tried < list.stranger_places; ++tried) {
        TextWatchStranger& stranger = list.strangers[(hash + tried) & (list.stranger_places - 1)];
        if (stranger.hash && stranger.hash != hash) continue;
        stranger.hash = hash;
        stranger.length = uint32_t(text.size());
        std::memcpy(stranger.text, text.data(), std::min(text.size(), sizeof(stranger.text) - 1));
        stranger.ready = 1;
        return note(stranger.seen);
    }
    ++list.counts->strangers_lost;
}

inline RequestedTable MadeTable(const std::string& path, const std::vector<std::string>& originals, const std::map<size_t, std::string>& translated, const std::set<size_t>& kept = {}) {
    RequestedTable table{path, uint32_t(1000 + originals.size()), uint32_t(originals.size()), {}, RecordIds(path, originals), originals, originals};
    for (size_t i = 0; i < originals.size(); ++i) {
        table.classes.push_back(originals[i].empty() ? TextClass::kEmpty : translated.contains(i) ? TextClass::kTranslated : kept.contains(i) ? TextClass::kIntentionalOriginal : TextClass::kUntranslated);
        if (translated.contains(i)) table.shown[i] = translated.at(i);
    }
    return table;
}

inline const std::vector<std::string> kLines = {"Where are you going?", "", "Juro Izumi", "%s found %d coins", "The end is near", "Old town", "100%% ready", "Ready?"};
inline const std::map<size_t, std::string> kLinesInPortuguese = {{0, "Aonde você vai?"}, {3, "%s encontrou %d moedas"}, {4, "O fim está próximo"}, {6, "100%% pronto"}, {7, "Pronto?"}};
inline TextRequests MadeRequests() { return TextRequests(std::vector<RequestedTable>{MadeTable(kStory, kLines, kLinesInPortuguese, {2})}); }

inline const TextRequests::Observed* LineOf(const TextRequests::Presented& seen, uint32_t index) {
    const auto line = std::ranges::find_if(seen.lines, [&](const TextRequests::Observed& one) { return !one.table.empty() && one.index == index; });
    return line == seen.lines.end() ? nullptr : &*line;
}

// Asked for is no more than that; only what was sent to be drawn is observed.
inline std::string RequestsAreNotDrawn() {
    const TextRequests requests = MadeRequests();
    for (const uint32_t record : {0u, 2u, 4u}) Ask(requests, 0, record);
    TextRequests::Presented seen = requests.Look();
    WANT(seen.records.asked == 3 && !seen.records.given && !seen.records.drawn && !seen.DrawnTexts());
    WANT(std::string(seen.OriginalLanguage()) == "not-observed");
    const TextRequests::Observed* name = LineOf(seen, 2);
    WANT(name && std::string(name->Stage()) == "asked" && name->text_class == TextClass::kIntentionalOriginal);
    Show(requests, "Aonde você vai?", {.given = 1, .drawn = 0});
    seen = requests.Look();
    WANT(seen.records.given == 1 && !seen.records.drawn && seen.given_only[size_t(TextClass::kTranslated)] == 1 && std::string(seen.OriginalLanguage()) == "not-observed");
    return {};
}
inline std::string DrawnTextsAreObserved() {
    const TextRequests requests = MadeRequests();
    for (const uint32_t record : {0u, 2u, 4u}) Ask(requests, 0, record);
    Show(requests, "Aonde você\nvai?"); // wrapped by the game
    Show(requests, "Aonde você vai?", {.given = 0, .drawn = 600});
    Show(requests, "Juro Izumi");
    const TextRequests::Presented seen = requests.Look();
    WANT(seen.records.asked == 3 && seen.records.drawn == 2 && seen.DrawnTexts() == 2);
    WANT(seen.Drawn(TextClass::kTranslated) == 1 && seen.Drawn(TextClass::kIntentionalOriginal) == 1 && std::string(seen.OriginalLanguage()) == "none-seen");
    const auto ranges = requests.Ranges();
    WANT(ranges.size() == 2 && ranges[0].asked == "0,2,4" && ranges[1].drawn == "0,2");
    WANT(seen.lines.size() == 1 && seen.lines[0].drawn == 1 && seen.lines[0].id == IdOf(kStory, "Juro Izumi"));
    return {};
}
// A name, a sign or a number that stays on purpose, and an empty text, are no English left behind.
inline std::string KeptAndEmptyTextsAreNoProblem() {
    const TextRequests requests = MadeRequests();
    for (const uint32_t record : {1u, 2u}) Ask(requests, 0, record);
    Show(requests, "Juro Izumi");
    const TextRequests::Presented seen = requests.Look();
    WANT(seen.records.Asked(TextClass::kEmpty) == 1 && seen.records.Asked(TextClass::kIntentionalOriginal) == 1 && !seen.records.Asked(TextClass::kUntranslated));
    WANT(std::ranges::none_of(seen.lines, [](const auto& line) { return IsProblem(line.text_class); }) && std::string(seen.OriginalLanguage()) == "none-seen");
    return {};
}
// The English of a record that has a translation, however it got to the screen.
inline std::string EnglishOnTheScreenIsTold() {
    const TextRequests requests = MadeRequests();
    Ask(requests, 0, 4);
    Show(requests, "The end is near", {.given = 1, .drawn = 3, .when = {100, 130, 0, 0}});
    const TextRequests::Presented seen = requests.Look();
    WANT(std::string(seen.OriginalLanguage()) == "seen" && seen.Drawn(TextClass::kRenderedOriginal) == 1 && !seen.records.drawn);
    WANT(seen.lines.size() == 1 && seen.lines[0].text_class == TextClass::kRenderedOriginal && seen.lines[0].id == IdOf(kStory, "The end is near") && seen.lines[0].index == 4);
    WANT(seen.lines[0].drawn == 3 && seen.lines[0].when.first_frame == 100 && seen.lines[0].when.last_frame == 130);
    return {};
}
inline std::string UntranslatedTextsAreTold() {
    const TextRequests requests = MadeRequests();
    Ask(requests, 0, 5);
    Show(requests, "Old town");
    const TextRequests::Presented seen = requests.Look();
    WANT(std::string(seen.OriginalLanguage()) == "seen" && seen.lines.size() == 1 && seen.lines[0].text_class == TextClass::kUntranslated && seen.lines[0].asked);
    return {};
}
// Values the game fills in: the text they make is known by its record, in either language, and so is English in a value.
inline std::string FilledInTextsAreKnown() {
    {
        const TextRequests requests = MadeRequests();
        for (const uint32_t record : {3u, 6u}) Ask(requests, 0, record);
        Show(requests, "Juro Izumi encontrou 12 moedas");
        Show(requests, "100% pronto");
        const TextRequests::Presented seen = requests.Look();
        WANT(seen.Drawn(TextClass::kDynamic) == 1 && seen.Drawn(TextClass::kTranslated) == 1 && seen.records.drawn == 2 && seen.lines.empty());
        WANT(std::string(seen.OriginalLanguage()) == "none-seen");
    }
    {
        const TextRequests requests = MadeRequests();
        Show(requests, "Juro Izumi found 12 coins");
        const TextRequests::Presented seen = requests.Look();
        WANT(seen.lines.size() == 1 && seen.lines[0].text_class == TextClass::kRenderedOriginal && seen.lines[0].filled_in && seen.lines[0].index == 3 && std::string(seen.OriginalLanguage()) == "seen");
    }
    const TextRequests requests = MadeRequests();
    Show(requests, "The end is near encontrou 12 moedas");
    Show(requests, "Aonde você vai?\nThe end is near");
    const TextRequests::Presented seen = requests.Look();
    WANT(seen.Drawn(TextClass::kPartial) == 2 && seen.lines.size() == 2 && seen.lines[0].index == 4 && seen.lines[1].index == 4 && std::string(seen.OriginalLanguage()) == "seen");
    return {};
}
// A text no table explains is neither English nor translated: it is told by its hash, with a guess that proves nothing.
inline std::string StrangeTextsAreUnknown() {
    const TextRequests requests = MadeRequests();
    Show(requests, "This is the text that is not in the tables of the game");
    Show(requests, "Lv");
    const TextRequests::Presented seen = requests.Look();
    WANT(seen.Drawn(TextClass::kUnknown) == 1 && seen.times.without_letters == 1 && seen.lines.size() == 1);
    WANT(seen.lines[0].table.empty() && seen.lines[0].hash && std::string(seen.lines[0].looks) == "english" && std::string(seen.OriginalLanguage()) == "possible" && seen.looks_original == 1);
    const TextRequests quiet = MadeRequests();
    Show(quiet, "Zzyx Qwrt");
    WANT(std::string(quiet.Look().OriginalLanguage()) == "none-identified");
    return {};
}
// Texts the game puts one after the other: whole ones in Portuguese, and one with a part of the original.
inline std::string PartsOfTextsAreKnown() {
    const TextRequests requests = MadeRequests();
    Show(requests, "Pronto? - Aonde você vai? 12");
    Show(requests, "Juro Izumi / Pronto?");
    TextRequests::Presented seen = requests.Look();
    WANT(seen.Drawn(TextClass::kDynamic) == 2 && seen.lines.empty() && std::string(seen.OriginalLanguage()) == "none-seen");
    Show(requests, "Aonde você vai? The end is near (3)");
    Show(requests, "Juro Izumi: Old"); // a part that is no whole text accuses nobody
    seen = requests.Look();
    const auto partly = std::ranges::find_if(seen.lines, [](const auto& line) { return line.text_class == TextClass::kPartial; });
    WANT(partly != seen.lines.end() && partly->index == 4 && partly->filled_in && partly->id == IdOf(kStory, "The end is near"));
    WANT(seen.Drawn(TextClass::kPartial) == 1 && seen.Drawn(TextClass::kUnknown) == 1 && std::string(seen.OriginalLanguage()) == "seen");
    return {};
}
// Letters no Portuguese text has say that a text is not one, also when no table explains it.
inline std::string OtherScriptsAreTold() {
    const TextRequests requests = MadeRequests();
    Show(requests, "どこへ行くの");
    Show(requests, "你要去哪裡");
    Show(requests, "・・・ Ação");
    std::string longer;
    while (longer.size() < 300) longer += "どこ";
    Show(requests, longer);
    const TextRequests::Presented seen = requests.Look();
    WANT(seen.Drawn(TextClass::kForeignScript) == 3 && seen.Drawn(TextClass::kUnknown) == 1 && std::string(seen.OriginalLanguage()) == "seen");
    std::multiset<std::string> looks;
    for (const auto& line : seen.lines) looks.insert(line.looks);
    WANT(looks.count("japanese") == 2 && looks.count("japanese-or-chinese") == 1);
    return {};
}
// How far each text got: one that was only drawn transparent, or that the queue never took, was not observed.
inline std::string StagesAreTold() {
    const TextRequests requests = MadeRequests();
    for (const uint32_t record : {0u, 2u, 4u, 5u, 7u}) Ask(requests, 0, record);
    Show(requests, "Aonde você vai?", {.given = 1, .drawn = 5, .when = {10, 14, 0, 0}});
    Show(requests, "Juro Izumi", {.given = 1, .drawn = 5, .when = {10, 40, 0, 0}});
    Show(requests, "Old town", {.given = 1, .drawn = 3, .clear = 3, .when = {10, 20, 0, 0}});
    Show(requests, "The end is near", {.given = 1, .drawn = 4, .clear = 1, .dropped = 3, .when = {10, 20, 0, 0}});
    Show(requests, "Pronto?", {.given = 2, .drawn = 0});
    TextRequests::Presented seen = requests.Look();
    WANT(seen.records.asked == 5 && seen.records.given == 4 && seen.records.drawn == 2 && seen.DrawnTexts() == 2);
    WANT(seen.never_queued == 2 && seen.presented == 1 && !seen.DrawnProblems() && std::string(seen.OriginalLanguage()) == "none-seen");
    const auto stage = [&](uint32_t index) { return LineOf(seen, index) ? std::string(LineOf(seen, index)->Stage()) : std::string("no line"); };
    WANT(stage(2) == "drawn" && stage(5) == "transparent" && stage(4) == "dropped");
    Show(requests, "Old town", {.given = 0, .drawn = 1, .when = {10, 30, 0, 0}}); // for one frame, and others came after it
    seen = requests.Look();
    WANT(stage(5) == "presented" && seen.DrawnProblems() == 1 && seen.presented == 2 && std::string(seen.OriginalLanguage()) == "seen");
    return {};
}
// What was not noted for want of room, or could not be read, leaves no room for "no original was seen".
inline std::string LostTextsAreNoSuccess() {
    for (uint64_t TextWatchCounts::*const lost : {&TextWatchCounts::strangers_lost, &TextWatchCounts::seen_lost, &TextWatchCounts::unreadable}) {
        const TextRequests requests = MadeRequests();
        WANT(std::string(requests.Look().OriginalLanguage()) == "not-observed");
        Show(requests, "Pronto?");
        WANT(std::string(requests.Look().OriginalLanguage()) == "none-seen");
        requests.list()->counts->*lost = 1;
        WANT(std::string(requests.Look().OriginalLanguage()) == "none-identified");
    }
    return {};
}
// The ids are kept as numbers and told as they were; one that is made in another way is not told.
inline std::string IdsAreWhole() {
    std::vector<std::string> own(300, "same");
    own.push_back("other");
    RequestedTable table = MadeTable("fms/some_table-2.fms", own, {});
    table.ids[1] = "elsewhere-00000000ab-65535";
    table.ids[2] = "elsewhere-00000000ab-65536";
    table.ids[3] = "short-ab-1";
    table.ids[4] = "";
    const std::vector<std::string> ids = table.ids;
    table.batches.assign(own.size(), 3);
    const TextRequests requests(std::vector<RequestedTable>{std::move(table)});
    for (uint32_t i = 0; i < own.size(); ++i) Ask(requests, 0, i);
    const TextRequests::Presented seen = requests.Look();
    WANT(seen.lines.size() == own.size());
    for (const auto& line : seen.lines) WANT(line.batch == 3 && line.id == (line.index >= 2 && line.index <= 4 ? "" : ids[line.index]));
    return {};
}
// The same words in two records, one of which was asked for; and Portuguese that is spelled as the English of another record.
inline std::string EqualTextsAreNoFalseAlarm() {
    const std::vector<std::string> own = {"Final", "The last one", "Error", "Fault"};
    const TextRequests requests({MadeTable(kTips, own, {{0, "Último"}, {1, "Final"}, {2, "Erro"}, {3, "Erro"}})});
    Ask(requests, 0, 1);
    Ask(requests, 0, 3);
    Show(requests, "Final");
    Show(requests, "Erro");
    const TextRequests::Presented seen = requests.Look();
    WANT(seen.lines.empty() && seen.records.drawn == 2 && std::string(seen.OriginalLanguage()) == "none-seen" && seen.Drawn(TextClass::kTranslated) == 2);
    return {};
}
// Tables with the same head: the empty ones the battles read are known, and those that differ claim nothing.
inline std::string AlikeTablesAreOne() {
    const std::vector<std::string> empty(386);
    std::vector<RequestedTable> tables;
    for (const char* path : {"battlestagedata/a_64.fms", "battlestagedata/b_64.fms", "battlestagedata/c_64.fms"}) tables.push_back(MadeTable(path, empty, {}));
    tables.push_back(MadeTable("fms/one.fms", {"One", "Two"}, {{0, "Um"}}));
    tables.push_back(MadeTable("fms/other.fms", {"Uno", "Two"}, {}));
    const TextRequests requests(std::move(tables));
    WANT(requests.list()->count == 2 && requests.alike() == 5 && requests.list()->tables[0].records == 386);
    for (uint32_t record = 0; record < 386; ++record) Ask(requests, 0, record);
    Ask(requests, 1, 0);
    Ask(requests, 1, 1);
    const TextRequests::Presented seen = requests.Look();
    WANT(seen.records.Asked(TextClass::kEmpty) == 386 && seen.records.Asked(TextClass::kUnknown) == 1 && seen.records.Asked(TextClass::kUntranslated) == 1 && !seen.records.Asked(TextClass::kTranslated));
    const auto ranges = requests.Ranges();
    WANT(ranges.size() == 2 && ranges[0].path == "battlestagedata/a_64.fms+2" && ranges[0].asked == "0-385" && ranges[1].path == "fms/one.fms|fms/other.fms");
    return {};
}

// ------------------------------------------------------------- in the log ---

inline std::string ReportOf(TranslationLog& log, std::vector<std::string>& lines, bool partial = false) {
    lines.clear();
    log.Summarize(partial);
    std::string all;
    for (const std::string& line : lines) all += line + "\n";
    return all;
}

// Session 094 again: the requests it told, with what was behind each number.
inline std::string Session094IsExplained() {
    std::vector<std::string> own(1428 + 200), files(386);
    std::map<size_t, std::string> translated;
    std::set<size_t> kept;
    for (size_t i = 359; i < own.size(); ++i) {
        own[i] = "English text number " + std::to_string(i);
        if (i < 379) kept.insert(i);
        else translated[i] = "Texto em português número " + std::to_string(i);
    }
    std::vector<std::string> lines;
    TranslationLog log([&](const std::string& line) { lines.push_back(line); });
    log.Start({});
    std::vector<RequestedTable> tables;
    tables.push_back(MadeTable(kStory, own, translated, kept));
    tables.push_back(MadeTable("battlestagedata/bt_stage00_64.fms", files, {}));
    log.WatchTexts(std::move(tables), true);
    log.TextsAreWatched(true);
    for (uint32_t record = 0; record < 1428; ++record) Ask(*log.requests(), 0, record);
    for (uint32_t record = 0; record < 386; ++record) Ask(*log.requests(), 1, record);
    std::string all = ReportOf(log, lines), report = SummaryOf(all);
    WANT(FieldOf(report, "RequestedRecords") == "1814" && FieldOf(report, "RequestedTranslated") == "1049" && FieldOf(report, "RequestedKept") == "20" && FieldOf(report, "RequestedEmpty") == "745");
    WANT(FieldOf(report, "RequestedUntranslated") == "0" && FieldOf(report, "ObservedRecords") == "0" && FieldOf(report, "UnknownRequests") == "0");
    std::vector<std::string> told = LinesOf(all, "PTBR_PRESENTED");
    WANT(told.size() == 1 && FieldOf(told[0], "OriginalLanguage") == "not-observed");
    WANT(Has(FieldOf(told[0], "Note"), "as on the title screen"));
    WANT(LinesOf(all, "PTBR_TEXT_OBSERVED").size() == 20);
    for (size_t i = 359; i < 1428; ++i) Show(*log.requests(), translated.contains(i) ? translated[i] : own[i]);
    all = ReportOf(log, lines);
    WANT(FieldOf(SummaryOf(all), "ObservedRecords") == "1069" && FieldOf(LinesOf(all, "PTBR_PRESENTED")[0], "OriginalLanguage") == "none-seen");
    WANT(FieldOf(LinesOf(all, "PTBR_PRESENTED")[0], "Note") == "none");
    return {};
}
// Each unknown request by its table and the code that asked, and the scene that was read last.
inline std::string UnknownRequestsAreIdentified() {
    std::vector<std::string> lines;
    TranslationLog log([&](const std::string& line) { lines.push_back(line); });
    log.Start({});
    log.Watch({{"ROBO_US.CPK", "roundscript/s01.rsc", 0, 100}, {"ROBO_US.CPK", "roundscript/s02.rsc", 100, 100}, {"ROBO_US.CPK", "fms/a.fms", 200, 100}});
    log.WatchTexts({MadeTable(kStory, kLines, kLinesInPortuguese)}, true);
    log.TextsAreWatched(true);
    const TextWatchList& list = *log.requests()->list();
    log.OnRead("/app0/ROBO_US.CPK", 120, 10);
    log.OnRead("/app0/ROBO_US.CPK", 220, 10); // a table is no scene
    const uint16_t scene = uint16_t(*list.scene);
    WANT(scene != 0);
    list.requests[3] = {77, 3456, 386, 0x1d4e75, 386, 386, 0, 385, {900, 901, scene, scene}};
    list.requests[9] = {78, 99, 5, 0, 1, 0, 2, 2, {0, 0, 0, 0}};
    list.counts->unknown_asked = 387;
    Ask(*log.requests(), 0, 5);
    Show(*log.requests(), "Old town", {.given = 1, .drawn = 1, .when = {5, 6, 0, scene}});
    const std::string all = ReportOf(log, lines);
    const std::vector<std::string> told = LinesOf(all, "PTBR_REQUEST_UNKNOWN");
    WANT(told.size() == 2 && FieldOf(told[0], "records") == "386" && FieldOf(told[0], "caller") == "+0x1d4e75" && FieldOf(told[0], "empty") == "386" && FieldOf(told[0], "scene") == "roundscript/s02.rsc");
    WANT(FieldOf(told[1], "caller") == "outside" && FieldOf(told[1], "scene") == "none" && FieldOf(SummaryOf(all), "UnknownRequests") == "387");
    const std::vector<std::string> texts = LinesOf(all, "PTBR_TEXT_OBSERVED");
    WANT(texts.size() == 1 && FieldOf(texts[0], "first_scene") == "none" && FieldOf(texts[0], "last_scene") == "roundscript/s02.rsc" && FieldOf(texts[0], "first_frame") == "5" && FieldOf(texts[0], "class") == "PT_BR_UNTRANSLATED");
    return {};
}
// A summary before the end tells a new problem once; the end tells all of them with their last counts, however often it comes.
inline std::string ProblemsAreToldBeforeTheEnd() {
    std::vector<std::string> lines;
    TranslationLog log([&](const std::string& line) { lines.push_back(line); });
    log.Start({});
    log.WatchTexts({MadeTable(kStory, kLines, kLinesInPortuguese, {2})}, true);
    log.TextsAreWatched(true);
    Ask(*log.requests(), 0, 2);
    Show(*log.requests(), "Juro Izumi");
    Show(*log.requests(), "The end is near");
    std::string all = ReportOf(log, lines, true);
    WANT(LinesOf(all, "PTBR_TEXT_OBSERVED").size() == 1 && FieldOf(LinesOf(all, "PTBR_TEXT_OBSERVED")[0], "class") == "PT_BR_RENDERED_ORIGINAL" && FieldOf(LinesOf(all, "PTBR_PRESENTED")[0], "State") == "running");
    all = ReportOf(log, lines, true);
    WANT(LinesOf(all, "PTBR_TEXT_OBSERVED").empty());
    Show(*log.requests(), "The end is near");
    for (int i = 0; i < 2; ++i) {
        all = ReportOf(log, lines);
        WANT(LinesOf(all, "PTBR_TEXT_OBSERVED").size() == 2 && FieldOf(LinesOf(all, "PTBR_TEXT_OBSERVED")[0], "drawn") == "2" && FieldOf(SummaryOf(all), "State") == "ended");
    }
    return {};
}
// However many texts there are, the lines and the memory have an end and what is left out is counted.
inline std::string TheReportHasAnEnd() {
    std::vector<std::string> own;
    for (int i = 0; i < 3000; ++i) own.push_back("English text number " + std::to_string(i));
    std::vector<std::string> lines;
    TranslationLog log([&](const std::string& line) { lines.push_back(line); });
    log.Start({});
    log.WatchTexts({MadeTable(kStory, own, {})}, true);
    log.TextsAreWatched(true);
    const size_t memory = log.requests()->memory();
    for (uint32_t i = 0; i < own.size(); ++i) Ask(*log.requests(), 0, i), Show(*log.requests(), own[i]);
    for (int i = 0; i < 500; ++i) Show(*log.requests(), "made by the game " + std::string(size_t(i / 26 + 1), 'x') + char('a' + i % 26));
    const std::string all = ReportOf(log, lines);
    const std::vector<std::string> told = LinesOf(all, "PTBR_TEXT_OBSERVED"), unknown = LinesOf(all, "PTBR_TEXT_UNKNOWN");
    WANT(told.size() == 401 && FieldOf(told.back(), "more") == "2600" && unknown.size() == 101 && FieldOf(unknown.back(), "more") == "400");
    WANT(log.requests()->memory() > memory && log.requests()->memory() <= log.requests()->most_memory() && log.requests()->most_memory() < 4u << 20 && FieldOf(LinesOf(all, "PTBR_PRESENTED")[0], "Untranslated") == "3000");
    return {};
}
// Hashes, ids and numbers: no text of the game or of the translation, and every line in the form the tools read.
inline std::string TheReportHoldsNoTexts() {
    std::vector<std::string> lines;
    TranslationLog log([&](const std::string& line) { lines.push_back(line); });
    log.Start({});
    log.WatchTexts({MadeTable(kStory, kLines, kLinesInPortuguese, {2})}, true);
    log.TextsAreWatched(true);
    std::vector<std::string> shown = kLines;
    for (const auto& [index, text] : kLinesInPortuguese) shown.push_back(text);
    shown.insert(shown.end(), {"a secret text made by the game", "Juro Izumi found 12 coins"});
    for (const std::string& text : shown) {
        if (!text.empty()) Show(*log.requests(), text);
    }
    const std::string all = ReportOf(log, lines);
    for (const std::string& text : shown) WANT(Letters(text) < 3 || !Has(all, text));
    WANT(!Has(all, "secret") && LinesOf(all, "PTBR_TEXT_UNKNOWN").size() == 1);
    for (const std::string& line : lines) {
        WANT(line.starts_with("PTBR_") || line.starts_with("PTBR SUMMARY "));
        bool quoted = false;
        size_t values = 0;
        for (const char c : line) {
            quoted ^= c == '"';
            values += c == '=' && !quoted;
        }
        WANT(!quoted && values > 0 && std::ranges::none_of(line, [](char c) { return static_cast<unsigned char>(c) < ' '; }));
    }
    return {};
}

// --------------------------------------------------------- in a started game ---

// The tables of a started game: the translation's classes and ids, another file's texts, an empty table with a longer end.
inline std::string StartedGamesAreObserved() {
    std::string stage = Table(std::vector<std::string>(9));
    stage += std::string(28, '\0');
    Corpus corpus = CorpusFor();
    corpus.texts[kTips][IdOf(kTips, Tips("English")[3])].state = "ignored";
    Game game("CUSA19620-1.00", Fonts(), {}, {{"BattleStageData/bt_stage00_64.fms", stage}, {"FMS/names.fms", Table({"A name nobody translated"})}, {"FR/FMS/other.fms", Table({"Un nom"})}});
    game.Start(corpus);
    const TextRequests* requests = SessionLog()->requests();
    WANT(requests && requests->list()->count == 5);
    tsr_ptbr_texts_watched(1);
    const auto table_with = [&](size_t records) {
        for (size_t i = 0; i < requests->list()->count; ++i) {
            if (requests->list()->tables[i].records == records) return i;
        }
        throw std::runtime_error("a table is not watched");
    };
    for (uint32_t record = 0; record < 9; ++record) Ask(*requests, table_with(9), record);
    for (const uint32_t record : {0u, 1u, 3u}) Ask(*requests, table_with(4), record);
    Show(*requests, "Dica com @c(10)cor@/c");
    Show(*requests, Tips("English")[3]);
    std::string all = game.Report();
    std::string report = SummaryOf(all);
    WANT(FieldOf(report, "RequestedEmpty") == "10" && FieldOf(report, "RequestedKept") == "1" && FieldOf(report, "RequestedTranslated") == "1" && FieldOf(report, "ObservedRecords") == "2" && FieldOf(report, "RequestedUntranslated") == "0");
    WANT(FieldOf(LinesOf(all, "PTBR_PRESENTED")[0], "OriginalLanguage") == "none-seen");
    Show(*requests, Tips("English")[0]);
    Show(*requests, "A name nobody translated");
    all = game.Report();
    const std::vector<std::string> told = LinesOf(all, "PTBR_TEXT_OBSERVED");
    WANT(FieldOf(LinesOf(all, "PTBR_PRESENTED")[0], "OriginalLanguage") == "seen" && told.size() == 3);
    std::set<std::string> ids;
    for (const std::string& line : told) ids.insert(FieldOf(line, "id") + " " + FieldOf(line, "class"));
    WANT(ids.contains(IdOf(kTips, Tips("English")[0]) + " PT_BR_RENDERED_ORIGINAL") && ids.contains(IdOf("fms/names.fms", "A name nobody translated") + " PT_BR_UNTRANSLATED"));
    return {};
}
// Each decision has a class of its own in the log, with the batch it belongs to; the letters of the game say when a decision
// was made for another text.
inline std::string DecisionsAreToldApart() {
    const std::vector<std::string> own = {"Juro Izumi", "???", "dev only", "Radio", "Cloud nobody read", "Studio"};
    const auto run = [&](const std::string& build, const std::string& language, const std::vector<std::string>& shown) {
        Corpus corpus;
        std::vector<std::string> records = shown; // and one that is translated: without any the version keeps all of its texts
        records.push_back(language == "english" ? "Something else" : "別の何か");
        corpus.Add("fms/kept.fms", "Something else", "Outra coisa");
        if (language != "english") corpus.sources[language]["fms/kept.fms"][IdOf("fms/kept.fms", records.back())] = IdOf("fms/kept.fms", "Something else");
        for (size_t i = 0; i < own.size(); ++i) {
            Corpus::Entry& entry = corpus.texts["fms/kept.fms"][IdOf("fms/kept.fms", own[i])];
            entry.state = i == 4 ? "blocked" : "ignored";
            entry.kept = std::array{"name", "symbol", "unused", "same", "", "credit"}[i];
            entry.batch = int(i % 5 + 1);
            if (language != "english" && i != 5) corpus.sources[language]["fms/kept.fms"][IdOf("fms/kept.fms", shown[i])] = IdOf("fms/kept.fms", own[i]);
        }
        if (language != "english") corpus.unlinked[language].push_back(IdOf("fms/kept.fms", shown[5]));
        Game game(build, Fonts(), {}, {{"FMS/kept.fms", Table(records)}});
        game.Start(corpus);
        tsr_ptbr_texts_watched(1);
        for (const std::string& text : shown) Show(*SessionLog()->requests(), text);
        const std::string all = game.Report();
        std::map<std::string, std::string> classes;
        for (const std::string& line : LinesOf(all, "PTBR_TEXT_OBSERVED")) classes[FieldOf(line, "index")] = FieldOf(line, "class") + " " + FieldOf(line, "batch") + " " + FieldOf(line, "build");
        return std::pair(classes, LinesOf(all, "PTBR_PRESENTED").at(0));
    };
    auto [classes, counts] = run("CUSA19620-1.00", "english", own);
    WANT(classes["0"] == "PT_BR_PROPER_NAME PTBR-T01 CUSA19620-1.00" && classes["2"] == "PT_BR_TECHNICAL PTBR-T03 CUSA19620-1.00" && classes["3"] == "PT_BR_INTENTIONAL_ORIGINAL PTBR-T04 CUSA19620-1.00");
    WANT(classes["4"] == "PT_BR_UNTRANSLATED PTBR-T05 CUSA19620-1.00" && classes["5"] == "PT_BR_PROPER_NAME PTBR-T01 CUSA19620-1.00");
    WANT(FieldOf(counts, "ProperName") == "2" && FieldOf(counts, "Technical") == "1" && FieldOf(counts, "IntentionalOriginal") == "1" && FieldOf(counts, "Untranslated") == "1" && FieldOf(counts, "Problems") == "1");
    std::tie(classes, counts) = run("CUSA10602-1.00", "japanese", {"十郎いずみ", "???", "開発用", "Radio", "雲の名前", "日本だけの文"});
    WANT(classes["0"] == "PT_BR_UNTRANSLATED PTBR-T01 CUSA10602-1.00" && classes["2"] == "PT_BR_UNTRANSLATED PTBR-T03 CUSA10602-1.00" && classes["3"] == "PT_BR_INTENTIONAL_ORIGINAL PTBR-T04 CUSA10602-1.00");
    WANT(classes["5"] == "PT_BR_OTHER_VERSION none CUSA10602-1.00" && FieldOf(counts, "OtherVersion") == "1" && FieldOf(counts, "OriginalLanguage") == "seen");
    return {};
}
// A table only one version has, with texts of its own and no English one: it is translated, and nowhere else is it missed.
inline std::string TablesOfOneVersionAreTranslated() {
    const std::string table = "roundscript/r15.fms", noise = "…ガガ…";
    Corpus corpus = CorpusFor();
    corpus.own["japanese"][table][IdOf(table, noise)] = {"...Krr...", "reviewed", {}, {}, 3};
    corpus.sources["japanese"];
    Game game("CUSA10602-1.00", Fonts(), {}, {{"RoundScript/r15.fms", Table({noise, ""})}});
    game.Start(corpus);
    WANT(game.Texts(table) == (std::vector<std::string>{"...Krr...", ""}));
    Game other("CUSA10602-1.03");
    other.Start(corpus);
    WANT(LinesOf(other.log, "PTBR_FALLBACK").empty() && LinesOf(other.log, "PTBR_UNKNOWN_FORMAT").empty());
    return {};
}
// owners.json: a digit for each text or one for all, and why a text stays. One that is older than the texts tells nothing
// and stops nothing.
inline std::string OwnersOfTextsAreRead() {
    const auto load = [](const std::string& digits) {
        const std::string language = R"({"format":1,"released":true,"letters":"a"})";
        const std::string texts = R"({"format":1,"table":"fms/a.fms","entries":{"a-1":{"text":"x","state":"reviewed"},"a-2":{"text":"","state":"ignored"},"a-3":{"text":"z","state":"reviewed"}}})";
        const std::string owners = R"({"format":1,"tables":{"fms/a.fms":")" + digits + R"(","fms/gone.fms":"1"},"kept":{"a-2":"name","a-3":"symbol"}})";
        const auto file = [](const char* name, const std::string& text) { return EmbeddedFile{name, reinterpret_cast<const uint8_t*>(text.data()), text.size()}; };
        const std::array<EmbeddedFile, 3> files{file("language.json", language), file("owners.json", owners), file("a.json", texts)};
        return LoadTextCorpus(files);
    };
    const auto batches = [](const TextCorpus& corpus) {
        std::string all;
        for (const char* id : {"a-1", "a-2", "a-3"}) all += char('0' + corpus.texts.at("fms/a.fms").at(id).batch);
        return all;
    };
    const TextCorpus each = load("152");
    WANT(each.errors.empty() && batches(each) == "152" && each.texts.at("fms/a.fms").at("a-2").kept == "name" && each.texts.at("fms/a.fms").at("a-3").kept.empty());
    WANT(batches(load("4")) == "444" && batches(load("12")) == "000" && load("12").errors.empty() && batches(load("1x9")) == "100");
    return {};
}
// A Japanese or Chinese record is told by the English record it stands for.
inline std::string RegionsAreObserved() {
    Corpus corpus;
    corpus.Add(kTips, Tips("English")[0], "Dica com @c(10)cor@/c");
    corpus.sources["japanese"][kTips][IdOf(kTips, Tips("Japanese")[0])] = IdOf(kTips, Tips("English")[0]);
    Game game("CUSA10602-1.00");
    game.Start(corpus);
    const TextRequests* requests = SessionLog()->requests();
    tsr_ptbr_texts_watched(1);
    Show(*requests, Tips("Japanese")[0]);
    const std::vector<std::string> told = LinesOf(game.Report(), "PTBR_TEXT_OBSERVED");
    WANT(told.size() == 1 && FieldOf(told[0], "id") == IdOf(kTips, Tips("English")[0]) && FieldOf(told[0], "class") == "PT_BR_RENDERED_ORIGINAL");
    return {};
}
// Refused texts, and a translation that could not be used at all: the game's own text on the screen is a problem that is told.
inline std::string FallbacksAreTold() {
    Corpus corpus = CorpusFor();
    corpus.texts[kTips][IdOf(kTips, Tips("English")[3])].text = "sem o botão";
    Game game;
    game.Start(corpus);
    tsr_ptbr_texts_watched(1);
    Show(*SessionLog()->requests(), Tips("English")[3]);
    std::string all = game.Report();
    WANT(LinesOf(all, "PTBR_TEXT_OBSERVED").size() == 1 && FieldOf(LinesOf(all, "PTBR_TEXT_OBSERVED")[0], "class") == "PT_BR_REFUSED");
    game.fonts.image[size_t(game.fonts.places[1].address) + 'A' * 8] ^= 1;
    game.Start(CorpusFor());
    tsr_ptbr_texts_watched(1);
    Show(*SessionLog()->requests(), Tips("English")[0]);
    all = game.Report();
    WANT(FieldOf(LinesOf(all, "PTBR_TEXT_OBSERVED").at(0), "class") == "PT_BR_FALLBACK" && FieldOf(LinesOf(all, "PTBR_PRESENTED").at(0), "OriginalLanguage") == "seen");
    return {};
}
// An official language is not watched or logged, not even when the log is asked for; and beside a translation mod the
// game's own texts are no problem.
inline std::string OtherLanguagesHaveNoProblems() {
    for (const char* value : {"1", "detail"}) {
        const Environment asked(kLogVariable, value);
        Game game;
        WANT(game.Start(CorpusFor(), {{kTextLanguageKey, "english"}}) == -1);
        WANT(!SessionLog() && !tsr_ptbr_texts() && !game.observed() && LinesOf(game.log, "PTBR").empty());
        if (std::string problem = ShowsOwnGame(game); !problem.empty()) return problem;
    }
    std::vector<std::string> lines;
    TranslationLog log([&](const std::string& line) { lines.push_back(line); });
    log.Start({});
    log.WatchTexts({MadeTable(kStory, kLines, kLinesInPortuguese)}, false);
    log.TextsAreWatched(true);
    Show(*log.requests(), "The end is near");
    const std::string all = ReportOf(log, lines);
    WANT(LinesOf(all, "PTBR_TEXT_OBSERVED").empty() && FieldOf(LinesOf(all, "PTBR_PRESENTED").at(0), "OriginalLanguage") == "not-translating");
    return {};
}
// Without the hooks nothing is claimed of what was drawn.
inline std::string NothingIsClaimedWithoutHooks() {
    Game game;
    game.Start(CorpusFor());
    Show(*SessionLog()->requests(), "Dica com @c(10)cor@/c");
    tsr_ptbr_texts_watched(0);
    const std::string all = game.Report(), report = SummaryOf(all);
    WANT(FieldOf(report, "TextWatch") == "off" && FieldOf(report, "ObservedRecords") == "unknown" && LinesOf(all, "PTBR_PRESENTED").empty() && LinesOf(all, "PTBR_TEXT_OBSERVED").empty());
    return ShowsTranslation(game, "English");
}

// ------------------------------------------------------------------- widths ---

// A text is held against what the game's official texts take in its place, with the sizes its marks give it. Every one that
// is wider is told with its numbers.
inline std::string WidthsAreMeasuredInTheirPlace() {
    const std::string table = "fms/stagename.fms"; // 610 in the game's code
    const std::vector<std::string> own = {"Short", "@s(0.05)Other@/s", "Third", "Last"};
    const auto wide = [](size_t letters) { return std::string(letters, 'n'); };
    const auto told = [&](const std::map<size_t, std::string>& texts) {
        Game game("CUSA19620-1.00", Fonts(), {}, {{"FMS/stagename.fms", Table(own)}});
        Corpus corpus;
        for (const auto& [index, text] : texts) corpus.Add(table, own[index], text);
        game.Start(corpus);
        return LinesOf(game.log, "PTBR_TEXT_OVERFLOW");
    };
    WANT(told({{0, wide(12)}}).empty()); // wider than every line of the table itself
    const std::vector<std::string> found = told({{0, wide(200)}, {1, "@s(0.05)" + wide(200) + "@/s"}, {2, wide(210)}, {3, wide(12) + "\n" + wide(12)}});
    WANT(found.size() == 2 && FieldOf(found[0], "id") == IdOf(table, own[0]) && FieldOf(found[1], "id") == IdOf(table, own[2]) && FieldOf(found[0], "known") == "610");
    WANT(std::stoi(FieldOf(found[1], "width")) > std::stoi(FieldOf(found[0], "width")) && std::stoi(FieldOf(found[0], "width")) > 610);
    return {};
}
// Japan's own texts are shorter and in other tables: a translation is held against the official western texts of the place.
inline std::string RegionsAreMeasuredByTheirPlace() {
    const std::string clouds = "fms/cloudfixname.fms", battle = "battlescript/bt_made.fms";
    const auto start = [&](const std::string& cloud, const std::string& order) {
        Corpus corpus;
        corpus.Add(clouds, "Rain", cloud);
        corpus.Add(kStory, "Fire!", order);
        corpus.sources["japanese"][clouds][IdOf(clouds, "雨")] = IdOf(clouds, "Rain");
        corpus.sources["japanese"][battle][IdOf(battle, "撃て")] = IdOf(kStory, "Fire!");
        Game game("CUSA10602-1.00", Fonts(), {}, {{"FMS/cloudfixname.fms", Table({"雨"})}, {"BattleScript/bt_made.fms", Table({"撃て"})}});
        game.Start(corpus);
        if (game.Texts(clouds) != std::vector<std::string>{cloud} || game.Texts(battle) != std::vector<std::string>{order}) throw std::runtime_error("the made-up texts are not in use");
        return game.log;
    };
    const std::string fits = start("aa\nbb", std::string(29, 'n')), large = start("a\nb\nc\nd", std::string(600, 'n'));
    WANT(LinesOf(fits, "PTBR_TEXT_CLIPPED").empty() && LinesOf(fits, "PTBR_TEXT_OVERFLOW").empty());
    const std::vector<std::string> lines = LinesOf(large, "PTBR_TEXT_CLIPPED"), wide = LinesOf(large, "PTBR_TEXT_OVERFLOW");
    WANT(lines.size() == 1 && FieldOf(lines[0], "table") == clouds && wide.size() == 1 && FieldOf(wide[0], "table") == battle && std::stoi(FieldOf(wide[0], "known")) > 1000);
    return {};
}

} // namespace ptbr
