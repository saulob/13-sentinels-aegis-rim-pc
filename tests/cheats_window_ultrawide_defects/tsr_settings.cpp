#include "hotkey_defects.h"
#include "tsr_keys.h"

#define tsr_key_taken_by(keys, action) (defects::Has(defects::Defect::kTakesOthersKey) ? nullptr : tsr_key_taken_by(keys, action))
#include "../../gpu/shim/tsr_settings.cpp"
