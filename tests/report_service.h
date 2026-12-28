// A report service inside the test, reached through the launcher's own transport interface. It answers in the words of
// server/13-sentinels-bug-reports (its test/fixtures/player_answers.json holds the originals) and opens no connection.
#pragma once

#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "http_post.h"
#include "json_lite.h"
#include "report_history.h"

class ReportService {
public:
    struct Report {
        std::string ticket, receipt;
        std::string status = "new";
        int64_t revision = 0;
        std::string message, fixed_version, feedback;
        std::string sent = {}; // the request it came with
    };
    struct Call {
        std::string path, body;
        std::thread::id thread;
    };

    ~ReportService() { Release(); }

    tsr::PostJson Transport() const {
        return [state = state_](const std::string& url, const std::string& body, const tsr::HttpLimits& limits) {
            const tsr::HttpReply reply = Answer(*state, url, body);
            return reply.body.size() > limits.most_reply_bytes ? tsr::HttpReply{tsr::HttpFailure::kUnreachable, reply.status, ""} : reply;
        };
    }

    void Put(Report report) {
        const std::lock_guard lock(state_->mutex);
        state_->reports.push_back(std::move(report));
    }
    // As the developer saves it: every change gets a later revision.
    void Set(std::string_view ticket, std::string_view status, std::string_view message = "", std::string_view fixed_version = "") {
        const std::lock_guard lock(state_->mutex);
        for (Report& report : state_->reports) {
            if (report.ticket == ticket) {
                report = {report.ticket, report.receipt, std::string(status), report.revision + 1000, std::string(message), std::string(fixed_version), "",
                          report.sent};
            }
        }
    }
    void Delete(std::string_view ticket) {
        const std::lock_guard lock(state_->mutex);
        std::erase_if(state_->reports, [&](const Report& report) { return report.ticket == ticket; });
    }
    Report Stored(std::string_view ticket) const {
        const std::lock_guard lock(state_->mutex);
        for (const Report& report : state_->reports) {
            if (report.ticket == ticket) return report;
        }
        return {};
    }

    // Every request fails before it reaches the service.
    void Fail(tsr::HttpFailure failure) {
        const std::lock_guard lock(state_->mutex);
        state_->failure = failure;
    }
    // The service does its work and the reply never arrives.
    void LoseReplies(bool lose) {
        const std::lock_guard lock(state_->mutex);
        state_->lose_replies = lose;
    }
    // The service of launcher 0.1.0, which knows no test requests.
    void BeforeTestRequests(bool before) {
        const std::lock_guard lock(state_->mutex);
        state_->before_test_requests = before;
    }
    // Services from before 512 KiB logs take less.
    void Take(size_t log_bytes, size_t body_bytes) {
        const std::lock_guard lock(state_->mutex);
        state_->most_log_bytes = log_bytes;
        state_->most_body_bytes = body_bytes;
    }
    // Requests wait inside the transport until Release.
    void Hold() {
        const std::lock_guard lock(state_->mutex);
        state_->held = true;
    }
    void Release() {
        {
            const std::lock_guard lock(state_->mutex);
            state_->held = false;
        }
        state_->released.notify_all();
    }

    std::vector<Call> Calls() const {
        const std::lock_guard lock(state_->mutex);
        return state_->calls;
    }
    size_t Count(std::string_view path = "") const {
        size_t count = 0;
        for (const Call& call : Calls()) count += path.empty() || call.path == path;
        return count;
    }

private:
    // Shared with the launcher's threads, which may outlive the test's page.
    struct State {
        std::mutex mutex;
        std::condition_variable released;
        std::vector<Report> reports;
        std::vector<Call> calls;
        tsr::HttpFailure failure = tsr::HttpFailure::kNone;
        bool lose_replies = false, before_test_requests = false, held = false;
        size_t most_log_bytes = 512 * 1024, most_body_bytes = 4 * 1024 * 1024;
    };

    static std::string Text(const char* key, const std::string& value) { return std::string("\"") + key + "\":" + tsr::json::Quote(value); }

    static Report* Owned(State& state, const tsr::json::Value& claim) {
        for (Report& report : state.reports) {
            if (report.ticket == claim.StringOr("ticket") && report.receipt == claim.StringOr("receipt")) return &report;
        }
        return nullptr;
    }

    static std::string StatusEntry(const State& state, const Report& report) {
        const bool awaiting = report.status == tsr::kAwaitingPlayerTest;
        std::string out = "{" + Text("ticket", report.ticket) + "," + Text("status", awaiting ? "investigating" : report.status);
        if (awaiting && !state.before_test_requests) {
            out += "," + Text("current_status", report.status) + "," + Text("test_feedback", report.feedback.empty() ? "pending" : report.feedback);
        }
        out += ",\"status_updated_at\":" + std::to_string(report.revision);
        if (!report.fixed_version.empty()) out += "," + Text("fixed_version", report.fixed_version);
        if (!report.message.empty()) out += "," + Text("player_message", report.message);
        return out + "}";
    }

    static tsr::HttpReply Feedback(State& state, const tsr::json::Value& body) {
        const auto reply = [](int status, std::string text) { return tsr::HttpReply{tsr::HttpFailure::kNone, status, std::move(text)}; };
        if (state.before_test_requests) return reply(404, R"({"error":"not_found"})");
        Report* report = Owned(state, body);
        if (!report) return reply(404, R"({"error":"not_found","detail":"report"})");
        if (report->status != tsr::kAwaitingPlayerTest || report->revision != body.NumberOr("revision")) return reply(409, R"({"error":"stale_request"})");
        const bool refused = !report->feedback.empty() && report->feedback != body.StringOr("result");
        if (!refused) report->feedback = body.StringOr("result");
        const std::string stored = Text("ticket", report->ticket) + ",\"revision\":" + std::to_string(report->revision) + "," +
                                   Text("test_feedback", report->feedback) + ",\"test_feedback_at\":1}";
        return refused ? reply(409, R"({"error":"already_answered",)" + stored) : reply(200, "{" + stored);
    }

    static tsr::HttpReply Submit(State& state, const std::string& body, const tsr::json::Value& request) {
        if (body.size() > state.most_body_bytes || request.StringOr("log_text").size() > state.most_log_bytes) {
            return {tsr::HttpFailure::kNone, 413, R"({"error":"too_large"})"};
        }
        const Report report{std::string("13S-NEW") + "ABCDEFGH"[state.reports.size() % 8] + "AA", std::string(64, 'd'), "new", 1000, "", "", "", body};
        state.reports.push_back(report);
        return {tsr::HttpFailure::kNone, 201, "{" + Text("ticket", report.ticket) + "," + Text("receipt", report.receipt) + ",\"submitted_at\":1000}"};
    }

    static tsr::HttpReply ReadBack(State& state, const tsr::json::Value& claim) {
        const Report* report = Owned(state, claim);
        if (!report || report->sent.empty()) return {tsr::HttpFailure::kNone, 404, R"({"error":"not_found"})"};
        return {tsr::HttpFailure::kNone, 200, "{\"report\":" + report->sent + "}"};
    }

    static tsr::HttpReply Answer(State& state, const std::string& url, const std::string& body) {
        std::unique_lock lock(state.mutex);
        const size_t at = url.find("/v1/");
        const std::string path = at == std::string::npos ? url : url.substr(at);
        state.calls.push_back({path, body, std::this_thread::get_id()});
        state.released.wait(lock, [&] { return !state.held; });
        if (state.failure != tsr::HttpFailure::kNone) return {state.failure, 0, ""};
        tsr::HttpReply reply{tsr::HttpFailure::kNone, 404, R"({"error":"not_found"})"};
        const std::optional<tsr::json::Value> request = tsr::json::Parse(body);
        if (!request) {
            reply = {tsr::HttpFailure::kNone, 400, R"({"error":"bad_request","detail":"invalid JSON"})"};
        } else if (path == "/v1/reports/status") {
            std::string list;
            if (const tsr::json::Value* claims = request->Find("reports")) {
                for (const tsr::json::Value& claim : claims->array) {
                    if (const Report* report = Owned(state, claim)) list += (list.empty() ? "" : ",") + StatusEntry(state, *report);
                }
            }
            reply = {tsr::HttpFailure::kNone, 200, "{\"reports\":[" + list + "]}"};
        } else if (path == "/v1/reports/feedback") {
            reply = Feedback(state, *request);
        } else if (path == "/v1/reports") {
            reply = Submit(state, body, *request);
        } else if (path == "/v1/reports/read") {
            reply = ReadBack(state, *request);
        }
        return state.lose_replies ? tsr::HttpReply{tsr::HttpFailure::kTimedOut, 0, ""} : reply;
    }

    std::shared_ptr<State> state_ = std::make_shared<State>();
};
