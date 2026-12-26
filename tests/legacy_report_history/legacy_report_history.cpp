#include "legacy_report_history.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>

#include "localization/ui_text.h"

#define tsr tsr_legacy
#include "incident_client.cpp"
#include "report_history.cpp"
#undef tsr
