// The Play page's installation buttons, each with the choice between a PKG file and an extracted folder.
#pragma once

#include <functional>
#include <optional>

#include "install_source.h"
#include "trg/launcher.h"

namespace tsr {

// "Install game...", or "Reinstall game..." once one is installed. The result is what the player chose; `allowed` is asked
// before the choice is offered and tells the player when it cannot be.
std::optional<InstallRequest> InstallGameButton(trg::Ui& ui, bool reinstall, const std::function<bool()>& allowed);
std::optional<InstallRequest> InstallUpdateButton(bool disabled, const std::function<bool()>& allowed);

} // namespace tsr
