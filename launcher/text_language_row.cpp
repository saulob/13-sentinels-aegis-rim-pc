#include "text_language_row.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>

#include <imgui.h>

#include "localization/ui_text.h"

namespace tsr {
namespace {

constexpr char kHelp[] = "Language of the game's menus and subtitles, independent of Voice Language.";
constexpr char kFallbackHelp[] = "%s is not installed for this version; %s is shown. Your choice is kept.";
constexpr std::string_view kModPrefix = "mod:";

std::string LanguageName(std::string_view key) {
    for (const GameBuild& build : SupportedBuilds()) {
        for (const TextLanguage& language : TextLanguagesOf(&build)) {
            if (language.key == key) {
                return std::string(language.name);
            }
        }
    }
    return std::string(key);
}

} // namespace

void TextLanguageRow(trg::Ui& ui, const LauncherSettings& settings, const LanguageSupport& languages, ModsPage& mods) {
    const std::string preference = settings.Get(kTextLanguageKey);
    const TextLanguage& language = EffectiveTextLanguage(languages, preference);
    std::string problem;
    const std::string translation = mods.EnabledTranslation(&problem);
    const std::string shown = translation.empty() || !problem.empty() ? std::string(language.key) : std::string(kModPrefix) + translation;

    std::vector<trg::Option> options;
    for (const TextLanguage& own : languages.text) {
        options.push_back({std::string(own.key), std::string(own.name)});
    }
    for (const ModsPage::Translation& installed : mods.Translations()) {
        options.push_back({std::string(kModPrefix) + installed.id, installed.name + " (mod)"});
    }
    const auto current = std::find_if(options.begin(), options.end(), [&](const trg::Option& option) { return option.value == shown; });

    ui.Row("Text Language", kHelp);
    if (!mods.DrawProgress(ui)) {
        std::string chosen;
        ImGui::PushID("text_language");
        ImGui::BeginDisabled(mods.changing());
        if (ImGui::BeginCombo("##language", current == options.end() ? "" : Tr(current->label.c_str()), ImGuiComboFlags_HeightLarge)) {
            for (const trg::Option& option : options) {
                if (ImGui::Selectable(Tr(option.label.c_str()), option.value == shown)) {
                    chosen = option.value;
                }
                if (option.value == shown) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::PopID();
        if (chosen.starts_with(kModPrefix)) {
            if (chosen != shown) {
                mods.UseTranslation(chosen.substr(kModPrefix.size()));
            }
        } else if (!chosen.empty()) {
            mods.UseGameLanguage(chosen);
        }
    }
    if (!problem.empty()) {
        ui.Help(("The translation that is on is not used: " + problem + ". See the Mods page.").c_str());
    } else if (translation.empty() && !preference.empty() && preference != language.key) {
        char text[256];
        std::snprintf(text, sizeof(text), Tr(kFallbackHelp), LanguageName(preference).c_str(), std::string(language.name).c_str());
        ui.Help(text);
    }
}

} // namespace tsr
