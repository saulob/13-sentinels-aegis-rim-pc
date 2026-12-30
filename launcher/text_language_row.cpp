#include "text_language_row.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>

#include <imgui.h>

#include "localization/text_corpus.h"
#include "localization/ui_text.h"

namespace tsr {
namespace {

constexpr char kHelp[] = "Language of the game's menus and subtitles, independent of Voice Language.";
constexpr char kFallbackHelp[] = "%s is not installed for this version; %s is shown. Your choice is kept.";
constexpr char kFontLeftOutHelp[] = "%s is shown in the game's own font: the font of %s cannot take its letters. The rest of that mod stays on.";
constexpr std::string_view kModPrefix = "mod:";

std::string LanguageName(std::string_view key) {
    if (key == localization::kPortugueseBrazilKey) {
        return std::string(localization::kPortugueseBrazilName);
    }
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
    const TextLanguage& language = EffectiveTextLanguage(languages, GameLanguagePreference(settings));
    std::string problem;
    const std::string translation = mods.EnabledTranslation(&problem);
    const bool offers_portuguese = localization::PortugueseBrazilOffered();
    const std::string own = offers_portuguese && preference == localization::kPortugueseBrazilKey ? preference : std::string(language.key);
    const std::string shown = translation.empty() || !problem.empty() ? own : std::string(kModPrefix) + translation;

    std::vector<trg::Option> options;
    for (const TextLanguage& installed : languages.text) {
        options.push_back({std::string(installed.key), std::string(installed.name)});
    }
    if (offers_portuguese) {
        options.push_back({std::string(localization::kPortugueseBrazilKey), std::string(localization::kPortugueseBrazilName)});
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
            const bool replaceable = std::ranges::find(kReplaceableLanguages, language.key) != std::end(kReplaceableLanguages);
            mods.UseGameLanguage(chosen, chosen == localization::kPortugueseBrazilKey && replaceable ? std::string(language.key) : std::string());
            localization::SetActiveLanguage(settings.Get(kTextLanguageKey));
        }
    }
    if (!problem.empty()) {
        ui.Help(("The translation that is on is not used: " + problem + ". See the Mods page.").c_str());
    } else if (translation.empty() && !preference.empty() && preference != own) {
        char text[256];
        std::snprintf(text, sizeof(text), Tr(kFallbackHelp), LanguageName(preference).c_str(), std::string(language.name).c_str());
        ui.Help(text);
    } else if (own == localization::kPortugueseBrazilKey && translation.empty()) {
        if (const localization::FontLeftOut* font = mods.FontOfModLeftOut()) {
            char text[512];
            std::snprintf(text, sizeof(text), Tr(kFontLeftOutHelp), LanguageName(own).c_str(), font->mod.c_str());
            ui.Help(text);
        }
    }
}

void ResetSettings(LauncherSettings& settings) {
    settings.ResetToDefaults();
    localization::SetActiveLanguage(settings.Get(kTextLanguageKey));
}

} // namespace tsr
