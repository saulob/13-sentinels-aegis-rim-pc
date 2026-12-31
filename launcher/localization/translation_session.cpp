#include "localization/translation_session.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "localization/text_corpus.h"
#include "localization/ui_text.h"
#include "settings.h"
#include "tsr_ptbr.h"
#include "utf8.h"

namespace tsr::localization {
namespace {

#ifdef _WIN32
constexpr char kPlatform[] = "Windows";
#else
constexpr char kPlatform[] = "Linux";
#endif

std::unique_ptr<TranslationLog>& session = *new std::unique_ptr<TranslationLog>; // the game's threads read while the process exits

std::string_view Requested() {
    const char* value = std::getenv(kLogVariable);
    return value ? value : "";
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

// Where the game's code reads tables from in the language it runs in; the other languages of an archive have folders of their own.
constexpr std::string_view kTableFolders[] = {"fms", "battlescript", "battlestagedata", "dramascript", "mobscript", "roundscript"};

bool IsTableInUse(std::string_view path) {
    const std::string_view folder = path.substr(0, path.find('/'));
    return path.ends_with(".fms") && std::find(std::begin(kTableFolders), std::end(kTableFolders), folder) != std::end(kTableFolders);
}

// The records as they stand one after the other, also of a table with a longer end than the text tables have.
std::vector<std::string> RecordsOf(const std::vector<uint8_t>& table, uint32_t count) {
    std::vector<std::string> records;
    size_t at = 0x20 + size_t(count) * 8;
    while (records.size() < count && at < table.size()) {
        const auto end = std::find(table.begin() + std::ptrdiff_t(at), table.end(), uint8_t(0));
        records.emplace_back(table.begin() + std::ptrdiff_t(at), end);
        at = size_t(end - table.begin()) + 1;
    }
    return records;
}

void Describe(RequestedTable& table, const TranslationInUse& translation) {
    const auto told = translation.tables.find(table.path);
    if (translation.used && told != translation.tables.end() && told->second.classes.size() == table.records) {
        table.classes = told->second.classes;
        table.ids = told->second.ids;
        table.batches = told->second.batches;
        return;
    }
    if (std::any_of(table.shown.begin(), table.shown.end(), [](const std::string& text) { return !text.empty(); })) table.ids = RecordIds(table.path, table.shown);
    for (const std::string& text : table.shown) {
        table.classes.push_back(text.empty() ? TextClass::kEmpty : translation.wanted && !translation.used ? TextClass::kFallback : TextClass::kUntranslated);
    }
}

// Every text table as the game will read it: the translation's, a mod's or its own.
std::vector<RequestedTable> TablesInUse(const mods::LanguageArchives& game, const mods::ModOverlay& overlay, const TranslationInUse& translation) {
    std::map<std::string, const std::vector<uint8_t>*> laid; // null: a file of a mod
    for (const mods::ArchiveReplacement& archive : overlay.archives) {
        for (const mods::OverlayPiece& piece : archive.pieces) {
            if (!piece.path.empty()) laid[Lower(piece.path)] = piece.data;
        }
    }
    std::vector<RequestedTable> tables;
    std::set<std::string> met;
    for (const mods::LanguageArchive& archive : game.archives()) {
        for (const CpkEntry& entry : archive.original.entries()) {
            const std::string path = Lower(entry.path);
            if (!IsTableInUse(path) || !met.insert(path).second) continue;
            const auto own = laid.find(path);
            const mods::LanguageArchives::Entry last = game.Find(path);
            RequestedTable table;
            table.path = path;
            if (own != laid.end() && !own->second) continue; // its requests are counted as unknown
            const std::vector<uint8_t> original = last.archive->original.Read(*last.entry);
            const std::vector<uint8_t>& used = own != laid.end() ? *own->second : original;
            if (!ReadTableHead(used, table)) continue;
            table.shown = RecordsOf(used, table.records);
            table.originals = RecordsOf(original, table.records);
            Describe(table, translation);
            tables.push_back(std::move(table));
        }
    }
    return tables;
}

void Observe(const char* guest, uint64_t offset, uint64_t size) { session->OnRead(guest, offset, size); }

} // namespace

bool LogRequested() { return !Requested().empty() && Requested() != "0"; }

TranslationLog& StartSessionLog(const GameBuild& build, std::string_view renderer, std::string_view requested, std::string_view slot) {
    session = std::make_unique<TranslationLog>([](const std::string& line) { std::printf("%s\n", line.c_str()); }, Requested() == "detail");
    session->Start({BuildKey(build), kPlatform, std::string(renderer), std::string(requested), std::string(slot), std::string(slot)});
    return *session;
}

TranslationLog* SessionLog() { return session.get(); }
void EndSessionLog() { session.reset(); }

void WatchGameFiles(TranslationLog& log, const mods::LanguageArchives& game, const mods::ModOverlay& overlay, const TranslationInUse& translation) {
    std::vector<WatchedFile> files;
    for (const mods::LanguageArchive& archive : game.archives()) {
        std::set<std::string> replaced;
        for (const mods::ArchiveReplacement& replacement : overlay.archives) {
            if (replacement.archive != archive.name) continue;
            for (const mods::OverlayPiece& piece : replacement.pieces) {
                if (piece.path.empty()) continue;
                const std::string path = Lower(piece.path);
                const auto own = translation.files.find(path);
                replaced.insert(path);
                files.push_back({archive.name, path, piece.offset, piece.size, own == translation.files.end() ? 0 : own->second, own != translation.files.end()});
            }
        }
        for (const CpkEntry& entry : archive.installed.entries()) {
            const std::string path = Lower(entry.path);
            const bool wanted = path.ends_with(".rsc") || path.ends_with(".fms") || (log.detail() && path.ends_with(".ftx"));
            if (wanted && !replaced.contains(path)) files.push_back({archive.name, path, entry.offset, entry.size, 0, false});
        }
    }
    log.Watch(std::move(files));
    log.WatchTexts(TablesInUse(game, overlay, translation), translation.wanted);
}

} // namespace tsr::localization

extern "C" void tsr_ui_language_start(const char* settings_file) {
    using namespace tsr;
    const std::string language = LauncherSettings(PathFromUtf8(settings_file ? settings_file : "")).Get(kTextLanguageKey);
    localization::SetActiveLanguage(language == localization::kPortugueseBrazilKey && localization::PortugueseBrazilOffered() ? language : std::string());
}

extern "C" void tsr_ptbr_watch(void (*set_observer)(TsrReadObserver observe)) {
    using namespace tsr::localization;
    if (session && session->watching()) set_observer(&Observe);
}

extern "C" const TextWatchList* tsr_ptbr_texts(void) {
    using namespace tsr::localization;
    return session && session->requests() ? session->requests()->list() : nullptr;
}

extern "C" void tsr_ptbr_texts_watched(int watched) {
    if (tsr::localization::session) tsr::localization::session->TextsAreWatched(watched != 0);
}

extern "C" void tsr_ptbr_report(void) {
    if (tsr::localization::session) tsr::localization::session->Summarize();
}
