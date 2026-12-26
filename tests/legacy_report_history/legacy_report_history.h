// My Reports as launcher 0.1.0 keeps and asks about them: report_history.* and incident_client.* in this folder are copies
// of launcher/ at tag v0.1.0, compiled into namespace tsr_legacy so both launchers run in one test. Never edit those files.
#pragma once

#include "../../launcher/http_post.h"
#include "../../launcher/incident_report.h"
#include "../../launcher/json_lite.h"

namespace tsr_legacy {
using namespace ::tsr;
namespace json = ::tsr::json;
} // namespace tsr_legacy

#define tsr tsr_legacy
#include "incident_client.h"
#undef tsr
