#include "mods/mod_runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <map>
#include <optional>

#include "game_files.h"
#include "language_support.h"
#include "localization/game_translation.h"
#include "localization/translation_session.h"
#include "localization/ui_text.h"
#include "mods/mod_import.h"
#include "settings.h"
#include "tsr_mods.h"
#include "utf8.h"

namespace tsr::mods {
namespace {

namespace fs = std::filesystem;

std::string GlyphProblem(const InstalledMod& mod, const GameBuild& build, std::string_view language, const SessionOptions& options) {
    constexpr char kOther[] = "the installed game's letter tables are not the ones it changes";
    const std::span<const uint8_t> image = options.image;
    if (image.empty()) return mod.manifest.glyphs.empty() || !ReadGlyphPages(options.image_dir, build, language).empty() ? "" : kOther;
    std::optional<uint8_t> checked;
    for (const GlyphRecord& glyph : mod.manifest.glyphs) {
        if (checked == glyph.font) continue;
        checked = glyph.font;
        const std::optional<uint64_t> address = GlyphPageAddress(build, glyph.font, language);
        if (!address || *address > image.size() || image.size() - *address < kGlyphPageSize ||
            !IsOriginalGlyphPage(image.subspan(size_t(*address), kGlyphPageSize), build, glyph.font, language)) {
            return kOther;
        }
    }
    return {};
}

// Why the mod cannot be used with the installed game in the session's language.
std::string UseProblem(const InstalledMod& mod, const fs::path& mods, const GameBuild& build, const SessionOptions& options, ModSession& session) {
    const std::string& replaces = mod.manifest.replaces_language;
    if (!replaces.empty() && replaces != session.language->key) {
        const TextLanguage* language = LanguageNamed(build, replaces);
        return "it changes the game's " + (language ? std::string(language->name) : replaces) + " texts and the game is in " + std::string(session.language->name);
    }
    ModCache cache(mods, mod);
    if (!cache.files_verified()) {
        ++session.read_again;
        const ModFilesCheck files = CheckModFiles(mod, options.progress);
        session.cancelled = session.cancelled || files.cancelled;
        if (!files.problem.empty()) return files.problem;
        cache.SetFilesVerified();
    }
    if (std::string problem = FitProblem(mod, build, session.game); !problem.empty()) return problem;
    const std::string key = BuildKey(build), fingerprint = session.game.Fingerprint();
    if (!cache.game_verified(key, fingerprint)) {
        if (std::string problem = SourceProblem(mod, build, session.game, options.progress); !problem.empty()) {
            session.cancelled = session.cancelled || problem == "cancelled";
            return problem;
        }
        if (!fingerprint.empty()) cache.SetGameVerified(key, fingerprint);
    }
    return GlyphProblem(mod, build, session.language->key, options);
}

} // namespace

std::unique_ptr<ModSession> OpenModSession(const fs::path& mods, const fs::path& app0, const GameBuild& build, const SessionOptions& options) {
    auto session = std::make_unique<ModSession>();
    session->installed = ListMods(mods);
    const TextLanguage& chosen = EffectiveTextLanguage(LanguagesOf(app0, &build), options.text_language);
    session->language = LanguageNamed(build, chosen.key);
    if (!session->language) session->language = &build.text_languages.front();
    const TextLanguage* const setting = session->language;
    std::vector<std::string> enabled(options.enabled.begin(), options.enabled.end());
    std::vector<SkippedMod> dropped;
    const TextLanguage* opened = nullptr;
    while (!enabled.empty()) {
        // A translation decides the language the game runs in, and with it the archives the other mods are laid over.
        const InstalledMod* translation = PlanMods(session->installed, enabled, build).translation;
        const TextLanguage* replaced = translation ? LanguageNamed(build, translation->manifest.replaces_language) : nullptr;
        session->language = replaced ? replaced : setting;
        std::string error;
        const bool readable = session->game.Open(app0, build, *session->language, &error);
        opened = readable ? session->language : nullptr;
        session->plan = PlanMods(session->installed, enabled, build, [&](const InstalledMod& mod) {
            return readable ? UseProblem(mod, mods, build, options, *session) : "the installed game: " + error;
        });
        if (!translation || session->plan.translation == translation || session->cancelled) break;
        const auto lost = std::find_if(session->plan.skipped.begin(), session->plan.skipped.end(), [&](const SkippedMod& s) { return s.id == translation->id; });
        if (lost != session->plan.skipped.end()) dropped.push_back(*lost);
        std::erase(enabled, translation->id);
        session->plan = {};
        session->language = setting;
    }
    session->plan.skipped.insert(session->plan.skipped.end(), dropped.begin(), dropped.end());
    if (options.always_open && opened != session->language) session->game.Open(app0, build, *session->language, nullptr);
    return session;
}

namespace {

int ReadGenerated(void* file, uint64_t offset, void* out, uint64_t size) { return static_cast<const GeneratedFile*>(file)->Read(offset, out, size); }

// Registers the archives with these mods and files in place; false with nothing registered and `error` set.
bool LayOver(const TsrModsStart& start, const ModSession& session, const GameBuild& build, MadeFiles made, ModOverlay& overlay, std::string& error) {
    overlay = {};
    bool ready = ComposeOverlay(session.plan.applied, build, session.game, overlay, &error, std::move(made));
    for (const ArchiveReplacement& archive : overlay.archives) {
        if (!ready) break;
        std::vector<std::string> files;
        for (const OverlayPiece& piece : archive.pieces) files.push_back(piece.data || piece.generated ? std::string() : Utf8(piece.file));
        std::vector<RuntimeFilePatch> patches;
        for (size_t i = 0; i < archive.pieces.size(); ++i) {
            const OverlayPiece& piece = archive.pieces[i];
            patches.push_back({piece.offset, piece.size, piece.data ? piece.data->data() : nullptr, files[i].empty() ? nullptr : files[i].c_str(), 0,
                               piece.generated ? &ReadGenerated : nullptr, const_cast<GeneratedFile*>(piece.generated)});
        }
        ready = start.overlay(("/app0/" + archive.archive).c_str(), archive.length, patches.data(), patches.size()) == 0;
        if (!ready) error = "the files for " + archive.archive + " cannot be opened";
    }
    if (ready) return true;
    start.clear_overlays();
    overlay = {};
    return false;
}

void WriteGlyphs(const TsrModsStart& start, const GameBuild& build, std::string_view language, std::span<const GlyphRecord> glyphs) {
    for (const GlyphRecord& glyph : glyphs) {
        std::memcpy(start.image + *GlyphPageAddress(build, glyph.font, language) + size_t(glyph.code) * kGlyphRecordSize, glyph.data.data(), kGlyphRecordSize);
    }
}

// The Portuguese (Brazil) files for this run, empty when the game's own texts stay.
localization::PreparedTranslation Translate(const TsrModsStart& start, const ModSession& session, const GameBuild& build, bool offered) {
    using localization::PtbrEvent;
    localization::TranslationLog& log = *localization::SessionLog();
    localization::PreparedTranslation none;
    if (!offered) {
        log.Add(PtbrEvent::kDisabled, "", {{"reason", "the translation is not chosen or not part of this version"}});
    } else if (session.plan.translation) {
        ++log.counts().conflicts;
        log.Add(PtbrEvent::kModConflict, "", {{"mod", session.plan.translation->id}, {"reason", "a translation mod is on"}, {"action", "the mod's texts are used"}});
    } else if (session.game.archives().empty()) {
        ++log.counts().fallbacks;
        log.Add(PtbrEvent::kFallback, "", {{"reason", "the game's archives cannot be read"}});
    } else {
        struct Release {
            ~Release() { localization::ReleaseTextCorpus(); }
        } release;
        try {
            return localization::PrepareTranslation({localization::ActiveTextCorpus(), localization::ActiveVisualFiles(), build, *session.language, session.game,
                                                     session.plan.applied, {start.image, size_t(start.image_size)}}, log);
        } catch (const std::exception& e) {
            ++log.counts().fallbacks;
            log.Add(PtbrEvent::kFallback, "", {{"reason", e.what()}, {"action", "the game's own texts are used"}});
        }
    }
    none.refused = "off";
    return none;
}

// Only for the log: a file that cannot be read here changes nothing in the game.
void WatchReads(const ModSession& session, const ModOverlay& overlay, const localization::TranslationInUse& translation) {
    localization::TranslationLog* const log = localization::SessionLog();
    if (!log) return;
    try {
        localization::WatchGameFiles(*log, session.game, overlay, translation);
    } catch (const std::exception& e) {
        std::printf("mods: the game's reads are not told in the log: %s\n", e.what());
    }
}

int StartMods(const TsrModsStart& start) {
    const fs::path settings_file = PathFromUtf8(start.settings_file);
    const fs::path mods = settings_file.parent_path() / kModsFolder;
    const LauncherSettings settings(settings_file);
    const std::vector<std::string> enabled = ParseModList(settings.Get(kEnabledModsKey));
    const std::string text_language = settings.Get(kTextLanguageKey);
    const bool chosen = text_language == localization::kPortugueseBrazilKey; // without it nothing of the translation runs, its log neither
    const bool offered = chosen && localization::PortugueseBrazilOffered();
    const bool logs = offered || (chosen && localization::LogRequested());
    localization::EndSessionLog();
    if (enabled.empty() && !logs) {
        if (chosen) std::puts("PTBR_DISABLED reason=\"not part of this version\"");
        if (const size_t installed = ListMods(mods).size()) std::printf("Mods: %zu installed, none enabled\n", installed);
        return -1;
    }
    const GameBuild* build = BuildOfImageDir(start.image_dir);
    if (!build) {
        std::puts("Mods: not used, the game build is not a supported one");
        return -1;
    }
    SessionOptions options;
    options.enabled = enabled;
    const std::string game_language = GameLanguagePreference(settings);
    options.text_language = game_language;
    options.image = {start.image, size_t(start.image_size)};
    options.always_open = logs;
    const std::unique_ptr<ModSession> session = OpenModSession(mods, PathFromUtf8(start.app0), *build, options);
    std::printf("Mods: %zu installed, %zu enabled, %zu in use, %zu checked again\n", session->installed.size(), enabled.size(),
                session->plan.applied.size(), session->read_again);
    for (const SkippedMod& skipped : session->plan.skipped) std::printf("Mods: not used: %s: %s\n", skipped.id.c_str(), skipped.reason.c_str());

    static ModOverlay& overlay = *new ModOverlay; // the registered patches point into it, also while the process exits
    overlay = {};
    std::string error;
    localization::TranslationInUse translation;
    std::vector<localization::PreparedLetter> letters;
    bool ready = false;
    if (logs) {
        const std::string slot(session->language->key);
        localization::TranslationLog& log = localization::StartSessionLog(*build, settings.Get(kRendererKey), text_language, slot);
        if (session->plan.translation) log.SetEffectiveLanguage("mod:" + session->plan.translation->id);
        translation.wanted = offered && !session->plan.translation;
        localization::PreparedTranslation prepared = Translate(start, *session, *build, offered);
        if (prepared.usable()) {
            MadeFiles made{{}, std::move(prepared.left_out)};
            for (localization::PreparedFile& file : prepared.files) {
                translation.files[file.path] = file.records;
                made.entries.push_back({file.path, std::move(file.data), std::move(file.generated)});
            }
            ready = LayOver(start, *session, *build, std::move(made), overlay, error);
            if (ready) {
                log.SetEffectiveLanguage(text_language);
                letters = std::move(prepared.letters);
                translation.tables = std::move(prepared.tables);
                translation.used = true;
                log.Add(localization::PtbrEvent::kOverlayReady, "", {{"files", std::to_string(translation.files.size())}, {"letters", std::to_string(letters.size())}});
            } else {
                translation.files.clear();
                log.counts().prepared_records = log.counts().visual_replacements = log.counts().memory_bytes = 0;
                ++log.counts().fallbacks;
                log.Add(localization::PtbrEvent::kOverlayFailed, "", {{"reason", error}, {"action", "the game's own texts are used"}});
            }
        }
    }
    if (!ready && !session->plan.applied.empty() && !LayOver(start, *session, *build, {}, overlay, error)) {
        std::printf("Mods: none in use, the game runs with its own files: %s\n", error.c_str());
        WatchReads(*session, overlay, translation);
        return -1;
    }
    WriteGlyphs(start, *build, session->language->key, overlay.glyphs);
    for (const localization::PreparedLetter& letter : letters) std::memcpy(start.image + letter.address, letter.record.data(), letter.record.size());
    WatchReads(*session, overlay, translation);
    for (const InstalledMod* mod : session->plan.applied) {
        std::printf("Mods: in use: %s %s, %zu files, %zu letter records%s\n", mod->id.c_str(), mod->manifest.version.c_str(),
                    mod->manifest.ResourcesFor(*build).size(), mod->manifest.glyphs.size(),
                    mod->manifest.type == ModType::kTranslation ? (", shown in place of " + std::string(session->language->name)).c_str() : "");
    }
    if (overlay.painted) std::printf("Mods: Xbox icons painted on %zu textures\n", overlay.painted);
    for (const std::string& note : overlay.notes) std::printf("Mods: %s\n", note.c_str());
    return session->plan.translation || !translation.files.empty() ? session->language->ps4_id : -1;
}

} // namespace
} // namespace tsr::mods

extern "C" int tsr_mods_start(const TsrModsStart* start) {
    if (!start || !start->settings_file || !start->app0 || !start->image_dir || !start->image) return -1;
    try {
        return tsr::mods::StartMods(*start);
    } catch (const std::exception& e) {
        start->clear_overlays();
        std::printf("Mods: none in use, the game runs with its own files: %s\n", e.what());
        return -1;
    }
}
