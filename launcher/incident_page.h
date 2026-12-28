#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "incident_client.h"
#include "incident_report.h"
#include "my_reports_page.h"
#include "read_only_text.h"
#include "trg/launcher.h"

namespace tsr {

// The launcher's Bug Report page: report the problem, choose one game log or the technical report of the installation that
// was just refused, preview what will be sent, and send it once the player confirms. Nothing is sent, and no connection is
// opened, before that; My Reports asks the service only when the player presses a button there.
class IncidentPage {
public:
    struct Places {
        std::filesystem::path logs_dir;
        std::filesystem::path running_log;
        std::filesystem::path user_dir;
        std::vector<std::filesystem::path> install_folders;
        std::function<void(const std::string&)> log; // called on the UI thread only
        PostJson post = PostJsonOverHttps;
    };

    explicit IncidentPage(Places places);

    void Draw(trg::Ui& ui, const ReportFacts& facts);
    // A reply or status the player has not looked at, as last known here; asks nobody.
    bool HasReportUpdates() {
        my_reports_.Collect();
        return my_reports_.HasUpdates();
    }

    // Offers the report of a refused installation and selects it; null takes back the one before. Returns the report as it
    // stands, which is what the page previews until the player changes the description; null for a long one, which
    // TakeAttemptPackage returns once it is ready.
    std::shared_ptr<const IncidentPackage> SetAttempt(std::shared_ptr<const AttemptReport> attempt, const ReportFacts& facts);
    std::shared_ptr<const IncidentPackage> TakeAttemptPackage();

private:
    // Shared with the sending thread, which may outlive the launcher window.
    struct Delivery {
        std::atomic<bool> done{false};
        ReportReceipt receipt;
        std::shared_ptr<const IncidentPackage> package;
    };

    // Shared with the thread that reads and filters a long log.
    struct Preparation {
        std::atomic<bool> done{false};
        std::shared_ptr<const IncidentPackage> package;
    };
    enum class Purpose { kPreview, kSend, kSave };
    using Build = std::function<std::optional<IncidentPackage>()>;

    void FindLogs();
    void StartNewReport();
    void ForgetPreview();
    void SetDescription(const std::string& text);
    bool HasSource() const { return attempt_selected_ || !logs_.empty(); }
    bool AcceptDraft();
    void CollectDelivery();
    static std::shared_ptr<Preparation> Start(Build build);
    void Prepare(Purpose purpose, const ReportFacts& facts);
    void CollectPreparation();
    void Use(std::shared_ptr<const IncidentPackage> package);
    void TogglePreview(const ReportFacts& facts);
    void StartDelivery();
    void DrawDescription(trg::Ui& ui, bool busy);
    void DrawAttempt(trg::Ui& ui, bool busy);
    void DrawLogs(trg::Ui& ui, bool busy);
    void DrawPreview(trg::Ui& ui, const ReportFacts& facts, bool busy);
    void DrawSend(trg::Ui& ui, const ReportFacts& facts, bool busy);
    void DrawConfirmation(trg::Ui& ui);
    void DrawResult(trg::Ui& ui);

    void Log(const std::string& line) const {
        if (places_.log) places_.log(line);
    }

    Places places_;
    ServiceConfig service_;
    char description_[kMostDescriptionCharacters * 4 + 1] = {};
    std::vector<GameLog> logs_;
    bool logs_found_ = false;
    size_t selected_ = 0;
    std::shared_ptr<const AttemptReport> attempt_;
    bool attempt_selected_ = false; // instead of logs_[selected_]
    DraftProblem problem_ = DraftProblem::kNone;
    double problem_time_ = 0.0;
    bool bring_problem_into_view_ = false;
    std::shared_ptr<const IncidentPackage> previewed_;
    ReadOnlyText preview_text_;
    std::shared_ptr<Preparation> preparation_, attempt_preparation_;
    Purpose purpose_ = Purpose::kPreview; // of preparation_
    bool log_failed_ = false;
    bool confirm_requested_ = false;
    std::shared_ptr<Delivery> delivery_;
    std::optional<ReportReceipt> result_;
    bool sent_report_remembered_ = true;
    std::filesystem::path saved_report_;
    bool save_failed_ = false;
    bool bring_result_into_view_ = false;
    bool bring_form_into_view_ = false;
    MyReports my_reports_;
};

} // namespace tsr
