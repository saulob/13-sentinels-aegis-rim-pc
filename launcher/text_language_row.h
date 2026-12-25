// The Gameplay page's Text Language row: the game's own languages and the installed translations.
#pragma once

#include "language_support.h"
#include "mods_page.h"

namespace tsr {

void TextLanguageRow(trg::Ui& ui, const LauncherSettings& settings, const LanguageSupport& languages, ModsPage& mods);

} // namespace tsr
