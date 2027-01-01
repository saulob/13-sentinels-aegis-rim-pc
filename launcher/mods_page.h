// The Mods page: installs, enables, disables and removes mods, and says which of them the installed game uses and why the
// others are not. The work runs in the background; the installed game is only read.
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "install_source.h"
#include "localization/font_choice.h"
#include "mods/mod_import.h"
#include "mods/mod_runtime.h"
#include "settings.h"
#include "trg/launcher.h"
#include "trg/platform.h"

namespace tsr {

class ModsPage {
public:
    struct Hooks {
        std::function<const char*()> blocked; // why the mods cannot be changed now, nullptr when they can
        std::function<void(const std::string& text, double seconds)> status;
        std::function<void(const std::string& line)> log;
    };

    ModsPage(std::filesystem::path mods, LauncherSettings& settings, Hooks hooks, std::span<const GameBuild> builds = SupportedBuilds());

    // The installed game, nullptr while none is ready; also after its files changed. The mods are checked against it again.
    void SetGame(const GameBuild* build, const GamePaths& paths);
    // Every frame, whichever page is open. A check waits until `idle`: nothing else uses the game's archives.
    void Poll(bool idle);
    // From the moment a change is asked for until Poll has taken its result; its worker may end at any moment before that.
    bool changing() const { return next_ || current_; }
    bool working() const { return change_.running(); }
    bool running() const { return changing() || check_.running(); }
    // An enabled mod is not used.
    bool needs_attention() const;

    // The result is what the player wants to install a mod from.
    std::optional<InstallRequest> Draw(trg::Ui& ui);
    // The running change, false when there is none.
    bool DrawProgress(trg::Ui& ui) { return ui.TaskProgress(change_); }

    void Import(InstallSource source, const std::filesystem::path& path);
    void Enable(const std::string& id);
    void Disable(const std::string& id);
    void Remove(const std::string& id);

    // The Text Language row's side of a translation.
    struct Translation {
        std::string id, name;
    };
    std::vector<Translation> Translations() const; // those the installed game can use
    // The enabled translation, empty when there is none; `problem` says why the game does not use it.
    std::string EnabledTranslation(std::string* problem = nullptr) const;
    // The mod whose font Portuguese (Brazil) does not use, null when there is none.
    const localization::FontLeftOut* FontOfModLeftOut() const;
    // Enables a translation in place of the one in use.
    void UseTranslation(const std::string& id);
    // Turns the translation off and stores the language chosen instead, with the game's own one it takes the place of.
    void UseGameLanguage(const std::string& text_language, const std::string& replaced = {});

private:
    struct Change;
    struct Check;
    enum class Action { kNone, kEnable, kDisable, kRemove };

    std::vector<std::string> EnabledIds() const;
    bool SaveEnabled(const std::vector<std::string>& wanted, Values values = {});
    std::string Problem(const std::string& id) const; // why an enabled mod is not used
    bool InUse(const std::string& id) const;
    std::string NameOf(const std::string& id) const;
    bool Allowed();
    void Reload();
    void Start(std::shared_ptr<Change> change);
    void EnableWith(const std::string& id, std::vector<std::string> enabled);
    void FinishChange();
    void Notice(std::string title, std::string text);
    Action DrawMod(trg::Ui& ui, const mods::InstalledMod& mod) const;
    std::string StateText(const mods::InstalledMod& mod, bool& can_enable) const;

    std::filesystem::path mods_;
    LauncherSettings& settings_;
    Hooks hooks_;
    std::span<const GameBuild> builds_;
    const GameBuild* build_ = nullptr;
    GamePaths paths_;
    std::vector<mods::InstalledMod> installed_;
    std::shared_ptr<Check> checked_;  // the last check, null until one is done for this game
    std::shared_ptr<Check> checking_;
    std::shared_ptr<Change> next_, current_;
    bool stale_ = true;
    int last_drawn_ = -10;
    std::string notice_title_, notice_text_;
    bool notice_is_new_ = false;
    trg::Task check_, change_;
};

} // namespace tsr
