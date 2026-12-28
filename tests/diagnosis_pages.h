// The Play and Bug Report pages around a refused installation, drawn without a window, and the report they offer.
#pragma once

#include "edition_lab.h"

#include <chrono>
#include <memory>
#include <thread>

#include "game_install_ui.h"
#include "headless_ui.h"
#include "incident_page.h"
#include "incident_report.h"
#include "install_report.h"

namespace edition {

inline constexpr char kRunningLog[] = "13_sentinels_aegis_rim_012.log", kOlderLog[] = "13_sentinels_aegis_rim_011.log";
inline constexpr char kOlderSession[] = "Runtime: a line of the older session";
// Nothing listens there, and no test confirms a sending.
inline constexpr char kService[] = "https://127.0.0.1:1";

inline ReportFacts Installed() {
    return {"0.1.0", "CUSA19610 1.02 USA", "1.02", "CUSA19610", std::string(64, 'a'), "Windows 11 (build 26200)"};
}

// The Play page's notice and the Bug Report page around refused installations, joined as in launcher.cpp.
class Pages {
public:
    explicit Pages(const char* service = kService, PostJson post = PostJsonOverHttps) : service_(kBugReportUrlVariable, service), ui_({1400, 5000}) {
        Write(logs() / kOlderLog, std::string("[run] 2026-11-08T01:45:44\nLauncher: closed, starting the game\n") + kOlderSession + "\n");
        Write(logs() / kRunningLog, "[run] 2026-11-08T02:45:44\nLauncher: open\n");
        fonts_ = trg::LoadSystemFonts(trg::layout::kTextBody);
        page_ = std::make_unique<IncidentPage>(IncidentPage::Places{logs(), logs() / kRunningLog, folder_.path(), {},
                                                                    [this](const std::string& line) { log.push_back(line); }, std::move(post)});
        trg::LauncherConfig config;
        config.settings = &settings_;
        config.theme = trg::Theme::Midnight();
        config.fonts = fonts_;
        trg::Page play, report;
        play.name = "Play";
        play.draw = [this](trg::Ui& ui) {
            if (std::shared_ptr<const IncidentPackage> late = page_->TakeAttemptPackage()) {
                notice_.Offer(std::move(late));
            }
            Captured([&] {
                if (notice_.Draw(ui)) {
                    OpenBugReport();
                }
            });
        };
        report.name = "Bug Report";
        report.draw = [this](trg::Ui& ui) { Captured([&] { page_->Draw(ui, Installed()); }); };
        config.pages.push_back(std::move(play));
        config.pages.push_back(std::move(report));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }

    std::shared_ptr<const IncidentPackage> Refuse(const InstallResult& result) {
        const std::shared_ptr<const IncidentPackage> package = page_->SetAttempt(ReportOfAttempt(result, kRunningLog), Installed());
        notice_.Show(DescribeInstall(result), package, reports());
        Frames(2);
        return package;
    }
    void StartOver() {
        notice_.Clear();
        page_->SetAttempt(nullptr, Installed());
        Frames(2);
    }

    void OpenBugReport() { launcher_->GoToPage(launcher_->FindPage("Bug Report")); }
    void ShowBugReport() {
        OpenBugReport();
        Frames(3);
    }
    bool OnBugReport() const { return launcher_->page() == launcher_->FindPage("Bug Report"); }

    // Frames until the page shows it; long reports are made on a thread.
    bool Until(std::string_view shown) {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!Has(text_, shown)) {
            if (std::chrono::steady_clock::now() > limit) {
                return false;
            }
            Frames(1);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }
    void OpenSentReport() {
        const int first = 0;
        InEveryTable([&](ImGuiID table) { return ImHashStr("View details", 0, ImHashData(&first, sizeof(first), table)); });
        Activate(ImHashStr("What was sent", 0, ImHashData(&first, sizeof(first), Body().ID)));
    }

    void Press(const char* button) { Activate(Body().GetID(button)); }
    void PressInRow(const char* label, const char* button) {
        InEveryTable([&](ImGuiID table) { return ImHashStr(button, 0, ImHashStr(label, 0, table)); });
    }
    void UseReport() {
        InEveryTable([](ImGuiID table) { return ImHashStr("Use this report", 0, table); });
    }
    void UseLog(int index) {
        InEveryTable([&](ImGuiID table) { return ImHashStr("Use this log", 0, ImHashData(&index, sizeof(index), table)); });
    }
    bool Asking() const { return ui_.Popup() != nullptr; }
    void PressInPopup(const char* button) {
        CHECK(Asking());
        if (Asking()) {
            Activate(ui_.Popup()->GetID(button));
        }
    }

    const std::string& text() const { return text_; }
    std::vector<std::string> Saved() const {
        std::vector<std::string> texts;
        for (const auto& [name, contents] : ReadTree(reports())) {
            CHECK(name.starts_with("tsr_report_") && name.ends_with(".txt"));
            texts.push_back(contents);
        }
        return texts;
    }
    void ForgetSaved() { CHECK(Remove(reports())); }

    std::vector<std::string> log;

private:
    fs::path logs() const { return folder_.path() / "logs"; }
    fs::path reports() const { return logs() / "reports"; }

    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            ui_.Frame([this] { launcher_->Frame(); });
        }
    }
    void Captured(const std::function<void()>& draw) {
        ImGui::LogToBuffer();
        draw();
        text_ = ui_.context().LogBuffer.c_str();
        std::erase(text_, '\r');
        ImGui::LogFinish();
    }
    ImGuiWindow& Body() const {
        ImGuiWindow* window = ui_.Window("##page_body");
        if (!window) {
            throw std::runtime_error("no page is shown");
        }
        return *window;
    }
    void Activate(ImGuiID control) {
        ImGui::ActivateItemByID(control);
        Frames(2);
    }
    // A page numbers its tables of rows as it draws them; an ID that no table has presses nothing.
    void InEveryTable(const std::function<ImGuiID(ImGuiID table)>& control) {
        constexpr int kMostTables = 32;
        for (int i = 0; i < kMostTables; ++i) {
            Activate(control(Body().GetID(("##rows" + std::to_string(i)).c_str())));
        }
    }

    TempFolder folder_;
    Environment service_;
    HeadlessUi ui_;
    trg::MemorySettings settings_;
    trg::Fonts fonts_;
    InstallFailureNotice notice_;
    std::unique_ptr<IncidentPage> page_;
    std::unique_ptr<trg::Launcher> launcher_;
    std::string text_;
};

inline InstallResult Attempt(const Files& game, InstallSource from = kFolder) {
    const Port port;
    return LabInstall(port, from, Put(port, from, "game", game), kBase);
}
inline const InstallResult& RefusedEdition() {
    static const InstallResult result = Attempt(TheEdition());
    return result;
}

inline PrivateFacts Private() {
    PrivateFacts facts;
    facts.user_names = {"ana.silva"};
    facts.machine_names = {"DESKTOP-ANA7"};
    facts.profile_folders = {"C:\\Users\\ana.silva"};
    return facts;
}
inline IncidentPackage PackageOf(const AttemptReport& attempt) {
    std::optional<IncidentPackage> package = BuildAttemptPackage(AttemptDescription(attempt), attempt, Installed(), Private());
    if (!package) {
        throw std::runtime_error("no report");
    }
    return std::move(*package);
}
inline AttemptReport AttemptOf(const InstallResult& result) {
    const std::shared_ptr<const AttemptReport> attempt = ReportOfAttempt(result, kRunningLog);
    if (!attempt) {
        throw std::runtime_error("the attempt left no report: " + result.detail);
    }
    return *attempt;
}

// Where each run of hexadecimal digits begins and ends; next to every other character there is an empty one.
inline Ranges HexRuns(std::string_view text) {
    const auto digit = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); };
    Ranges runs;
    for (size_t at = 0; at < text.size();) {
        size_t end = at;
        while (end < text.size() && digit(text[end])) {
            ++end;
        }
        runs.emplace_back(at, end);
        at = end + 1;
    }
    return runs;
}
// A version in param.sfo can be all digits. The report shows the first ones of a long one and says how long it is.
inline bool IsCutVersion(std::string_view text, size_t at, size_t end) {
    const std::string_view before = text.substr(0, at);
    const bool version = before.ends_with("APP_VER: ") || before.ends_with("APP_VER ") || before.ends_with("VERSION: ") || before.ends_with("VERSION ");
    return version && text.substr(end).starts_with("... (");
}
inline bool FitsHash(std::string_view text, size_t at, size_t end) { return end - at <= 64 || IsCutVersion(text, at, end); }

inline std::set<std::string> HashesIn(std::string_view text) {
    std::set<std::string> hashes;
    for (const auto& [at, end] : HexRuns(text)) {
        const bool fits = FitsHash(text, at, end);
        if (!fits) {
            const std::string_view before = text.substr(0, at);
            std::printf("  %zu hexadecimal digits in a row after \"%s\"\n", end - at, std::string(before.substr(before.rfind('\n') + 1)).c_str());
        }
        CHECK(fits);
        if (end - at == 64) {
            hashes.emplace(text.substr(at, 64));
        }
    }
    return hashes;
}

} // namespace edition
