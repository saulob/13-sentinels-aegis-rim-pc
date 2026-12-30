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

// Every text table as the game will read it: the translation's, a mod's or its own.
std::vector<RequestedTable> TablesInUse(const mods::LanguageArchives& game, const mods::ModOverlay& overlay, const std::map<std::string, TranslatedFile>& translated) {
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
            if (!path.ends_with(".fms") || !(path.starts_with("fms/") || path.starts_with("battlescript/")) || !met.insert(path).second) continue;
            const auto own = laid.find(path);
            const mods::LanguageArchives::Entry last = game.Find(path);
            RequestedTable table;
            table.path = path;
            if (own != laid.end() && !own->second) continue; // its requests are counted as unknown
            if (!ReadTableHead(own != laid.end() ? *own->second : last.archive->original.Read(*last.entry), table)) continue;
            if (const auto done = translated.find(path); done != translated.end()) table.translated = done->second.translated;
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

void WatchGameFiles(TranslationLog& log, const mods::LanguageArchives& game, const mods::ModOverlay& overlay, const std::map<std::string, TranslatedFile>& translated) {
    std::vector<WatchedFile> files;
    for (const mods::LanguageArchive& archive : game.archives()) {
        std::set<std::string> replaced;
        for (const mods::ArchiveReplacement& replacement : overlay.archives) {
            if (replacement.archive != archive.name) continue;
            for (const mods::OverlayPiece& piece : replacement.pieces) {
                if (piece.path.empty()) continue;
                const std::string path = Lower(piece.path);
                const auto own = translated.find(path);
                replaced.insert(path);
                files.push_back({archive.name, path, piece.offset, piece.size, own == translated.end() ? 0 : own->second.records, own != translated.end()});
            }
        }
        for (const CpkEntry& entry : archive.installed.entries()) {
            const std::string path = Lower(entry.path);
            const bool wanted = path.ends_with(".rsc") || path.ends_with(".fms") || (log.detail() && path.ends_with(".ftx"));
            if (wanted && !replaced.contains(path)) files.push_back({archive.name, path, entry.offset, entry.size, 0, false});
        }
    }
    log.Watch(std::move(files));
    log.WatchTexts(TablesInUse(game, overlay, translated));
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
