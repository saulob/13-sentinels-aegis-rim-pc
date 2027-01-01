#include "mods_page.h"

#include <algorithm>
#include <utility>

#include <imgui.h>

#include "game_install_ui.h"
#include "install_lock.h"
#include "localization/ui_text.h"
#include "page_scroll.h"
#include "report_ui.h"

namespace tsr {
namespace {

constexpr char kInstallHelp[] =
    "A translation made as a game update (.pkg) or the folder it was extracted to, or a mod folder with a manifest.json. "
    "The installed game is not changed: mods are kept apart and can be turned off at any time.";
constexpr double kStatusSeconds = 8.0;

bool Contains(const std::vector<std::string>& ids, std::string_view id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

// A reason of the port as a sentence in the player's language: it is looked up as the port wrote it.
std::string Sentence(const std::string& reason) {
    std::string text = TrValue(reason);
    if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') {
        text[0] = char(text[0] - 'a' + 'A');
    }
    if (!text.empty() && text.back() != '.') {
        text += '.';
    }
    return text;
}

std::string LabelsOf(const mods::ModManifest& manifest, std::span<const GameBuild> builds) {
    std::string text;
    for (const GameBuild& build : builds) {
        if (manifest.Supports(build)) {
            text += (text.empty() ? "" : ", ") + std::string(build.label);
        }
    }
    return text;
}

mods::ModProgress ProgressOn(trg::Task& task) {
    return [&task](uint64_t done, uint64_t total) {
        task.Progress(static_cast<long long>(done), static_cast<long long>(total));
        return !task.cancelled();
    };
}

} // namespace

struct ModsPage::Check {
    std::vector<std::string> enabled;
    std::unique_ptr<mods::ModSession> session;
    std::vector<std::string> notes;
    std::vector<localization::FontLeftOut> fonts_left_out;
    std::string language; // the game language it was made for
    bool fonts_told = false;
    std::string problem; // the mods cannot be used at all

    // What the game would do if it started now, the Xbox icons on the mods' textures included.
    void Run(const std::filesystem::path& folder, const GamePaths& paths, const GameBuild& build, const std::string& text_language, trg::Task& task) {
        mods::SessionOptions options;
        options.enabled = enabled;
        options.text_language = text_language;
        options.image_dir = paths.image_dir;
        options.progress = ProgressOn(task);
        session = mods::OpenModSession(folder, paths.app0, build, options);
        mods::ModOverlay overlay;
        if (!session->cancelled && !session->plan.applied.empty() &&
            !mods::ComposeOverlay(session->plan.applied, build, session->game, overlay, &problem) && problem.empty()) {
            problem = "the mods' files cannot be read";
        }
        notes = std::move(overlay.notes);
        if (!session->cancelled && problem.empty()) {
            fonts_left_out = localization::FontsLeftOut(*session, build, paths.image_dir);
        }
    }
    bool Uses(std::string_view id) const {
        return problem.empty() && std::any_of(session->plan.applied.begin(), session->plan.applied.end(), [&](const auto* mod) { return mod->id == id; });
    }
    std::string WhyNot(std::string_view id) const {
        for (const mods::SkippedMod& skipped : session->plan.skipped) {
            if (skipped.id == id) {
                return skipped.reason;
            }
        }
        return problem;
    }
};

struct ModsPage::Change {
    enum Kind { kImport, kEnable, kRemove };
    explicit Change(Kind k) : kind(k) {}
    Kind kind;
    std::string id;
    std::string label;
    std::function<void(Change&, trg::Task&)> work;
    mods::ImportResult import;
    Check check;
    bool removed = false, busy = false;
    installfs::FsError error;
};

ModsPage::ModsPage(std::filesystem::path mods, LauncherSettings& settings, Hooks hooks, std::span<const GameBuild> builds)
    : mods_(std::move(mods)), settings_(settings), hooks_(std::move(hooks)), builds_(builds) {}

void ModsPage::SetGame(const GameBuild* build, const GamePaths& paths) {
    build_ = build;
    paths_ = paths;
    Reload();
}

void ModsPage::Reload() {
    check_.Cancel();
    installed_ = mods::ListMods(mods_);
    checked_.reset();
    stale_ = true;
}

std::vector<std::string> ModsPage::EnabledIds() const { return mods::ParseModList(settings_.Get(kEnabledModsKey)); }

// Only what changes here is changed in the file: another launcher may have enabled or disabled other mods meanwhile.
bool ModsPage::SaveEnabled(const std::vector<std::string>& wanted, Values values) {
    const std::vector<std::string> before = EnabledIds();
    return settings_.UpdateNow(kEnabledModsKey, [&](const std::string& stored) {
        std::vector<std::string> now = mods::ParseModList(stored);
        if (now == before) return mods::FormatModList(wanted);
        std::erase_if(now, [&](const std::string& id) { return Contains(before, id) && !Contains(wanted, id); });
        std::copy_if(wanted.begin(), wanted.end(), std::back_inserter(now), [&](const std::string& id) { return !Contains(before, id) && !Contains(now, id); });
        return mods::FormatModList(now);
    }, std::move(values));
}

std::string ModsPage::NameOf(const std::string& id) const {
    const mods::InstalledMod* mod = mods::FindMod(installed_, id);
    return mod && mod->usable() ? mod->manifest.name : id;
}

bool ModsPage::InUse(const std::string& id) const { return checked_ && checked_->session && checked_->Uses(id); }

std::string ModsPage::Problem(const std::string& id) const {
    if (!build_) {
        return "the game is not installed";
    }
    return checked_ && checked_->session && !checked_->Uses(id) ? checked_->WhyNot(id) : std::string();
}

bool ModsPage::needs_attention() const {
    const std::vector<std::string> enabled = EnabledIds();
    return build_ && std::any_of(enabled.begin(), enabled.end(), [this](const std::string& id) { return !Problem(id).empty(); });
}

bool ModsPage::Allowed() {
    const char* reason = changing() ? "Wait for the change to the mods to finish." : hooks_.blocked();
    if (reason) {
        hooks_.status(reason, kStatusSeconds);
    }
    return !reason;
}

void ModsPage::Notice(std::string title, std::string text) {
    notice_title_ = std::move(title);
    notice_text_ = std::move(text);
    notice_is_new_ = !notice_title_.empty();
}

// A check in progress reads the same files: it is stopped first, and Poll starts the change once it has ended.
void ModsPage::Start(std::shared_ptr<Change> change) {
    Notice("", "");
    check_.Cancel();
    next_ = std::move(change);
}

void ModsPage::Poll(bool idle) {
    if (check_.Finish() != trg::Task::State::kIdle) {
        const std::shared_ptr<Check> done = std::move(checking_);
        if (!stale_ && done->session && !done->session->cancelled) {
            checked_ = done;
            for (const mods::SkippedMod& skipped : done->session->plan.skipped) {
                hooks_.log("mod " + skipped.id + " is not used: " + skipped.reason);
            }
            if (!done->problem.empty()) {
                hooks_.log("mods are not used: " + done->problem);
            }
        } else {
            stale_ = true;
        }
    }
    // A check is of one game language, and Portuguese (Brazil) may be chosen before or after it ends.
    if (checked_ && checked_->language != GameLanguagePreference(settings_)) {
        checked_.reset();
        stale_ = true;
    } else if (checked_ && !checked_->fonts_told && localization::PortugueseBrazilSelected()) {
        checked_->fonts_told = true;
        for (const localization::FontLeftOut& font : checked_->fonts_left_out) {
            hooks_.log("mod " + font.mod + ": Portuguese (Brazil) does not use its " + font.texture + ": " + font.why);
        }
    }
    if (change_.Finish() != trg::Task::State::kIdle) {
        FinishChange();
    }
    if (check_.running() || working()) {
        return;
    }
    if (next_) {
        current_ = std::move(next_);
        change_.Start(current_->label, [change = current_](trg::Task& task) {
            change->work(*change, task);
            return std::string();
        });
        return;
    }
    if (!stale_ || !idle || !build_) {
        return;
    }
    stale_ = false;
    checking_ = std::make_shared<Check>();
    checking_->enabled = EnabledIds();
    checking_->language = GameLanguagePreference(settings_);
    check_.Start("Checking the mods...", [check = checking_, folder = mods_, paths = paths_, build = build_,
                                          language = checking_->language](trg::Task& task) {
        check->Run(folder, paths, *build, language, task);
        return std::string();
    });
}

void ModsPage::Import(InstallSource source, const std::filesystem::path& path) {
    if (path.empty() || !Allowed()) {
        return;
    }
    auto change = std::make_shared<Change>(Change::kImport);
    change->label = "Checking the mod...";
    change->work = [source, path, roots = RootsOf(paths_), folder = mods_, builds = builds_](Change& self, trg::Task& task) {
        mods::ImportHooks hooks;
        hooks.phase = [&task](const char* text) {
            task.SetLabel(text);
            task.Progress(0, 0);
        };
        hooks.progress = ProgressOn(task);
        self.import = mods::ImportMod(source, path, roots, folder, hooks, builds);
    };
    Start(std::move(change));
}

void ModsPage::Enable(const std::string& id) { EnableWith(id, EnabledIds()); }

void ModsPage::UseTranslation(const std::string& id) {
    std::vector<std::string> enabled = EnabledIds();
    std::erase_if(enabled, [&](const std::string& other) {
        const mods::InstalledMod* mod = mods::FindMod(installed_, other);
        return other != id && mod && mod->manifest.type == mods::ModType::kTranslation;
    });
    EnableWith(id, std::move(enabled));
}

void ModsPage::EnableWith(const std::string& id, std::vector<std::string> enabled) {
    if (!Allowed()) {
        return;
    }
    const std::string name = NameOf(id);
    if (!build_) {
        Notice(name + " cannot be enabled", "Install the game first.");
        return;
    }
    if (const std::string problem = mods::EnableProblem(installed_, enabled, id, *build_); !problem.empty()) {
        Notice(name + " cannot be enabled", Sentence(problem));
        hooks_.log("mod " + id + " cannot be enabled: " + problem);
        return;
    }
    std::erase_if(enabled, [this](const std::string& other) { return !mods::FindMod(installed_, other); });
    if (!Contains(enabled, id)) {
        enabled.push_back(id);
    }
    auto change = std::make_shared<Change>(Change::kEnable);
    change->id = id;
    change->label = "Checking the mod...";
    change->check.enabled = std::move(enabled);
    change->work = [folder = mods_, paths = paths_, build = build_, language = GameLanguagePreference(settings_)](Change& self, trg::Task& task) {
        self.check.Run(folder, paths, *build, language, task);
    };
    Start(std::move(change));
}

void ModsPage::Disable(const std::string& id) {
    if (!Allowed()) {
        return;
    }
    std::vector<std::string> enabled = EnabledIds();
    std::erase(enabled, id);
    if (!SaveEnabled(enabled)) {
        Notice(NameOf(id) + " was not disabled", "The settings file cannot be written.");
        return;
    }
    Notice("", "");
    hooks_.log("mod " + id + " disabled");
    hooks_.status(NameOf(id) + " is off. The game uses its own files the next time it starts.", kStatusSeconds);
    Reload();
}

void ModsPage::UseGameLanguage(const std::string& text_language, const std::string& replaced) {
    std::vector<std::string> enabled = EnabledIds();
    const size_t translations = std::erase_if(enabled, [this](const std::string& id) {
        const mods::InstalledMod* mod = mods::FindMod(installed_, id);
        return mod && mod->manifest.type == mods::ModType::kTranslation;
    });
    if (!translations) {
        settings_.Set(kTextLanguageKey, text_language);
        settings_.Set(kReplacedLanguageKey, replaced);
        return;
    }
    if (!Allowed()) {
        return;
    }
    if (!SaveEnabled(enabled, {{kTextLanguageKey, text_language}, {kReplacedLanguageKey, replaced}})) {
        hooks_.status("The settings file cannot be written.", kStatusSeconds);
        return;
    }
    const std::string list = mods::FormatModList(EnabledIds());
    hooks_.log("translation off, enabled mods: " + (list.empty() ? "none" : list));
    Reload();
}

void ModsPage::Remove(const std::string& id) {
    if (!Allowed()) {
        return;
    }
    auto change = std::make_shared<Change>(Change::kRemove);
    change->id = id;
    change->label = "Removing the mod...";
    change->work = [folder = mods_](Change& self, trg::Task&) {
        const FileLock lock(folder / mods::kModsLockFile);
        self.busy = !lock.held();
        self.removed = !self.busy && mods::RemoveMod(folder, self.id, self.error);
    };
    Start(std::move(change));
}

void ModsPage::FinishChange() {
    const std::shared_ptr<Change> change = std::move(current_);
    const std::string name = NameOf(change->id);
    if (change->kind == Change::kImport) {
        const mods::ImportResult& result = change->import;
        const InstallMessage message = mods::DescribeImport(result);
        for (const std::string& line : result.log) {
            hooks_.log("mod: " + line);
        }
        hooks_.log("mod install: " + message.title + (result.id.empty() ? "" : " (" + result.id + " " + result.version + ")"));
        Reload();
        std::string kept;
        for (const mods::InstalledMod& mod : installed_) {
            kept += (kept.empty() ? "" : ", ") + mod.id + (mod.usable() ? " " + mod.manifest.version : " (unusable)");
        }
        hooks_.log("installed mods: " + (kept.empty() ? "none" : kept));
        if (result.status == mods::ImportStatus::kCancelled) {
            hooks_.status(message.title + ". " + message.text, kStatusSeconds);
            return;
        }
        std::string next;
        if (result.ok()) {
            next = Contains(EnabledIds(), result.id) ? " It stays enabled." : " Press Enable to use it.";
        }
        Notice(message.title, message.text + next);
        return;
    }
    if (change->kind == Change::kRemove) {
        if (change->removed) {
            std::vector<std::string> enabled = EnabledIds();
            if (std::erase(enabled, change->id) && !SaveEnabled(enabled)) {
                hooks_.log("could not save the enabled mods");
            }
            hooks_.log("mod " + change->id + " removed");
            hooks_.status(name + " was removed.", kStatusSeconds);
        } else {
            hooks_.log("mod " + change->id + " not removed: " + (change->busy ? "another window is changing the mods" : change->error.Describe()));
            Notice(name + " was not removed", change->busy ? "Another window of the launcher is changing the mods. Try again when it is done."
                                                           : "Its files are in use or cannot be deleted. Close the game and try again.");
        }
        Reload();
        return;
    }
    if (!change->check.session || change->check.session->cancelled) {
        hooks_.status("Cancelled. " + name + " was not enabled.", kStatusSeconds);
    } else if (!change->check.Uses(change->id)) {
        const std::string why = change->check.WhyNot(change->id);
        hooks_.log("mod " + change->id + " cannot be enabled: " + why);
        Notice(name + " cannot be enabled", Sentence(why));
    } else if (!SaveEnabled(change->check.enabled)) {
        Notice(name + " was not enabled", "The settings file cannot be written.");
    } else {
        hooks_.log("mod " + change->id + " enabled");
        hooks_.status(name + " is on. The game uses it the next time it starts.", kStatusSeconds);
    }
    Reload();
}

std::vector<ModsPage::Translation> ModsPage::Translations() const {
    std::vector<Translation> found;
    for (const mods::InstalledMod& mod : installed_) {
        if (build_ && mod.usable() && mod.manifest.type == mods::ModType::kTranslation && mod.manifest.Supports(*build_)) {
            found.push_back({mod.id, mod.manifest.name});
        }
    }
    return found;
}

std::string ModsPage::EnabledTranslation(std::string* problem) const {
    for (const std::string& id : EnabledIds()) {
        const mods::InstalledMod* mod = mods::FindMod(installed_, id);
        if (mod && mod->usable() && mod->manifest.type == mods::ModType::kTranslation) {
            if (problem) {
                *problem = Problem(id);
            }
            return id;
        }
    }
    return {};
}

const localization::FontLeftOut* ModsPage::FontOfModLeftOut() const {
    return checked_ && !stale_ && !checked_->fonts_left_out.empty() ? &checked_->fonts_left_out.front() : nullptr;
}

std::string ModsPage::StateText(const mods::InstalledMod& mod, bool& can_enable) const {
    can_enable = false;
    if (!mod.usable()) {
        return "This folder cannot be used: " + mod.problem + ".";
    }
    if (Contains(EnabledIds(), mod.id)) {
        if (InUse(mod.id)) {
            return "On. The game uses it the next time it starts.";
        }
        const std::string problem = Problem(mod.id);
        return problem.empty() ? "On. Checking its files..." : "On, but not used: " + problem + ".";
    }
    if (!build_) {
        return "Off. Install the game to use it.";
    }
    const std::string problem = mods::EnableProblem(installed_, EnabledIds(), mod.id, *build_);
    can_enable = problem.empty();
    return problem.empty() ? "Off. It can be used with the installed " + std::string(build_->label) + "." : "Off. It cannot be enabled now: " + problem + ".";
}

ModsPage::Action ModsPage::DrawMod(trg::Ui& ui, const mods::InstalledMod& mod) const {
    Action action = Action::kNone;
    const mods::ModManifest& manifest = mod.manifest;
    ImGui::PushID(mod.id.c_str());
    ImGui::PushTextWrapPos(0.0f);
    ui.Heading(mod.usable() ? manifest.name.c_str() : mod.id.c_str());
    ImGui::PopTextWrapPos();
    if (mod.usable()) {
        std::string facts = "Version " + manifest.version;
        if (!manifest.author.empty()) {
            facts += kMiddleDot + (std::string(Tr("by")) + " " + manifest.author);
        }
        if (manifest.type == mods::ModType::kTranslation) {
            facts += kMiddleDot + manifest.language_name;
        }
        ui.Help((facts + kMiddleDot + std::string(Tr("for")) + " " + LabelsOf(manifest, builds_)).c_str());
        if (!manifest.description.empty()) {
            ui.Help(manifest.description.c_str());
        }
    }
    const bool enabled = Contains(EnabledIds(), mod.id);
    bool can_enable = false;
    const std::string state = StateText(mod, can_enable);
    if (enabled || mod.usable()) {
        ui.Row("Use this mod", state.c_str());
        if (enabled) {
            if (ImGui::Button(Tr("Disable"), ImVec2(-FLT_MIN, 0))) {
                action = Action::kDisable;
            }
        } else {
            ImGui::BeginDisabled(!can_enable);
            if (ui.AccentButton("Enable")) {
                action = Action::kEnable;
            }
            ImGui::EndDisabled();
        }
    } else {
        ui.Help(state.c_str());
    }
    const std::string question = "Remove " + (mod.usable() ? manifest.name : mod.id) + "?\n\n" + Tr("The game, your saves and your settings are kept.");
    if (ui.ConfirmRow("Remove this mod", "Deletes the mod's own files.", "Remove...", question.c_str(), "Remove")) {
        action = Action::kRemove;
    }
    ui.EndRows();
    ImGui::PopID();
    return action;
}

std::optional<InstallRequest> ModsPage::Draw(trg::Ui& ui) {
    // The folder may have changed while another page was shown.
    if (ImGui::GetFrameCount() > last_drawn_ + 1 && !running()) {
        Reload();
    }
    last_drawn_ = ImGui::GetFrameCount();
    std::optional<InstallRequest> request;
    ui.Row("Install a mod", kInstallHelp);
    if (!DrawProgress(ui)) {
        request = InstallModButton(ui, [this] { return Allowed(); });
    }
    ui.EndRows();
    if (!notice_title_.empty()) {
        ui.Spacer(4);
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(0.0f);
        AccentText(ui, notice_title_.c_str());
        ImGui::PopTextWrapPos();
        ui.Help(notice_text_.c_str());
        ImGui::EndGroup();
        if (std::exchange(notice_is_new_, false)) {
            ScrollToLastItem(); // the button that led to it may be far down the page
        }
    }
    if (installed_.empty()) {
        ui.Spacer(4);
        ui.Paragraph("No mods are installed.");
    }
    ImGui::BeginDisabled(changing());
    Action action = Action::kNone;
    std::string id;
    for (const mods::InstalledMod& mod : installed_) {
        if (const Action chosen = DrawMod(ui, mod); chosen != Action::kNone) {
            action = chosen;
            id = mod.id;
        }
    }
    ImGui::EndDisabled();
    if (checked_) {
        for (const std::string& note : checked_->notes) {
            ui.Help(Sentence(note).c_str());
        }
    }
    KeepFocusInView();
    switch (action) {
    case Action::kNone: break;
    case Action::kEnable: Enable(id); break;
    case Action::kDisable: Disable(id); break;
    case Action::kRemove: Remove(id); break;
    }
    return request;
}

} // namespace tsr
