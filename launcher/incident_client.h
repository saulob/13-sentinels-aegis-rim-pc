// The Bug Report page's calls to the report service (server/13-sentinels-bug-reports). Each one opens its own short HTTPS
// request, when the player sends a report or asks about one, and nothing else ever does. They block: run them off the UI
// thread.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "http_post.h"
#include "incident_report.h"
#include "report_history.h"

namespace tsr {

// Overrides kBugReportServiceUrl (game_profile.h) for one run.
inline constexpr char kBugReportUrlVariable[] = "TSR_BUG_REPORT_URL";

struct ServiceEndpoint {
    std::string url;     // scheme://host[:port], no trailing slash; empty when there is no usable service
    std::string problem; // English, for Tr; why `url` is empty
    bool configured() const { return !url.empty(); }
};

// `override_url` (the environment) wins over `built_in` when it is not empty.
ServiceEndpoint ResolveEndpoint(std::string_view built_in, std::string_view override_url);

// REPORT.bodyBytes of server/13-sentinels-bug-reports/src/reports.js.
inline constexpr size_t kMostRequestBytes = 4 * 1024 * 1024;
// A whole report goes one way in each of these; every other request keeps the small limits.
inline constexpr HttpLimits kSendLimits{8000, 90000, 60000, 180000, 256 * 1024};
inline constexpr HttpLimits kReadLimits{8000, 15000, 90000, 120000, 4 * 1024 * 1024};

struct ServiceConfig {
    ServiceEndpoint endpoint;
    PostJson post = PostJsonOverHttps;
    HttpLimits limits, send_limits = kSendLimits, read_limits = kReadLimits;
    std::function<void(const std::string&)> log; // never receives a receipt or any report text
};

enum class ReportOutcome { kSent, kRecentLimit, kDailyLimit, kUnreachable, kTimedOut, kCertificate, kRefused, kTooLarge, kServiceError, kNotConfigured };

// What a failed transfer or an answer code means for the page.
ReportOutcome OutcomeOfFailure(HttpFailure failure);
ReportOutcome OutcomeOfAnswer(int status, std::string_view error_code);
// What the page tells the player about a request that did not go through. English, for Tr; nullptr for kSent.
const char* OutcomeTitle(ReportOutcome outcome);
const char* OutcomeAdvice(ReportOutcome outcome);

struct ReportReceipt {
    ReportOutcome outcome = ReportOutcome::kServiceError;
    std::string ticket;
    // Proves ownership of this one report. Never logged.
    std::string credential;
    int64_t submitted_at = 0;
};

// Sends the report and closes. Nothing is sent, and no connection opened, without a configured service.
ReportReceipt FileReport(const ServiceConfig& config, const IncidentPackage& package);

struct StatusCheck {
    bool reached = false;
    ReportOutcome failure = ReportOutcome::kSent; // what stopped it, when `reached` is false
    std::vector<ReportStatusUpdate> statuses;
    std::vector<std::string> asked;
};
// The receipts are the only proof sent; at most kMostTrackedReports are asked about.
StatusCheck FetchReportStatuses(const ServiceConfig& config, const std::vector<TrackedReport>& reports);

struct SentReportRead {
    bool reached = false;
    ReportOutcome failure = ReportOutcome::kSent;
    std::optional<IncidentPackage> package; // empty when the service no longer has the report
};
SentReportRead FetchSentReport(const ServiceConfig& config, const TrackedReport& report);

enum class FeedbackOutcome { kSaved, kStale, kAlreadyAnswered, kGone, kUnsupported, kUnreachable, kFailed };

struct FeedbackAnswer {
    FeedbackOutcome outcome = FeedbackOutcome::kFailed;
    std::string stored; // what the service holds for the request, once it holds an answer
};

// The player's answer (kTestFixed or kTestNotFixed) to the report's open test request. Sending the same answer again is
// safe: the service keeps the first one.
FeedbackAnswer SendTestFeedback(const ServiceConfig& config, const TrackedReport& report, std::string_view result,
                                const ReportFacts& facts);
// What the player is told about an answer that was not simply taken. English, for Tr; nullptr when there is nothing to say.
const char* FeedbackNote(FeedbackOutcome outcome);

// What My Reports keeps of a sent report.
TrackedReport TrackedReportOf(const IncidentPackage& package, const ReportReceipt& receipt);

} // namespace tsr
