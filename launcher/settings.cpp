#include "settings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <system_error>
#include <utility>
#include <vector>

#include "cheats.h"
#include "tsr_aspect.h"
#include "tsr_keys.h"
#include "tsr_launcher.h"
#include "tsr_resolution.h"
#include "game_files.h"
#include "game_process.h"
#include "install_fs.h"
#include "install_lock.h"
#include "utf8.h"
#include "language_support.h"
#include "localization/ui_text.h"
#include "mods/mod_manifest.h"
#include "options.h"

namespace tsr {
namespace {

constexpr ManagedSetting kBaseSettings[] = {
    {kShowLauncherKey, "1"},
    {kDisplayModeKey, "windowed"},
    {kWindowWidthKey, "1920"},
    {kWindowHeightKey, "1080"},
    {kMonitorKey, "1"},
    {kVSyncKey, "1"},
    {kPresentationKey, kDefaultPresentation},
    {kUpscaleKey, "0"},
    {kSharpenKey, "1"},
    {kSharpenStrengthKey, "75"},
    {kRenderResolutionKey, kNativeResolution},
    {kDisplayAspectKey, kOriginalAspect},
    {kTrueUltrawideKey, "0"},
    {kTrueAspectRatioKey, "0"},
    {kGraphicsCardKey, ""},
    {kRendererKey, kDefaultRenderer},
    {kAntiAliasingKey, "0"},
    {kAnisotropyKey, "0"},
    {kTextLanguageKey, "english"},
    {kReplacedLanguageKey, ""},
    {kSkipIntroKey, "0"},
    {kJapaneseMenuButtonsKey, "0"},
    {kControllerIconsKey, "playstation"},
    {kEnabledModsKey, ""},
    {kShowFpsTitleKey, "0"},
    {kShowResolutionTitleKey, "0"},
    {kShowFrameCounterKey, "0"},
    {kDetailedLoggingKey, "1"},
    {kAllowOverlayProgramsKey, "0"},
    {kLauncherXKey, ""},
    {kLauncherYKey, ""},
    {kLauncherWidthKey, ""},
    {kLauncherHeightKey, ""},
    {kLauncherMaximizedKey, "0"},
    {kLauncherFullscreenKey, "0"},
};

constexpr std::string_view kPlacementKeys[] = {kLauncherXKey,         kLauncherYKey,         kLauncherWidthKey,
                                                kLauncherHeightKey,    kLauncherMaximizedKey, kLauncherFullscreenKey};

const CheatInfo* CheatOfKey(std::string_view key) {
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const CheatInfo* cheat = cheat_info(static_cast<CheatId>(id));
        if (cheat->key && key == cheat->key) {
            return cheat;
        }
    }
    return nullptr;
}

constexpr char kFileHeader[] =
    "# 13 Sentinels: Aegis Rim user settings (written by the launcher; F11 saves the display mode).\n"
    "# Remove a line to use the default.\n";

} // namespace

std::span<const ManagedSetting> ManagedSettings() {
    static const std::vector<ManagedSetting> settings = [] {
        static std::deque<std::string> default_names;
        std::vector<ManagedSetting> all(std::begin(kBaseSettings), std::end(kBaseSettings));
        for (const TsrKeyInfo& action : tsr_key_actions) {
            char name[32];
            default_names.emplace_back(tsr_key_name(action.default_scancode, name, sizeof(name)));
            all.push_back({action.ini_key, default_names.back()});
        }
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            if (const char* key = cheat_info(static_cast<CheatId>(id))->key) {
                all.push_back({key, "0"});
            }
        }
        return all;
    }();
    return settings;
}

bool IsValidSetting(std::string_view key, std::string_view value) {
    const auto one_of = [&](std::initializer_list<std::string_view> values) {
        return std::find(values.begin(), values.end(), value) != values.end();
    };
    if (std::any_of(std::begin(tsr_key_actions), std::end(tsr_key_actions),
                    [&](const TsrKeyInfo& action) { return key == action.ini_key; })) {
        return tsr_key_from_name(std::string(value).c_str()) != 0;
    }
    if (const CheatInfo* cheat = CheatOfKey(key)) {
        return value == std::to_string(cheat_parse(cheat->id, std::string(value).c_str()));
    }
    if (key == kDisplayModeKey) {
        return one_of({"windowed", "borderless"});
    }
    if (key == kAnisotropyKey) {
        return one_of({"0", "2", "4", "8", "16"});
    }
    if (key == kTextLanguageKey) {
        const std::span<const GameBuild> builds = SupportedBuilds();
        return value == localization::kPortugueseBrazilKey || std::any_of(builds.begin(), builds.end(), [&](const GameBuild& build) {
            return std::any_of(build.text_languages.begin(), build.text_languages.end(),
                               [&](const TextLanguage& language) { return value == language.key; });
        });
    }
    if (key == kReplacedLanguageKey) {
        return value.empty() || std::ranges::find(kReplaceableLanguages, value) != std::end(kReplaceableLanguages);
    }
    if (key == kSkipIntroKey || key == kJapaneseMenuButtonsKey || key == kTrueUltrawideKey || key == kTrueAspectRatioKey) {
        return one_of({"0", "1"});
    }
    if (key == kControllerIconsKey) {
        return one_of({"playstation", "xbox"});
    }
    if (key == kEnabledModsKey) {
        return mods::IsModList(value);
    }
    if (key == kPresentationKey) {
        return std::any_of(std::begin(kPresentationChoices), std::end(kPresentationChoices),
                           [&](const PresentationChoice& choice) { return value == choice.key; });
    }
    if (key == kRendererKey) {
        return std::any_of(std::begin(kRendererChoices), std::end(kRendererChoices),
                           [&](const RendererChoice& choice) { return value == choice.key; });
    }
    if (key == kRenderResolutionKey) {
        return std::any_of(std::begin(tsr_resolutions), std::end(tsr_resolutions),
                           [&](const TsrResolution& resolution) { return value == resolution.key; });
    }
    if (key == kDisplayAspectKey) {
        return std::any_of(std::begin(tsr_aspects), std::end(tsr_aspects),
                           [&](const TsrAspect& aspect) { return value == aspect.key; });
    }
    return true;
}

bool IsLauncherPlacementSetting(std::string_view key) {
    for (const std::string_view placement_key : kPlacementKeys) {
        if (placement_key == key) {
            return true;
        }
    }
    return false;
}

LauncherSettings::LauncherSettings(std::filesystem::path file) : file_(std::move(file)) {
    true_value = "1";
    false_value = "0";
    const trg::TextFileSettings stored(Utf8(file_));
    for (const ManagedSetting& setting : ManagedSettings()) {
        if (stored.Has(setting.key)) {
            saved_[std::string(setting.key)] = stored.Get(setting.key);
        }
    }
    pending_ = saved_;
    LeaveAutomaticAspect();
}

// Automatic (Match Display) was removed: such a file gets the original picture, in a window of that shape.
void LauncherSettings::LeaveAutomaticAspect() {
    const auto aspect = pending_.find(kDisplayAspectKey);
    if (aspect == pending_.end() || aspect->second != "auto") {
        return;
    }
    aspect->second = kOriginalAspect;
    const WindowSize current = SavedWindowSize(*this);
    const WindowSize window = WindowSizeFor(TSR_ASPECT_ORIGINAL, nullptr, current);
    if (window != current) {
        SetInt(kWindowWidthKey, window.width);
        SetInt(kWindowHeightKey, window.height);
    }
}

std::string LauncherSettings::Get(std::string_view key, std::string_view def) const {
    const auto it = pending_.find(key);
    if (it == pending_.end() || it->second.empty() || !IsValidSetting(key, it->second)) {
        return std::string(def);
    }
    return it->second;
}

void LauncherSettings::Set(std::string_view key, std::string value) {
    pending_[std::string(key)] = std::move(value);
}

bool LauncherSettings::Save() {
    Values changes;
    for (const auto& [key, value] : pending_) {
        const auto saved = saved_.find(key);
        if (saved == saved_.end() || saved->second != value) {
            changes.emplace(key, value);
        }
    }
    if (changes.empty()) {
        return true;
    }
    if (!WriteFile(changes)) {
        return false;
    }
    for (const auto& [key, value] : changes) {
        saved_[key] = value;
    }
    return true;
}

static std::filesystem::path LockOf(const std::filesystem::path& file) {
    std::filesystem::path lock = file;
    lock += ".lock";
    return lock;
}

// True too when there is no file yet.
static bool Readable(const std::filesystem::path& file) {
    constexpr uint64_t kMost = 16u << 20;
    std::vector<uint8_t> bytes;
    installfs::FsError error;
    return installfs::KindOf(file) == installfs::EntryKind::kMissing || installfs::ReadWholeFile(file, kMost, bytes, error);
}

bool LauncherSettings::SaveNow(const Values& values) {
    if (!WriteFile(values)) {
        return false;
    }
    for (const auto& [key, value] : values) {
        saved_[key] = value;
        pending_[key] = value;
    }
    return true;
}

void LauncherSettings::ResetToDefaults() {
    for (const ManagedSetting& setting : ManagedSettings()) {
        if (!IsLauncherPlacementSetting(setting.key) && setting.key != kControllerIconsKey && setting.key != kEnabledModsKey) {
            pending_[std::string(setting.key)] = std::string(setting.default_value);
        }
    }
}

bool LauncherSettings::UpdateNow(const std::string& key, const std::function<std::string(const std::string& stored)>& change, Values values) {
    const std::unique_ptr<FileLock> lock = WaitForLock(LockOf(file_));
    if (!lock || !Readable(file_)) {
        return false;
    }
    values[key] = change(trg::TextFileSettings(Utf8(file_)).Get(key));
    if (!WriteLocked(values)) {
        return false;
    }
    for (const auto& [name, value] : values) {
        saved_[name] = value;
        pending_[name] = value;
    }
    return true;
}

bool LauncherSettings::WriteFile(const Values& changes) {
    std::error_code ec;
    std::filesystem::create_directories(file_.parent_path(), ec);
    const std::unique_ptr<FileLock> lock = WaitForLock(LockOf(file_));
    return lock && WriteLocked(changes);
}

bool LauncherSettings::WriteLocked(const Values& changes) {
    if (!Readable(file_)) {
        return false; // writing would lose every setting in it
    }
    std::error_code ec;
    if (!std::filesystem::exists(file_, ec)) {
        std::ofstream(file_) << kFileHeader;
    }
    trg::TextFileSettings file(Utf8(file_));
    for (const auto& [key, value] : changes) {
        file.Set(key, value);
    }
    return file.Save();
}

std::string GameLanguagePreference(const LauncherSettings& settings) {
    const std::string preference = settings.Get(kTextLanguageKey), replaced = settings.Get(kReplacedLanguageKey);
    return preference == localization::kPortugueseBrazilKey && !replaced.empty() ? replaced : preference;
}

bool LauncherWanted(bool game_ready, bool show_setting, bool shift_held, bool skip_once) {
    if (!game_ready) {
        return true;
    }
    return !skip_once && (shift_held || show_setting);
}

} // namespace tsr

extern "C" int tsr_render_resolution(const char* settings_file, const char* image_dir) {
    using namespace tsr;
    if (RestrictedToNativeResolution(BuildOfImageDir(image_dir))) {
        return 0;
    }
    const LauncherSettings settings(PathFromUtf8(settings_file ? settings_file : ""));
    return tsr_resolution_index(settings.Get(kRenderResolutionKey, kNativeResolution).c_str());
}

extern "C" void tsr_view_choice(const char* settings_file, TsrViewChoice* choice) {
    using namespace tsr;
    const LauncherSettings settings(PathFromUtf8(settings_file ? settings_file : ""));
    choice->aspect = tsr_aspect_index(settings.Get(kDisplayAspectKey, kOriginalAspect).c_str());
    choice->true_ultrawide = settings.GetBool(kTrueUltrawideKey, false);
    choice->true_aspect_ratio = settings.GetBool(kTrueAspectRatioKey, false);
}

extern "C" int tsr_detailed_logging(const char* settings_file) {
    using namespace tsr;
    if (!settings_file || !*settings_file) {
        return 1;
    }
    const LauncherSettings settings(PathFromUtf8(settings_file));
    return settings.GetBool(kDetailedLoggingKey, true) ? 1 : 0;
}

namespace tsr {
namespace {

const char* OnOff(bool on) { return on ? "on" : "off"; }

std::string Preferred(std::string_view effective, std::string_view preference) {
    return preference.empty() || preference == effective ? "" : " (preferred " + std::string(preference) + ")";
}

std::string TextSummary(const LauncherSettings& settings, const LanguageSupport& support) {
    const std::string preference = settings.Get(kTextLanguageKey);
    const TextLanguage& effective = EffectiveTextLanguage(support, GameLanguagePreference(settings));
    if (preference == localization::kPortugueseBrazilKey) {
        return "Portuguese (Brazil) requested in place of " + std::string(effective.name);
    }
    return std::string(effective.name) + Preferred(effective.key, preference);
}

std::string ViewSummary(const LauncherSettings& settings, const TsrRunSettings* run) {
    const std::string aspect = settings.Get(kDisplayAspectKey, kOriginalAspect);
    std::string text = "Aspect Ratio " + std::string(tsr_aspects[tsr_aspect_index(aspect.c_str())].name) + ", True Ultrawide " +
                       OnOff(settings.GetBool(kTrueUltrawideKey, false)) + ", True Aspect Ratio " +
                       OnOff(settings.GetBool(kTrueAspectRatioKey, false)) + ", presentation " +
                       settings.Get(kPresentationKey, kDefaultPresentation);
    if (run && run->view && run->view->kind != TSR_ASPECT_NONE) {
        text += ", in effect for " + std::to_string(run->view->shape.width) + ":" + std::to_string(run->view->shape.height);
    } else if (run && run->view && aspect != kOriginalAspect) {
        text += std::string(", original 16:9 picture (") + run->view->reason + ")";
    }
    return text;
}

std::string MenuButtonsSummary(const LauncherSettings& settings, const TsrRunSettings* run) {
    const bool requested = settings.GetBool(kJapaneseMenuButtonsKey, false);
    return run && requested && !run->circle_confirms ? "off (requested, unavailable)" : OnOff(requested);
}

std::string CheatsSummary(const LauncherSettings& settings, const TsrRunSettings* run) {
    std::string text;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const CheatInfo& cheat = *cheat_info(static_cast<CheatId>(id));
        const int stored = cheat.key ? cheat_parse(cheat.id, settings.Get(cheat.key).c_str()) : 0;
        if (stored) {
            text += (text.empty() ? "" : ", ") + std::string(cheat.name) + " " + cheat_value_name(cheat.id, stored) +
                    (run && run->cheats && !run->cheats[id] ? " (requested, unavailable)" : "");
        }
    }
    return text.empty() ? "off" : text;
}

std::string VoiceSummary(const LanguageSupport& support) {
    return support.english_voices ? "game settings" : "Japanese";
}

} // namespace

std::string SettingsSummary(const LauncherSettings& settings, const GameBuild* build, const LanguageSupport& support,
                            const TsrRunSettings* run) {
    std::string out;
    const auto line = [&out](const std::string& text) { out += "Settings: " + text + "\n"; };
    const char* build_label = run ? run->game_build : build ? build->label : nullptr;
#ifdef _WIN32
    const char* platform = "Windows x64";
#else
    const char* platform = "Linux x86-64";
#endif
    line(std::string("13 Sentinels: Aegis Rim PC Port v" TSR_PORT_VERSION ", ") + platform + ", game build " +
         (build_label ? build_label : "not a supported build"));

    const std::string mode = settings.Get(kDisplayModeKey, "windowed");
    line(std::string("Window ") + (mode == "borderless" ? "Borderless Fullscreen" : "Windowed") + ", frame counter " +
         OnOff(settings.GetBool(kShowFrameCounterKey, false)) + ", frame rate in title " +
         OnOff(settings.GetBool(kShowFpsTitleKey, false)) + ", render resolution in title " +
         OnOff(settings.GetBool(kShowResolutionTitleKey, false)));
    if (run) {
        line("Render resolution " + std::to_string(run->render_width) + "x" + std::to_string(run->render_height) + " (" +
             run->render_resolution + ")");
    } else {
        line("Render resolution " + settings.Get(kRenderResolutionKey, kNativeResolution));
    }
    line(ViewSummary(settings, run));
    line("Text Language " + TextSummary(settings, support) + ", Voice Language " + VoiceSummary(support) +
         ", overlay programs " +
         (kSeparateGameProcessAvailable ? OnOff(settings.GetBool(kAllowOverlayProgramsKey, false)) : "unsupported"));
    line(std::string("Skip intro ") + OnOff(settings.GetBool(kSkipIntroKey, false)) + ", controller icons " +
         settings.Get(kControllerIconsKey, "playstation") + ", Japanese menu buttons " + MenuButtonsSummary(settings, run));
    line("Cheats " + CheatsSummary(settings, run));
    return out;
}

} // namespace tsr

extern "C" void tsr_log_settings_summary(const char* settings_file, const char* image_dir, const char* app0,
                                         const TsrRunSettings* run) {
    using namespace tsr;
    const LauncherSettings settings(PathFromUtf8(settings_file ? settings_file : ""));
    const GameBuild* build = BuildOfImageDir(image_dir);
    const LanguageSupport support = LanguagesOf(PathFromUtf8(app0 ? app0 : ""), build);
    std::fputs(SettingsSummary(settings, build, support, run).c_str(), stdout);
}

extern "C" int tsr_skip_intro(const char* settings_file) {
    using namespace tsr;
    const LauncherSettings settings(PathFromUtf8(settings_file ? settings_file : ""));
    return settings.GetBool(kSkipIntroKey, false) ? 1 : 0;
}

extern "C" int tsr_japanese_menu_buttons(const char* settings_file) {
    using namespace tsr;
    const LauncherSettings settings(PathFromUtf8(settings_file ? settings_file : ""));
    return settings.GetBool(kJapaneseMenuButtonsKey, false) ? 1 : 0;
}

extern "C" void tsr_cheats(const char* settings_file, int* values) {
    using namespace tsr;
    const LauncherSettings settings(PathFromUtf8(settings_file ? settings_file : ""));
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const CheatInfo& cheat = *cheat_info(static_cast<CheatId>(id));
        values[id] = cheat.key ? cheat_parse(cheat.id, settings.Get(cheat.key).c_str()) : 0;
    }
}

extern "C" int tsr_text_language(const char* settings_file, const char* image_dir, const char* app0) {
    using namespace tsr;
    const GameBuild* build = BuildOfImageDir(image_dir);
    const LauncherSettings settings(PathFromUtf8(settings_file ? settings_file : ""));
    const LanguageSupport support = LanguagesOf(PathFromUtf8(app0 ? app0 : ""), build);
    return EffectiveTextLanguage(support, GameLanguagePreference(settings)).ps4_id;
}
