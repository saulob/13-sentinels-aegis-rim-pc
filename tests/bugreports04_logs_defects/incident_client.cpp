#define FileReport SoundFileReport
#define FetchSentReport SoundFetchSentReport
#include "../../launcher/incident_client.cpp"
#undef FileReport
#undef FetchSentReport

#include "defects.h"

namespace tsr {

using defects::Defect;

ReportReceipt FileReport(const ServiceConfig& config, const IncidentPackage& package) {
    ReportReceipt receipt = SoundFileReport(config, package);
    if (defects::Has(Defect::kSuccessWhenRefused)) receipt.outcome = ReportOutcome::kSent;
    return receipt;
}

SentReportRead FetchSentReport(const ServiceConfig& config, const TrackedReport& report) {
    ServiceConfig given = config;
    if (defects::Has(Defect::kReplyOf256KiB)) given.read_limits = given.limits;
    return SoundFetchSentReport(given, report);
}

} // namespace tsr
