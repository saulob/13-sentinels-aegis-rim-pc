// The Bug Report page's My Reports in TRG's launcher, used with a simulated mouse, keyboard and controller against a
// report service inside the test. The frames are never shown and no connection is opened.
#include "install_fixture.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <thread>

#include "drawn_text.h"
#include "headless_ui.h"
#include "incident_page.h"
#include "launcher_quit.h"
#include "report_service.h"
#include "trg/launcher.h"
#include "trg/platform.h"

using namespace fixture;
using namespace tsr;

namespace {

enum class Input { kMouse, kKeyboard, kController };
constexpr Input kInputs[] = {Input::kMouse, Input::kKeyboard, Input::kController};
constexpr const char* kInputNames[] = {"mouse", "keyboard", "controller"};
constexpr float kScales[] = {1.0f, 1.5f, 2.25f};
constexpr ImVec2 kWindowSizes[] = {{1280, 720}, {900, 560}, {853, 440}};
constexpr ImVec2 kEverythingInView = {1400, 5000};

constexpr char kStatus[] = "/v1/reports/status", kFeedback[] = "/v1/reports/feedback";
constexpr char kFirst[] = "13S-AAAAAA", kSecond[] = "13S-BBBBBB", kThird[] = "13S-CCCCCC";
constexpr char kYes[] = "Yes, fixed", kNo[] = "No, still happening", kQuestion[] = "Did this fix the issue?";
constexpr char kConfirmed[] = "You confirmed that this issue is fixed", kStill[] = "You reported that the issue is still happening";
constexpr char kNewReply[] = "A report has a new reply", kNewStatus[] = "A report has an update";
const std::string kReceipt(64, 'c');

int Unseen(const ReportHistory& history) {
    return int(std::count_if(history.reports().begin(), history.reports().end(),
                             [](const TrackedReport& report) { return report.unseen || report.message_unseen; }));
}

ImGuiKey Confirm(Input input) { return input == Input::kController ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter; }
ImGuiKey Right(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadRight : ImGuiKey_RightArrow; }
ImGuiKey Down(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow; }

// The user folder of one PC and the service it reports to; both outlive a launcher.
struct World {
    World() { AddLog("13_sentinels_aegis_rim_011.log"); }

    fs::path logs() const { return folder.path() / "logs"; }
    void AddLog(const char* name) const { Write(logs() / name, "[run] 2026-12-20T01:45:44\nLauncher: closed, starting the game\nRuntime: a line\n"); }

    // Sent earlier from this PC; everything about it was seen.
    void Sent(const std::string& ticket, const std::string& status = "new", const std::string& message = "", int64_t submitted = 100) {
        TrackedReport report;
        report.ticket = ticket;
        report.receipt = kReceipt;
        report.submitted_at = submitted;
        report.description = "PRIVATE-DESCRIPTION of " + ticket;
        report.status = status;
        report.status_updated_at = 1000;
        report.player_message = message;
        ReportHistory history = Saved();
        CHECK(history.Add(report));
        service.Put({ticket, kReceipt, status, 1000, message, "", ""});
    }
    ReportHistory Saved() const {
        ReportHistory history(folder.path() / kReportHistoryFile);
        history.Load();
        return history;
    }
    TrackedReport Saved(std::string_view ticket) const {
        const ReportHistory history = Saved();
        for (const TrackedReport& report : history.reports()) {
            if (report.ticket == ticket) return report;
        }
        return {};
    }

    TempFolder folder;
    ReportService service;
};

struct Button {
    std::string name;
    std::vector<ImGuiID> ids; // one for each place it can be in
};

// A launcher with the Bug Report page as launcher.cpp sets it up; making another over the same World is a restart.
class ReportsLauncher {
public:
    explicit ReportsLauncher(const World& world, float scale = 1.0f, ImVec2 size = kEverythingInView)
        : url_(kBugReportUrlVariable, "https://reports.example"), scale_(scale), ui_(size, scale) {
        page_ = std::make_unique<IncidentPage>(IncidentPage::Places{world.logs(), {}, world.folder.path(), {},
                                                                    [this](const std::string& line) { log.push_back(line); },
                                                                    world.service.Transport()});
        trg::LauncherConfig config;
        config.settings = &settings_;
        config.theme = trg::Theme::Midnight();
        config.fonts = trg::LoadSystemFonts(trg::layout::kTextBody);
        trg::Page play, report;
        play.name = "Play";
        play.draw = [](trg::Ui&) {};
        report.name = "Bug Report";
        report.draw = [this](trg::Ui& ui) {
            ReportFacts facts;
            facts.launcher_version = "0.2.0";
            facts.game_build = "CUSA19610 1.02 USA";
            page_->Draw(ui, facts);
        };
        report.needs_attention = [this] { return page_->HasReportUpdates(); };
        config.pages.push_back(std::move(play));
        config.pages.push_back(std::move(report));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }

    void Frames(int count, float seconds = 1.0f / 60.0f) {
        for (int i = 0; i < count; ++i) {
            if (each_frame) each_frame();
            ui_.Frame([this] {
                const trg::Result result = launcher_->Frame();
                plays += result == trg::Result::kPlay;
                quits += result == trg::Result::kQuit && LauncherQuitAllowed(ImGui::IsKeyPressed(ImGuiKey_Escape, false));
            }, seconds);
        }
    }
    template <typename Condition> void Until(Condition&& condition) {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!condition()) {
            if (std::chrono::steady_clock::now() > limit) throw std::runtime_error("the page's work did not end");
            Frames(1);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    void Go(const char* page) {
        launcher_->GoToPage(launcher_->FindPage(page));
        Frames(3);
    }
    ImGuiWindow& Body() const {
        ImGuiWindow* window = ui_.Window("##page_body");
        if (!window) throw std::runtime_error("no page is shown");
        return *window;
    }
    // What the player can read now.
    std::string Text() {
        SettleLetters();
        return LettersInView(Body());
    }
    bool Shows(std::string_view part) { return Tells(Text(), part); }
    // What the sidebar's dot asks of the page.
    bool Marked() { return page_->HasReportUpdates(); }

    static Button OnPage(ImGuiWindow& body, const char* label) { return {label, {body.GetID(label)}}; }
    Button Refresh() const { return OnPage(Body(), "Refresh"); }
    Button InCard(const char* label, int index = 0) const { return {label, {ImHashStr(label, 0, Card(index))}}; }
    Button HideDetails(int index = 0) const { return {"Hide details", {ImHashStr("Hide details", 0, ImHashStr("##summary", 0, Card(index)))}}; }
    Button ViewDetails(int index = 0) const {
        return InRows("View details", [&](ImGuiID rows) { return ImHashData(&index, sizeof(index), rows); });
    }
    Button Show(const char* notice) const {
        return InRows("Show", [&](ImGuiID rows) { return ImHashStr(notice, 0, rows); });
    }

    // Gives the button the focus and returns where it is; nothing when the page has no such button.
    std::optional<ImRect> Find(ImGuiWindow& window, const Button& button) {
        for (const ImGuiID id : button.ids) {
            ImGui::FocusWindow(&window);
            ImGui::SetNavID(id, ImGuiNavLayer_Main, 0, ImRect());
            Frames(1);
            const ImGuiContext& g = ui_.context();
            if (g.NavId == id && g.NavIdIsAlive && g.NavWindow == &window) {
                focused_ = id;
                return ImGui::WindowRectRelToAbs(&window, window.NavRectRel[ImGuiNavLayer_Main]);
            }
        }
        return std::nullopt;
    }
    bool Has(const Button& button) { return Find(Body(), button).has_value(); }
    ImRect Reveal(const Button& button) {
        const About looking("looking for " + button.name);
        std::optional<ImRect> box = Find(Body(), button);
        REQUIRE(box.has_value());
        const ImRect view = Body().InnerRect;
        if (box->Min.y < view.Min.y || box->Max.y > view.Max.y) {
            ImGui::SetScrollY(&Body(), Body().Scroll.y + box->Min.y - view.Min.y - 30 * scale_);
            Frames(3);
            box = Find(Body(), button);
            REQUIRE(box.has_value());
        }
        return *box;
    }
    void MoveMouse(ImVec2 at) {
        for (const ImVec2 to : {ImVec2(1, 1), at}) {
            ImGui::GetIO().AddMousePosEvent(to.x, to.y);
            Frames(2);
        }
    }
    void Click(ImVec2 at) {
        MoveMouse(at);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        Frames(2);
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        Frames(3);
    }
    void Key(ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        Frames(2);
        ImGui::GetIO().AddKeyEvent(key, false);
        Frames(3);
    }
    void Press(const Button& button, Input input = Input::kMouse) {
        const ImRect box = Reveal(button);
        if (input == Input::kMouse) return Click(box.GetCenter());
        ImGui::SetNavCursorVisible(true);
        Key(Confirm(input));
    }
    bool Disabled(const Button& button) {
        const ImVec2 center = Reveal(button).GetCenter();
        const ImGuiID id = focused_;
        MoveMouse(center);
        return ui_.context().HoveredId == id && ui_.context().HoveredIdIsDisabled;
    }
    ImGuiID Focused() const { return ui_.context().NavId; }
    // How far the focused control reaches out of what is shown of the page.
    float FocusOutOfView() const {
        const ImRect box = ImGui::WindowRectRelToAbs(&Body(), Body().NavRectRel[ImGuiNavLayer_Main]), view = Body().InnerRect;
        return std::max({0.0f, view.Min.x - box.Min.x, view.Min.y - box.Min.y, box.Max.x - view.Max.x, box.Max.y - view.Max.y});
    }

    ImGuiWindow* Popup() const { return ui_.Popup(); }
    void Answer(const char* answer, Input input = Input::kMouse) { Press(InCard(answer), input); }
    void PressRefresh(const World& world) {
        const size_t before = world.service.Count(kStatus);
        Press(Refresh());
        Until([&] { return world.service.Count(kStatus) == before + 1 && Has(Refresh()); });
    }

    std::vector<std::string> log;
    std::function<void()> each_frame;
    int plays = 0, quits = 0;

private:
    ImGuiID Card(int index) const { return ImHashData(&index, sizeof(index), Body().ID); }
    // A page numbers its tables of rows as it draws them.
    Button InRows(const char* label, const std::function<ImGuiID(ImGuiID rows)>& scope) const {
        constexpr int kMostTables = 12;
        Button button{label, {}};
        for (int i = 0; i < kMostTables; ++i) button.ids.push_back(ImHashStr(label, 0, scope(Body().GetID(("##rows" + std::to_string(i)).c_str()))));
        return button;
    }
    // Letters are known by their place in the fonts' texture, which must not change in the frame they are read from.
    void SettleLetters() {
        for (int i = 0; i < 10; ++i) {
            const int texture = ImGui::GetIO().Fonts->TexData->UniqueID;
            Frames(1);
            if (ImGui::GetIO().Fonts->TexData->UniqueID == texture) return;
        }
    }

    Environment url_;
    float scale_;
    HeadlessUi ui_;
    trg::MemorySettings settings_;
    std::unique_ptr<IncidentPage> page_;
    std::unique_ptr<trg::Launcher> launcher_;
    ImGuiID focused_ = 0;
};

// Whether the launcher asks or sends anything while nobody presses a button: hours on every page, and a restart.
bool ContactsTheServiceAlone(const World& world, const std::function<void(ReportsLauncher&)>& change = {}) {
    const size_t before = world.service.Count();
    for (int start = 0; start < 2; ++start) {
        ReportsLauncher launcher(world);
        launcher.Go("Bug Report");
        if (change) change(launcher);
        for (const char* page : {"Bug Report", "Play", "Bug Report"}) {
            launcher.Go(page);
            launcher.Frames(120, 60.0f);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        launcher.each_frame = {};
    }
    return world.service.Count() != before;
}

void NothingByItself() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
    world.Sent(kSecond, "investigating", "Which save?");
    ReportHistory history = world.Saved();
    CHECK(history.Apply({{kSecond, "closed", 5000, "", "Bye"}}) && history.Save());
    CHECK(!ContactsTheServiceAlone(world));
    CHECK(world.service.Count() == 0);

    // Counter-proof: a page that refreshes on its own is noticed.
    CHECK(ContactsTheServiceAlone(world, [](ReportsLauncher& launcher) {
        launcher.each_frame = [refresh = launcher.Refresh().ids[0]] { ImGui::ActivateItemByID(refresh); };
    }));
}

void NewReply() {
    World world;
    world.Sent(kFirst);
    ReportsLauncher launcher(world);
    CHECK(!launcher.Marked());
    launcher.Go("Bug Report");
    CHECK(!launcher.Shows(kNewReply) && !launcher.Shows("New reply"));
    world.service.Set(kFirst, "investigating", "Which save were you loading?");
    launcher.PressRefresh(world);
    CHECK(launcher.Marked());
    CHECK(launcher.Shows(kNewReply) && launcher.Shows("New reply") && !launcher.Shows("Updated"));
    CHECK(!launcher.Shows("Which save were you loading?"));

    launcher.Press(launcher.ViewDetails());
    CHECK(launcher.Shows("Message from developer") && launcher.Shows("Which save were you loading?") && launcher.Shows("New reply"));
    CHECK(!launcher.Marked() && !launcher.Shows(kNewReply));
    CHECK(!world.Saved().HasUnseenMessage());
    launcher.Press(launcher.HideDetails());
    CHECK(!launcher.Shows("New reply") && !launcher.Shows("Message from developer"));
}

void NewStatus() {
    World world;
    world.Sent(kFirst, "new", "We are on it.");
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");
    world.service.Set(kFirst, "cannot_reproduce", "We are on it.");
    launcher.PressRefresh(world);
    CHECK(launcher.Shows(kNewStatus) && launcher.Shows("Updated") && launcher.Shows("Cannot reproduce") && !launcher.Shows("New reply"));
    CHECK(launcher.Marked());
    launcher.Press(launcher.Show(kNewStatus));
    CHECK(launcher.Shows("We are on it.") && !launcher.Shows(kNewStatus) && !launcher.Shows("New reply"));
    CHECK(Unseen(world.Saved()) == 0);
}

void UnreadRepliesFirst() {
    World world;
    world.Sent(kFirst, "new", "", 300);
    world.Sent(kSecond, "new", "", 200);
    world.Sent(kThird, "new", "", 100);
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");
    world.service.Set(kSecond, "investigating", "Older reply");
    world.service.Set(kThird, "investigating", "");
    world.service.Set(kThird, "investigating", "Newer reply");
    world.service.Set(kFirst, "closed");
    world.service.Set(kFirst, "closed", "", "0.2.0");
    world.service.Set(kFirst, "fixed", "", "0.2.0");
    launcher.PressRefresh(world);
    CHECK(Unseen(world.Saved()) == 3);
    launcher.Press(launcher.Show(kNewReply));
    CHECK(launcher.Shows("Newer reply") && !launcher.Shows("Older reply"));
    CHECK(!world.Saved(kThird).message_unseen && world.Saved(kSecond).message_unseen && world.Saved(kFirst).unseen);
    launcher.Press(launcher.Show(kNewReply));
    CHECK(launcher.Shows("Older reply") && !launcher.Shows("Newer reply"));
    CHECK(!world.Saved(kSecond).message_unseen && world.Saved(kFirst).unseen);
    launcher.Press(launcher.Show(kNewStatus));
    CHECK(Unseen(world.Saved()) == 0 && !launcher.Shows(kNewStatus) && !launcher.Shows(kNewReply));
}

// Whether an unread reply is still unread after the launcher was looked at without opening the report.
bool StaysUnread(const World& world, const std::function<void()>& change = {}) {
    {
        ReportsLauncher launcher(world);
        launcher.each_frame = change;
        for (const char* page : {"Bug Report", "Play", "Bug Report"}) {
            launcher.Go(page);
            launcher.Frames(30, 1.0f);
        }
        launcher.each_frame = {};
    }
    ReportsLauncher again(world);
    again.Go("Bug Report");
    return again.Shows(kNewReply) && again.Marked() && world.Saved(kFirst).message_unseen;
}

void ReadOnlyWhenOpened() {
    World world;
    world.Sent(kFirst);
    world.Sent(kSecond);
    ReportHistory history = world.Saved();
    CHECK(history.Apply({{kFirst, "investigating", 5000, "", "Which save?"}}) && history.Save());
    CHECK(StaysUnread(world));
    {
        ReportsLauncher launcher(world);
        launcher.Go("Bug Report");
        const bool first_on_top = world.Saved().reports().front().ticket == kFirst;
        launcher.Press(launcher.ViewDetails(first_on_top ? 1 : 0));
        CHECK(launcher.Shows(kNewReply) && world.Saved(kFirst).message_unseen);
    }
    // Counter-proof: a page that marks the message read without opening it is noticed.
    CHECK(!StaysUnread(world, [&world] {
        ReportHistory saved = world.Saved();
        if (saved.MarkSeen(kFirst)) saved.Save();
    }));
}

void AnswerYes() {
    for (const Input input : kInputs) {
        const About using_input(kInputNames[int(input)]);
        World world;
        world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
        {
            ReportsLauncher launcher(world);
            launcher.Go("Bug Report");
            CHECK(launcher.Shows("Awaiting player test"));
            launcher.Press(launcher.ViewDetails(), input);
            CHECK(launcher.Shows("Please try 0.2.0.") && launcher.Shows(kQuestion));
            launcher.Press(launcher.InCard(kYes), input);
            CHECK(!launcher.Popup());
            launcher.Until([&] { return launcher.Shows(kConfirmed); });
            CHECK(!launcher.Shows(kQuestion) && !launcher.Has(launcher.InCard(kYes)) && !launcher.Has(launcher.InCard(kNo)));
            CHECK(!launcher.Has(launcher.InCard("Send a new report")));
            CHECK(world.service.Stored(kFirst).feedback == kTestFixed && world.service.Count(kFeedback) == 1 && world.service.Count() == 1);
            CHECK(launcher.plays == 0 && launcher.quits == 0);
        }
        ReportsLauncher again(world);
        again.Go("Bug Report");
        again.Press(again.ViewDetails());
        CHECK(again.Shows(kConfirmed) && !again.Shows(kQuestion) && !again.Has(again.InCard(kYes)));
        CHECK(world.service.Count() == 1);
    }
}

void AnswerNo() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");

    const std::string typed = "It froze in another place";
    launcher.Press(ReportsLauncher::OnPage(launcher.Body(), "##description"));
    ImGui::GetIO().AddInputCharactersUTF8(typed.c_str());
    launcher.Frames(3);
    const std::string counter = std::to_string(typed.size()) + " / " + std::to_string(kMostDescriptionCharacters);
    CHECK(launcher.Shows(counter));

    launcher.Press(launcher.ViewDetails());
    launcher.Answer(kNo);
    launcher.Until([&] { return launcher.Shows(kStill); });
    CHECK(world.service.Stored(kFirst).feedback == kTestNotFixed && !launcher.Shows(kQuestion));

    constexpr char kNewLog[] = "13_sentinels_aegis_rim_012.log";
    world.AddLog(kNewLog);
    CHECK(!launcher.Shows(kNewLog));
    launcher.Press(launcher.InCard("Send a new report"));
    CHECK(launcher.Shows(kNewLog) && launcher.Shows(counter) && !launcher.Popup());
    launcher.Frames(60);
    CHECK(world.service.Count("/v1/reports") == 0 && world.service.Count() == 1);
    CHECK(launcher.Shows(kStill));
}

void WhileSending() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");
    launcher.Press(launcher.ViewDetails());
    CHECK(!launcher.Disabled(launcher.InCard(kYes)));
    world.service.Hold();
    launcher.Answer(kYes);
    launcher.Until([&] { return world.service.Count(kFeedback) == 1; });
    launcher.Frames(60);
    CHECK(launcher.Shows("Sending your answer...") && !launcher.Shows(kConfirmed));
    for (const char* button : {kYes, kNo}) {
        CHECK(launcher.Disabled(launcher.InCard(button)));
        for (const Input input : kInputs) launcher.Press(launcher.InCard(button), input);
        CHECK(!launcher.Popup());
    }
    CHECK(world.service.Count() == 1);
    for (const ReportService::Call& call : world.service.Calls()) CHECK(call.thread != std::this_thread::get_id());
    world.service.Release();
    launcher.Until([&] { return launcher.Shows(kConfirmed); });
    CHECK(!launcher.Shows("Sending your answer...") && world.service.Count() == 1);
}

void ClosedWhileSending() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
    {
        ReportsLauncher launcher(world);
        launcher.Go("Bug Report");
        launcher.Press(launcher.ViewDetails());
        world.service.Hold();
        launcher.Answer(kYes);
        launcher.Until([&] { return world.service.Count(kFeedback) == 1; });
    }
    world.service.Release();
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (world.service.Stored(kFirst).feedback.empty() && std::chrono::steady_clock::now() < limit) std::this_thread::yield();
    CHECK(world.service.Stored(kFirst).feedback == kTestFixed);
    ReportsLauncher again(world);
    again.Go("Bug Report");
    again.Press(again.ViewDetails());
    CHECK(again.Shows(kQuestion));
    again.PressRefresh(world);
    CHECK(again.Shows(kConfirmed) && !again.Shows(kQuestion) && world.service.Count(kFeedback) == 1);
}

void LostReply() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");
    launcher.Press(launcher.ViewDetails());
    world.service.LoseReplies(true);
    launcher.Answer(kYes);
    launcher.Until([&] { return launcher.Shows("Your answer was not confirmed"); });
    CHECK(launcher.Shows(kQuestion) && !launcher.Shows(kConfirmed) && PlayerTestOf(world.Saved(kFirst)) == PlayerTest::kAwaitingAnswer);
    launcher.Frames(120, 60.0f);
    CHECK(world.service.Count() == 1);
    world.service.LoseReplies(false);
    launcher.Answer(kYes);
    launcher.Until([&] { return launcher.Shows(kConfirmed); });
    CHECK(!launcher.Shows("was not confirmed") && world.service.Count(kFeedback) == 2);
    CHECK(PlayerTestOf(world.Saved(kFirst)) == PlayerTest::kConfirmedFixed);
}

void AnsweredElsewhere() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");
    launcher.Press(launcher.ViewDetails());
    world.service.LoseReplies(true);
    launcher.Answer(kNo);
    launcher.Until([&] { return launcher.Shows("Your answer was not confirmed"); });
    world.service.LoseReplies(false);
    launcher.Answer(kYes);
    launcher.Until([&] { return launcher.Shows("already answered"); });
    CHECK(launcher.Shows(kStill) && !launcher.Shows(kQuestion) && world.service.Stored(kFirst).feedback == kTestNotFixed);
}

void ChangedRequest() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");
    launcher.Press(launcher.ViewDetails());
    world.service.Set(kFirst, kAwaitingPlayerTest, "Please try 0.2.1.");
    launcher.Answer(kYes);
    launcher.Until([&] { return launcher.Shows("The developer changed this request"); });
    CHECK(launcher.Shows(kQuestion) && world.service.Stored(kFirst).feedback.empty());
    launcher.PressRefresh(world);
    CHECK(launcher.Shows("Please try 0.2.1.") && launcher.Shows(kQuestion) && !launcher.Shows("The developer changed this request"));
    launcher.Answer(kYes);
    launcher.Until([&] { return launcher.Shows(kConfirmed); });

    world.service.Set(kFirst, kAwaitingPlayerTest, "And now 0.2.2?");
    launcher.PressRefresh(world);
    CHECK(launcher.Shows("And now 0.2.2?") && launcher.Shows(kQuestion) && !launcher.Shows(kConfirmed));
    launcher.Answer(kNo);
    launcher.Until([&] { return launcher.Shows(kStill); });
    CHECK(world.service.Count(kFeedback) == 3);
}

void ServiceTrouble() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");
    launcher.Press(launcher.ViewDetails());
    for (const HttpFailure failure : {HttpFailure::kUnreachable, HttpFailure::kTimedOut}) {
        world.service.Fail(failure);
        launcher.PressRefresh(world);
        CHECK(launcher.Shows("Could not check for updates") && launcher.Shows("The last known status is shown."));
        CHECK(launcher.Shows("Please try 0.2.0.") && launcher.Shows(kQuestion) && !launcher.Shows("No longer available"));
    }
    launcher.Answer(kYes);
    launcher.Until([&] { return launcher.Shows("Your answer was not confirmed"); });
    CHECK(launcher.Has(launcher.InCard(kYes)) && world.service.Stored(kFirst).feedback.empty());

    world.service.Fail(HttpFailure::kNone);
    world.service.BeforeTestRequests(true);
    launcher.Answer(kYes);
    launcher.Until([&] { return launcher.Shows("cannot take answers yet"); });
    CHECK(launcher.Shows(kQuestion) && world.Saved().reports().size() == 1 && world.Saved(kFirst).receipt == kReceipt);
}

void NoLongerAvailable() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "Please try 0.2.0.");
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");
    world.service.Delete(kFirst);
    launcher.PressRefresh(world);
    CHECK(launcher.Shows("No longer available"));
    launcher.Press(launcher.ViewDetails());
    CHECK(launcher.Shows("This report was removed from the online service") && launcher.Shows("Please try 0.2.0.") && !launcher.Shows(kQuestion));
    CHECK(world.Saved(kFirst).unavailable && launcher.Has(launcher.InCard("Remove from this PC")));
}

void EverySize() {
    const std::string lines[] = {"Obrigado! A correção está na versão 0.2.0.", "1. Install 0.2.0 and load the same save.",
                                 "2. Play the second battle until the first wave ends.", "3. Tell me here whether it still freezes.",
                                 "AVeryLongWordWithoutAnySpaceThatHasToBeBrokenSomewhereBecauseNoWindowIsWideEnoughForAllOfItAtOnceEvenOnABigScreen", "Última linha"};
    std::string message;
    for (const std::string& line : lines) message += (message.empty() ? "" : "\n") + line;
    for (const float scale : kScales) {
        for (const ImVec2 size : kWindowSizes) {
            const About window(std::to_string(int(size.x)) + "x" + std::to_string(int(size.y)) + " at " + std::to_string(int(scale * 100)) + "%");
            World world;
            world.Sent(kFirst, kAwaitingPlayerTest, message);
            ReportsLauncher launcher(world, scale, size);
            launcher.Go("Bug Report");
            launcher.Press(launcher.ViewDetails());

            const auto in_view = [&](const Button& button) {
                const ImRect box = launcher.Reveal(button);
                ImRect view = launcher.Body().InnerRect;
                view.Expand(1.0f);
                return view.Contains(box);
            };
            CHECK(in_view(launcher.HideDetails()));
            for (const char* label : {kYes, kNo, "What was sent", "Remove from this PC"}) {
                const About button(label);
                CHECK(in_view(launcher.InCard(label)));
            }

            std::string seen;
            const ImGuiWindow& body = launcher.Body();
            for (float y = 0; y <= body.ScrollMax.y; y += body.InnerRect.GetHeight() * 0.3f) {
                ImGui::SetScrollY(&launcher.Body(), y);
                launcher.Frames(2);
                seen += launcher.Text() + "\n";
            }
            for (const std::string& line : lines) {
                const About reading(line);
                CHECK(Tells(seen, line));
            }

            for (const Input input : {Input::kKeyboard, Input::kController}) {
                const About walking(kInputNames[int(input)]);
                launcher.Reveal(launcher.InCard(kYes));
                ImGui::SetNavCursorVisible(true);
                launcher.Key(Right(input));
                if (launcher.Focused() != launcher.InCard(kNo).ids[0]) {
                    launcher.Reveal(launcher.InCard(kYes));
                    ImGui::SetNavCursorVisible(true);
                    launcher.Key(Down(input));
                }
                CHECK(launcher.Focused() == launcher.InCard(kNo).ids[0] && launcher.FocusOutOfView() <= 2.0f);
                launcher.Key(Down(input));
                CHECK(launcher.Focused() != launcher.InCard(kNo).ids[0] && launcher.FocusOutOfView() <= 2.0f);
            }

            launcher.Press(launcher.InCard(kNo));
            launcher.Until([&] { return launcher.Has(launcher.InCard("Send a new report")); });
            CHECK(in_view(launcher.InCard("Send a new report")));
            launcher.Press(launcher.InCard("Send a new report"));
            CHECK(launcher.Shows("1. Report the problem"));
        }
    }
}

void NothingPrivateInTheLog() {
    World world;
    world.Sent(kFirst, kAwaitingPlayerTest, "PRIVATE-MESSAGE");
    ReportsLauncher launcher(world);
    launcher.Go("Bug Report");
    launcher.PressRefresh(world);
    launcher.Press(launcher.ViewDetails());
    world.service.Fail(HttpFailure::kUnreachable);
    launcher.Answer(kYes);
    launcher.Until([&] { return launcher.Shows("Your answer was not confirmed"); });
    CHECK(!launcher.log.empty());
    for (const std::string& line : launcher.log) {
        CHECK(line.find(kReceipt) == std::string::npos && line.find("PRIVATE") == std::string::npos);
    }
}

constexpr Scenario kScenarios[] = {
    {1, "nothing is asked or sent by itself, and a page that did would be noticed", NothingByItself},
    {2, "a new reply: sidebar, notice, list, and read once opened", NewReply},
    {3, "a new status without a message is an update", NewStatus},
    {4, "the notice opens unread replies first, one report at a time", UnreadRepliesFirst},
    {5, "a reply stays unread until its report is opened, and a page that lost it would be noticed", ReadOnlyWhenOpened},
    {6, "Yes, fixed by mouse, keyboard and controller; never asked again", AnswerYes},
    {7, "No, still happening, then a new report: text kept, logs refreshed, nothing sent", AnswerNo},
    {8, "while an answer is on its way: no second one, and the launcher goes on drawing", WhileSending},
    {9, "the launcher closed while an answer is on its way", ClosedWhileSending},
    {10, "a reply lost after the service kept the answer", LostReply},
    {11, "the other answer after a lost reply: the first one counts", AnsweredElsewhere},
    {12, "a changed request, and a new one after an answer", ChangedRequest},
    {13, "service offline, slow, or from before test requests", ServiceTrouble},
    {14, "a report deleted online", NoLongerAvailable},
    {15, "100, 150 and 225%, small windows, long messages, focus kept in view", EverySize},
    {16, "no receipt, message or description in the launcher's log", NothingPrivateInTheLog},
};

} // namespace

int main() { return RunScenarios("bug report page", kScenarios); }
