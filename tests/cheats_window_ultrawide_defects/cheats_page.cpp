#include "hotkey_defects.h"
#include "options.h"

#define SavedKey(settings, action) (defects::Has(defects::Defect::kFixedText) ? int(SDL_SCANCODE_F10) : SavedKey(settings, action))
#include "../../launcher/cheats_page.cpp"
