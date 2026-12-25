// The technical report of a refused installation, made of what that attempt found. Nothing here is sent: the player reads
// it, saves it or takes it to the Bug Report page.
#pragma once

#include <memory>
#include <string>

#include "game_install.h"
#include "incident_report.h"

namespace tsr {

// Null when the attempt found nothing technical to report. `log_name` is the file name of the running log.
std::shared_ptr<const AttemptReport> ReportOfAttempt(const InstallResult& result, std::string log_name);

} // namespace tsr
