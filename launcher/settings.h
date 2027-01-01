// The launcher's view of user\tsr.ini, the file the video core reads at start.
// The video core reads it the same way (gpu/shim/tsr_settings.cpp); booleans are written as 1/0.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>

#include "game_profile.h"
#include "language_support.h"
#include "trg/settings.h"

struct TsrRunSettings;

namespace tsr {

inline constexpr char kShowLauncherKey[] = "show_launcher";
inline constexpr char kDisplayModeKey[] = "display_mode";
inline constexpr char kWindowWidthKey[] = "window_width";
inline constexpr char kWindowHeightKey[] = "window_height";
inline constexpr char kMonitorKey[] = "monitor";
inline constexpr char kVSyncKey[] = "vsync";
inline constexpr char kPresentationKey[] = "presentation";
inline constexpr char kUpscaleKey[] = "fsr1";
inline constexpr char kSharpenKey[] = "rcas";
inline constexpr char kSharpenStrengthKey[] = "rcas_strength";
inline constexpr char kRenderResolutionKey[] = "render_resolution";
inline constexpr char kNativeResolution[] = "native";
// The keys of tsr_aspects (tsr_aspect.h). A file's older aspect_ratio line stays unread: it only stretched the picture.
inline constexpr char kDisplayAspectKey[] = "display_aspect";
inline constexpr char kOriginalAspect[] = "16:9";
inline constexpr char kTrueUltrawideKey[] = "true_ultrawide";
inline constexpr char kTrueAspectRatioKey[] = "true_aspect_ratio";
inline constexpr char kGraphicsCardKey[] = "graphics_card";
// Which renderer runs the game (gpu/shim/tsr_renderer.h, the same keys); read when the game starts.
inline constexpr char kRendererKey[] = "renderer";
inline constexpr char kAntiAliasingKey[] = "smaa";
inline constexpr char kAnisotropyKey[] = "anisotropy";
inline constexpr char kTextLanguageKey[] = "text_language";
// The game's own language that Portuguese (Brazil) takes the place of: the one chosen before it. Empty: the version's first.
inline constexpr char kReplacedLanguageKey[] = "replaced_language";
inline constexpr std::string_view kReplaceableLanguages[] = {"english", "japanese", "tchinese", "schinese"};
inline constexpr char kSkipIntroKey[] = "skip_intro";
// The ids of the enabled mods (mods/mod_manifest.h), comma separated; read when the game starts. Reset keeps it.
inline constexpr char kEnabledModsKey[] = "enabled_mods";
// Read when the game starts (src/menu_buttons.h).
inline constexpr char kJapaneseMenuButtonsKey[] = "japanese_menu_buttons";
// The cheats' keys are in their own table (src/cheats.h).
// The installed archives are the truth; this remembers the choice for a reinstall (controller_prompts.h). Reset keeps it.
inline constexpr char kControllerIconsKey[] = "controller_icons";
inline constexpr char kShowFpsTitleKey[] = "show_fps_title";
inline constexpr char kShowResolutionTitleKey[] = "show_resolution_title";
inline constexpr char kShowFrameCounterKey[] = "show_fps";
// Keeps the run log of normal sessions; crash logs are kept whatever it says.
inline constexpr char kDetailedLoggingKey[] = "detailed_logging";
// Windows, on: Play starts the game as a separate process that overlay programs can attach to (game_process.h).
inline constexpr char kAllowOverlayProgramsKey[] = "allow_overlay_programs";
inline constexpr char kLauncherXKey[] = "launcher_x";
inline constexpr char kLauncherYKey[] = "launcher_y";
inline constexpr char kLauncherWidthKey[] = "launcher_width";
inline constexpr char kLauncherHeightKey[] = "launcher_height";
inline constexpr char kLauncherMaximizedKey[] = "launcher_maximized";
inline constexpr char kLauncherFullscreenKey[] = "launcher_fullscreen";

inline constexpr int kDefaultWindowWidth = 1920;
inline constexpr int kDefaultWindowHeight = 1080;

struct PresentationChoice {
    std::string_view key;
    std::string_view name;
};

// How the rendered frame fits the window or display, in launcher order; the first is the default.
inline constexpr PresentationChoice kPresentationChoices[] = {
    {"letterbox", "Letterbox"},
    {"stretch", "Stretch"},
};
inline constexpr char kDefaultPresentation[] = "letterbox";

struct RendererChoice {
    std::string_view key;
    std::string_view name;
};

inline constexpr RendererChoice kRendererChoices[] = {
    {"auto", "Auto"},
    {"vulkan", "Vulkan"},
    {"opengl", "OpenGL"},
#ifdef _WIN32
    {"d3d11", "Direct3D 11"},
#endif
};
inline constexpr char kDefaultRenderer[] = "vulkan";

inline std::string_view RendererName(std::string_view key) {
    for (const RendererChoice& choice : kRendererChoices) {
        if (choice.key == key) {
            return choice.name;
        }
    }
    return "Vulkan";
}

using Values = std::map<std::string, std::string, std::less<>>;

struct ManagedSetting {
    std::string_view key;
    std::string_view default_value;
};

// Every setting the launcher stores, with the value the game uses when the file does not set it.
std::span<const ManagedSetting> ManagedSettings();

// The launcher window's own placement, kept apart from the game's window settings and from Reset.
bool IsLauncherPlacementSetting(std::string_view key);

// False for a value the game would not accept for the key (it uses the default then, and so does the launcher).
bool IsValidSetting(std::string_view key, std::string_view value);

// Pending launcher edits over the saved values. Nothing is written until Save() or SaveNow(); lines of the file
// the launcher does not manage (other keys, comments) are kept as they are.
class LauncherSettings final : public trg::SettingsStore {
public:
    explicit LauncherSettings(std::filesystem::path file);

    std::string Get(std::string_view key, std::string_view def = {}) const override;
    void Set(std::string_view key, std::string value) override;
    bool Has(std::string_view key) const { return pending_.find(key) != pending_.end(); }
    bool Save() override;
    void ResetToDefaults() override;

    // Writes some settings now and leaves the other pending edits pending.
    bool SaveNow(const Values& values);
    // The same for a value made of the one in the file, which another launcher may have changed since it was read here.
    bool UpdateNow(const std::string& key, const std::function<std::string(const std::string& stored)>& change, Values values = {});

    const std::filesystem::path& file() const { return file_; }

private:
    bool WriteFile(const Values& changes);
    bool WriteLocked(const Values& changes);
    void LeaveAutomaticAspect();

    std::filesystem::path file_;
    Values saved_;
    Values pending_;
};

// The launcher opens when the game files are not ready, or when the setting is On or Shift is held, unless it was
// skipped once. A game that is not ready always shows it: it is where the files are installed.
bool LauncherWanted(bool game_ready, bool show_setting, bool shift_held, bool skip_once);

// The preference as the game's own languages know it: for Portuguese (Brazil), the one it takes the place of.
std::string GameLanguagePreference(const LauncherSettings& settings);

// The "Settings:" lines of the run log (tsr_log_settings_summary).
std::string SettingsSummary(const LauncherSettings& settings, const GameBuild* build, const LanguageSupport& support,
                            const TsrRunSettings* run);

} // namespace tsr
