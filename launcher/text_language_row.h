// The Gameplay page's Text Language row: the game's own languages and the installed translations.
#pragma once

#include "language_support.h"
#include "mods_page.h"

namespace tsr {

void TextLanguageRow(trg::Ui& ui, const LauncherSettings& settings, const LanguageSupport& languages, ModsPage& mods);
// Every setting back to its default, and the launcher in the language that follows from it.
void ResetSettings(LauncherSettings& settings);

} // namespace tsr
