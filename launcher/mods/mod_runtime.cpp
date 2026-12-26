#include "mods/mod_runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <optional>

#include "game_files.h"
#include "language_support.h"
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
    while (!enabled.empty()) {
        // A translation decides the language the game runs in, and with it the archives the other mods are laid over.
        const InstalledMod* translation = PlanMods(session->installed, enabled, build).translation;
        const TextLanguage* replaced = translation ? LanguageNamed(build, translation->manifest.replaces_language) : nullptr;
        session->language = replaced ? replaced : setting;
        std::string error;
        const bool readable = session->game.Open(app0, build, *session->language, &error);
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
    return session;
}

namespace {

int StartMods(const TsrModsStart& start) {
    const fs::path settings_file = PathFromUtf8(start.settings_file);
    const fs::path mods = settings_file.parent_path() / kModsFolder;
    const LauncherSettings settings(settings_file);
    const std::vector<std::string> enabled = ParseModList(settings.Get(kEnabledModsKey));
    if (enabled.empty()) {
        if (const size_t installed = ListMods(mods).size()) std::printf("Mods: %zu installed, none enabled\n", installed);
        return -1;
    }
    const GameBuild* build = BuildOfImageDir(start.image_dir);
    if (!build) {
        std::puts("Mods: not used, the game build is not a supported one");
        return -1;
    }
    const std::string text_language = settings.Get(kTextLanguageKey);
    SessionOptions options;
    options.enabled = enabled;
    options.text_language = text_language;
    options.image = {start.image, size_t(start.image_size)};
    const std::unique_ptr<ModSession> session = OpenModSession(mods, PathFromUtf8(start.app0), *build, options);
    std::printf("Mods: %zu installed, %zu enabled, %zu in use, %zu checked again\n", session->installed.size(), enabled.size(),
                session->plan.applied.size(), session->read_again);
    for (const SkippedMod& skipped : session->plan.skipped) std::printf("Mods: not used: %s: %s\n", skipped.id.c_str(), skipped.reason.c_str());
    if (session->plan.applied.empty()) return -1;

    static ModOverlay overlay; // the registered patches point into it
    overlay = {};
    std::string error;
    bool ready = ComposeOverlay(session->plan.applied, *build, session->game, overlay, &error);
    for (const ArchiveReplacement& archive : overlay.archives) {
        if (!ready) break;
        std::vector<std::string> files;
        for (const OverlayPiece& piece : archive.pieces) files.push_back(piece.data ? std::string() : Utf8(piece.file));
        std::vector<RuntimeFilePatch> patches;
        for (size_t i = 0; i < archive.pieces.size(); ++i) {
            const OverlayPiece& piece = archive.pieces[i];
            patches.push_back({piece.offset, piece.size, piece.data ? piece.data->data() : nullptr, piece.data ? nullptr : files[i].c_str(), 0});
        }
        ready = start.overlay(("/app0/" + archive.archive).c_str(), archive.length, patches.data(), patches.size()) == 0;
        if (!ready) error = "the files for " + archive.archive + " cannot be opened";
    }
    if (!ready) {
        start.clear_overlays();
        std::printf("Mods: none in use, the game runs with its own files: %s\n", error.c_str());
        return -1;
    }
    for (const GlyphRecord& glyph : overlay.glyphs) {
        std::memcpy(start.image + *GlyphPageAddress(*build, glyph.font, session->language->key) + size_t(glyph.code) * kGlyphRecordSize, glyph.data.data(), kGlyphRecordSize);
    }
    for (const InstalledMod* mod : session->plan.applied) {
        std::printf("Mods: in use: %s %s, %zu files, %zu letter records%s\n", mod->id.c_str(), mod->manifest.version.c_str(),
                    mod->manifest.ResourcesFor(*build).size(), mod->manifest.glyphs.size(),
                    mod->manifest.type == ModType::kTranslation ? (", shown in place of " + std::string(session->language->name)).c_str() : "");
    }
    if (overlay.painted) std::printf("Mods: Xbox icons painted on %zu textures\n", overlay.painted);
    for (const std::string& note : overlay.notes) std::printf("Mods: %s\n", note.c_str());
    return session->plan.translation ? session->language->ps4_id : -1;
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
