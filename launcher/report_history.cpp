#include "report_history.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

#include "incident_report.h"
#include "install_lock.h"
#include "json_lite.h"
#include "localization/ui_text.h"

namespace tsr {
namespace fs = std::filesystem;
namespace {

constexpr int kHistoryVersion = 1;
constexpr size_t kPreviewCharacters = 60;

constexpr std::string_view kStatuses[][2] = {
    {"new", "New"},
    {"investigating", "Investigating"},
    {kAwaitingPlayerTest, "Awaiting player test"},
    {"fixed", "Fixed"},
    {"cannot_reproduce", "Cannot reproduce"},
    {"duplicate", "Duplicate"},
    {"not_a_bug", "Not a bug"},
    {"closed", "Closed"},
};

// Launcher 0.1.0 drops a report whose status it does not know, receipt included, when it saves. Such a status is saved as
// one it knows, with the real one beside it.
std::string_view SavedStatus(std::string_view status) { return status == kAwaitingPlayerTest ? "investigating" : status; }

std::string KnownFeedback(std::string_view feedback) {
    return feedback == kTestFixed || feedback == kTestNotFixed ? std::string(feedback) : std::string();
}

void AppendField(std::string& out, const char* key, const std::string& value) {
    out += std::string("\"") + key + "\":" + json::Quote(value) + ",";
}

std::string EntryJson(const TrackedReport& report) {
    std::string out = "{";
    AppendField(out, "ticket", report.ticket);
    AppendField(out, "receipt", report.receipt);
    out += "\"submitted_at\":" + std::to_string(report.submitted_at) + ",";
    AppendField(out, "description", report.description);
    AppendField(out, "log_file", report.log_file);
    AppendField(out, "launcher_version", report.launcher_version);
    AppendField(out, "game_build", report.game_build);
    AppendField(out, "game_version", report.game_version);
    AppendField(out, "operating_system", report.operating_system);
    AppendField(out, "renderer", report.renderer);
    AppendField(out, "gpu", report.gpu);
    AppendField(out, "status", std::string(SavedStatus(report.status)));
    if (SavedStatus(report.status) != report.status) AppendField(out, "current_status", report.status);
    out += "\"status_updated_at\":" + std::to_string(report.status_updated_at) + ",";
    AppendField(out, "fixed_version", report.fixed_version);
    AppendField(out, "player_message", report.player_message);
    AppendField(out, "test_feedback", report.test_feedback);
    out += "\"test_feedback_revision\":" + std::to_string(report.test_feedback_revision) + ",";
    out += std::string("\"unavailable\":") + (report.unavailable ? "true" : "false") + ",";
    out += std::string("\"unseen\":") + (report.unseen ? "true" : "false") + ",";
    out += std::string("\"message_unseen\":") + (report.message_unseen ? "true" : "false") + "}";
    return out;
}

TrackedReport EntryOf(const json::Value& entry) {
    TrackedReport report;
    report.ticket = entry.StringOr("ticket");
    report.receipt = entry.StringOr("receipt");
    report.submitted_at = entry.NumberOr("submitted_at");
    report.description = entry.StringOr("description");
    report.log_file = entry.StringOr("log_file");
    report.launcher_version = entry.StringOr("launcher_version");
    report.game_build = entry.StringOr("game_build");
    report.game_version = entry.StringOr("game_version");
    report.operating_system = entry.StringOr("operating_system");
    report.renderer = entry.StringOr("renderer");
    report.gpu = entry.StringOr("gpu");
    report.status = entry.StringOr("status");
    const std::string current = entry.StringOr("current_status");
    if (ReportStatusText(current) && SavedStatus(current) == report.status) report.status = current;
    report.status_updated_at = entry.NumberOr("status_updated_at");
    report.fixed_version = entry.StringOr("fixed_version");
    report.player_message = entry.StringOr("player_message");
    report.unseen = entry.BoolOr("unseen");
    report.message_unseen = entry.BoolOr("message_unseen") && !report.player_message.empty();
    report.test_feedback = KnownFeedback(entry.StringOr("test_feedback"));
    report.test_feedback_revision = report.test_feedback.empty() ? 0 : entry.NumberOr("test_feedback_revision");
    report.unavailable = entry.BoolOr("unavailable");
    return report;
}

void NewestFirst(std::vector<TrackedReport>& reports) {
    std::stable_sort(reports.begin(), reports.end(),
                     [](const TrackedReport& a, const TrackedReport& b) { return a.submitted_at > b.submitted_at; });
    if (reports.size() > kMostTrackedReports) reports.resize(kMostTrackedReports);
}

void SetAside(const fs::path& file) {
    fs::path damaged = file;
    damaged += ".damaged";
    std::error_code ec;
    fs::rename(file, damaged, ec);
}

} // namespace

PlayerTest PlayerTestOf(const TrackedReport& report) {
    if (report.status != kAwaitingPlayerTest) return PlayerTest::kNone;
    if (report.test_feedback.empty() || report.test_feedback_revision != report.status_updated_at) return PlayerTest::kAwaitingAnswer;
    return report.test_feedback == kTestFixed ? PlayerTest::kConfirmedFixed : PlayerTest::kStillHappening;
}

const char* ReportStatusText(std::string_view status) {
    const auto found = std::find_if(std::begin(kStatuses), std::end(kStatuses), [&](const auto& pair) { return pair[0] == status; });
    return found == std::end(kStatuses) ? nullptr : (*found)[1].data();
}

std::string ReportStatusLine(const TrackedReport& report) {
    if (report.status == "fixed" && !report.fixed_version.empty()) return std::string(Tr("Fixed in version")) + " " + report.fixed_version;
    const char* text = ReportStatusText(report.status);
    return text ? Tr(text) : report.status;
}

std::string ReportPreview(std::string_view description) {
    std::string line(description.substr(0, BytesOfCharacters(description, kPreviewCharacters)));
    std::replace(line.begin(), line.end(), '\n', ' ');
    return line.size() < description.size() ? line + "..." : line;
}

std::string ReportHistory::Dump() const {
    std::string list;
    for (const TrackedReport& report : reports_) list += (list.empty() ? "" : ",") + EntryJson(report);
    return "{\"version\":" + std::to_string(kHistoryVersion) + ",\"reports\":[" + list + "]}";
}

// Nothing when the file is not a history.
static std::optional<std::vector<TrackedReport>> ReadHistory(const fs::path& file) {
    std::string text;
    {
        // Closed before parsing: Windows cannot rename a damaged file while this stream holds it.
        std::ifstream in(file, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    const std::optional<json::Value> root = json::Parse(text);
    const json::Value* list = root && root->IsObject() ? root->Find("reports") : nullptr;
    if (!list || !list->IsArray()) return std::nullopt;
    std::vector<TrackedReport> reports;
    for (const json::Value& entry : list->array) {
        if (!entry.IsObject()) continue;
        TrackedReport report = EntryOf(entry);
        if (IsTicket(report.ticket) && IsReceipt(report.receipt) && ReportStatusText(report.status)) reports.push_back(std::move(report));
    }
    NewestFirst(reports);
    return reports;
}

static bool Holds(const std::vector<std::string>& tickets, const std::string& ticket) {
    return std::find(tickets.begin(), tickets.end(), ticket) != tickets.end();
}

void ReportHistory::RememberSaved() {
    saved_.clear();
    for (const TrackedReport& report : reports_) saved_.push_back(report.ticket);
    removed_.clear();
}

void ReportHistory::Load() {
    reports_.clear();
    std::error_code ec;
    if (fs::exists(file_, ec)) {
        if (std::optional<std::vector<TrackedReport>> stored = ReadHistory(file_)) reports_ = std::move(*stored);
        else SetAside(file_);
    }
    RememberSaved();
}

void ReportHistory::TakeInSaved() {
    std::error_code ec;
    const std::optional<std::vector<TrackedReport>> stored = fs::exists(file_, ec) ? ReadHistory(file_) : std::nullopt;
    if (!stored) return;
    std::erase_if(reports_, [&](const TrackedReport& mine) {
        const bool there = std::any_of(stored->begin(), stored->end(), [&](const TrackedReport& theirs) { return theirs.ticket == mine.ticket; });
        return !there && Holds(saved_, mine.ticket);
    });
    for (const TrackedReport& theirs : *stored) {
        TrackedReport* mine = Find(theirs.ticket);
        if (mine && theirs.status_updated_at > mine->status_updated_at) *mine = theirs;
        if (!mine && !Holds(removed_, theirs.ticket)) reports_.push_back(theirs);
    }
    NewestFirst(reports_);
}

bool ReportHistory::Save() {
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    fs::path lock_file = file_;
    lock_file += ".lock";
    const std::unique_ptr<FileLock> lock = WaitForLock(lock_file);
    if (!lock) return false;
    TakeInSaved();
    fs::path temporary = file_;
    temporary += ".new";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << Dump();
        out.flush();
        if (!out) {
            out.close();
            fs::remove(temporary, ec);
            return false;
        }
    }
    fs::permissions(temporary, fs::perms::owner_read | fs::perms::owner_write, ec);
    fs::rename(temporary, file_, ec);
    if (!ec) {
        RememberSaved();
        return true;
    }
    std::error_code ignored;
    fs::remove(temporary, ignored);
    return false;
}

bool ReportHistory::HasUnseen() const {
    return std::any_of(reports_.begin(), reports_.end(), [](const TrackedReport& report) { return report.unseen; });
}

bool ReportHistory::HasUnseenMessage() const {
    return std::any_of(reports_.begin(), reports_.end(), [](const TrackedReport& report) { return report.message_unseen; });
}

std::string ReportHistory::NextUnseen() const {
    const TrackedReport* best = nullptr;
    for (const TrackedReport& report : reports_) {
        if (!report.unseen && !report.message_unseen) continue;
        const std::pair key(report.message_unseen, report.status_updated_at);
        if (!best || key > std::pair(best->message_unseen, best->status_updated_at)) best = &report;
    }
    return best ? best->ticket : std::string();
}

TrackedReport* ReportHistory::Find(std::string_view ticket) {
    const auto found = std::find_if(reports_.begin(), reports_.end(), [&](const TrackedReport& r) { return r.ticket == ticket; });
    return found == reports_.end() ? nullptr : &*found;
}

bool ReportHistory::Add(TrackedReport report) {
    Remove(report.ticket);
    std::erase(removed_, report.ticket);
    reports_.push_back(std::move(report));
    NewestFirst(reports_);
    return Save();
}

bool ReportHistory::Apply(const std::vector<ReportStatusUpdate>& statuses, const std::vector<std::string>& asked) {
    bool changed = false;
    for (const ReportStatusUpdate& status : statuses) {
        TrackedReport* found = Find(status.ticket);
        if (!found) continue;
        if (std::exchange(found->unavailable, false)) changed = true;
        if (!ReportStatusText(status.status)) continue;
        const bool same_message = found->player_message == status.player_message;
        const bool same_facts = found->status_updated_at == status.updated_at && found->fixed_version == status.fixed_version && same_message;
        if (!same_facts || found->status != status.status) {
            // 0.1.0 saved this report under the status it knows; getting the real one back is no news.
            const bool restored = same_facts && found->status == SavedStatus(status.status);
            if (!same_message) found->message_unseen = !status.player_message.empty();
            found->status = status.status;
            found->status_updated_at = status.updated_at;
            found->fixed_version = status.fixed_version;
            found->player_message = status.player_message;
            found->unseen = found->unseen || !restored;
            changed = true;
        }
        // The service's own record of an answer, as after a reply that never arrived here.
        const std::string feedback = KnownFeedback(status.test_feedback);
        const bool known = found->test_feedback == feedback && found->test_feedback_revision == status.updated_at;
        if (!feedback.empty() && !known && RecordTestFeedback(status.ticket, status.updated_at, feedback)) changed = true;
    }
    for (const std::string& ticket : asked) {
        const bool answered = std::any_of(statuses.begin(), statuses.end(), [&](const ReportStatusUpdate& s) { return s.ticket == ticket; });
        if (!answered && MarkUnavailable(ticket)) changed = true;
    }
    return changed;
}

bool ReportHistory::RecordTestFeedback(std::string_view ticket, int64_t revision, std::string_view result) {
    const std::string feedback = KnownFeedback(result);
    TrackedReport* found = Find(ticket);
    if (feedback.empty() || !found || found->status != kAwaitingPlayerTest || found->status_updated_at != revision) return false;
    found->test_feedback = feedback;
    found->test_feedback_revision = revision;
    return true;
}

bool ReportHistory::MarkUnavailable(std::string_view ticket) {
    TrackedReport* found = Find(ticket);
    return found && !std::exchange(found->unavailable, true);
}

bool ReportHistory::MarkSeen(std::string_view ticket) {
    TrackedReport* found = Find(ticket);
    if (!found || (!found->unseen && !found->message_unseen)) return false;
    found->unseen = false;
    found->message_unseen = false;
    return true;
}

bool ReportHistory::Remove(std::string_view ticket) {
    if (Find(ticket)) removed_.emplace_back(ticket);
    return std::erase_if(reports_, [&](const TrackedReport& r) { return r.ticket == ticket; }) > 0;
}

} // namespace tsr
