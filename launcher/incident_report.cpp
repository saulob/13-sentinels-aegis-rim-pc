#include "incident_report.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <system_error>

#include "json_lite.h"
#include "localization/ui_text.h"
#include "utf8.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace tsr {
namespace fs = std::filesystem;
namespace {

constexpr std::string_view kLogPrefix = "13_sentinels_aegis_rim_";
constexpr std::string_view kLogSuffix = ".log";
constexpr char kNoLogName[] = "13_sentinels_aegis_rim_000.log"; // the service asks for a name even when no log was opened
constexpr size_t kFewestLogDigits = 3, kMostLogDigits = 10;
constexpr size_t kLogsLookedAt = 200;
constexpr size_t kMostMetadataCharacters = 64, kMostDetailCharacters = 96;
constexpr std::string_view kTicketPrefix = "13S-";
constexpr std::string_view kTicketAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
constexpr size_t kTicketLength = 10, kSha256Length = 64;
constexpr size_t kSessionHeadBytes = 128 * 1024;
constexpr uint64_t kSessionBytes = 4 * 1024 * 1024; // refused installations can stand in front of the game's first line

// src/loader.c, launcher/launcher.cpp and src/runtime_thread.c write these.
constexpr std::string_view kGameStartMarks[] = {"Launcher: closed, starting the game", "TSR: game build"};
constexpr std::string_view kLauncherClosedMark = "Launcher: closed";
constexpr std::string_view kGuestCodeMark = "Runtime: guest thread '";

constexpr char kDescriptionKey[] = "description";
constexpr char kLogTextKey[] = "log_text";

struct FieldName {
    std::string_view key;
    std::string_view label;
};
constexpr FieldName kFieldNames[] = {
    {kDescriptionKey, "Description"},
    {"launcher_version", "Launcher version"},
    {"game_build", "Game build"},
    {"game_version", "Game version"},
    {"cusa", "CUSA"},
    {"eboot_sha256", "Executable SHA-256"},
    {"operating_system", "Operating system"},
    {"renderer", "Renderer"},
    {"gpu", "Graphics card"},
    {"driver", "Driver"},
    {"render_resolution", "Render resolution"},
    {"log_file", "Selected log"},
    {"log_clipped", "Log shortened"},
    {kLogTextKey, "Log after privacy filtering"},
};

constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

bool IsGameLogName(std::string_view name) {
    if (!name.starts_with(kLogPrefix) || !name.ends_with(kLogSuffix)) return false;
    name.remove_prefix(kLogPrefix.size());
    name.remove_suffix(kLogSuffix.size());
    return name.size() >= kFewestLogDigits && name.size() <= kMostLogDigits &&
           std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

struct Session {
    LogActivity activity = LogActivity::kLauncher;
    bool closed_in_launcher = false;
};

Session ReadSession(const fs::path& file) {
    constexpr size_t kMarkBytes = 64; // a mark can stand across two blocks
    bool started = false, closed = false;
    std::string text;
    for (uint64_t at = 0; at < kSessionBytes; at += kSessionHeadBytes) {
        const std::string block = ReadLogPart(file, at, kSessionHeadBytes);
        text = text.substr(text.size() - std::min(text.size(), kMarkBytes)) + block;
        const auto holds = [&](std::string_view mark) { return text.find(mark) != std::string::npos; };
        if (holds(kGuestCodeMark)) return {LogActivity::kGameplay, false};
        started = started || std::any_of(std::begin(kGameStartMarks), std::end(kGameStartMarks), holds);
        closed = closed || holds(kLauncherClosedMark);
        if (block.size() < kSessionHeadBytes) break;
    }
    return started ? Session{LogActivity::kGameStarted, false} : Session{LogActivity::kLauncher, closed};
}

std::time_t SystemTimeOf(fs::file_time_type written) {
    const auto system = std::chrono::system_clock::now() +
                        std::chrono::duration_cast<std::chrono::system_clock::duration>(written - fs::file_time_type::clock::now());
    return std::chrono::system_clock::to_time_t(system);
}

struct Candidate {
    fs::path path;
    std::string name;
    fs::file_time_type written;
    uintmax_t bytes = 0;
    bool running = false;
};

bool IsRunningLog(const fs::path& file, const fs::path& running_log) {
    std::error_code ec;
    return !running_log.empty() && (file == running_log || fs::equivalent(file, running_log, ec));
}

// A directory listing lags behind a file that is still open, so the running log is asked for its own size and time.
std::vector<Candidate> LogCandidates(const fs::path& folder, const fs::path& running_log) {
    std::vector<Candidate> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        const std::string name = Utf8(it->path().filename());
        if (!IsGameLogName(name) || !it->is_regular_file(entry) || it->is_symlink(entry)) continue;
        const bool running = IsRunningLog(it->path(), running_log);
        const uintmax_t bytes = running ? fs::file_size(it->path(), entry) : it->file_size(entry);
        const fs::file_time_type written = running ? fs::last_write_time(it->path(), entry) : it->last_write_time(entry);
        if (entry || (bytes == 0 && !running)) continue;
        found.push_back({it->path(), name, written, bytes, running});
    }
    std::sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) {
        if (a.running != b.running) return a.running;
        return a.written != b.written ? a.written > b.written : a.name > b.name;
    });
    return found;
}

void MarkLastGameplay(std::vector<GameLog>& logs) {
    const auto played = [](const GameLog& log) { return log.activity == LogActivity::kGameplay; };
    const auto last = std::find_if(logs.begin(), logs.end(), played);
    if (last != logs.end() && last->role == LogRole::kNone) last->role = LogRole::kLastGameplay;
    for (GameLog& log : logs) {
        if (log.role != LogRole::kNone) continue;
        if (log.activity == LogActivity::kGameplay) log.role = LogRole::kOtherGameplay;
        else if (log.activity == LogActivity::kLauncher) log.role = LogRole::kOtherLauncher;
    }
}

std::string TrimmedDescription(std::string_view text) {
    constexpr std::string_view kSpace = " \t\r\n";
    const size_t first = text.find_first_not_of(kSpace);
    if (first == std::string_view::npos) return {};
    return std::string(text.substr(first, text.find_last_not_of(kSpace) - first + 1));
}

#ifdef _WIN32
std::string WindowsVersionText() {
    // GetVersionEx answers with the version the manifest declares, not the running one.
    using GetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto get_version = ntdll ? reinterpret_cast<GetVersion>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion"))) : nullptr;
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    if (!get_version || get_version(&version) != 0) return "Windows";
    constexpr DWORD kFirstWindows11Build = 22000;
    const char* name = version.dwMajorVersion == 10 ? (version.dwBuildNumber >= kFirstWindows11Build ? "Windows 11" : "Windows 10")
                                                    : "Windows";
    return std::string(name) + " (build " + std::to_string(version.dwBuildNumber) + ")";
}
#else
std::string LinuxDistributionText() {
    std::ifstream in("/etc/os-release");
    constexpr std::string_view kKey = "PRETTY_NAME=";
    for (std::string line; std::getline(in, line);) {
        if (!line.starts_with(kKey)) continue;
        std::string value = line.substr(kKey.size());
        std::erase(value, '"');
        return value;
    }
    return {};
}
#endif

bool AllOf(std::string_view text, bool (*accepts)(char)) {
    return std::all_of(text.begin(), text.end(), [&](char c) { return accepts(c); });
}

bool IsDigitOrDot(char c) { return (c >= '0' && c <= '9') || c == '.'; }
bool IsDigitChar(char c) { return c >= '0' && c <= '9'; }
bool IsLowerHex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

bool IsGameVersion(std::string_view text) {
    return !text.empty() && text.size() <= 16 && text.front() >= '0' && text.front() <= '9' && AllOf(text, IsDigitOrDot);
}

bool IsTitleId(std::string_view text) { return text.size() == 9 && text.starts_with("CUSA") && AllOf(text.substr(4), IsDigitChar); }

bool IsSha256(std::string_view text) { return text.size() == kSha256Length && AllOf(text, IsLowerHex); }

// The rest of the first line that starts with `label`, or nothing.
std::string_view AfterLabel(std::string_view text, std::string_view label) {
    for (size_t at = text.find(label); at != std::string_view::npos; at = text.find(label, at + 1)) {
        if (at != 0 && text[at - 1] != '\n') continue;
        const size_t start = at + label.size();
        return text.substr(start, text.find('\n', start) - start);
    }
    return {};
}

// What follows `from` in `text`, up to `to` (the rest when `to` is empty or absent); nothing when `from` is absent.
std::string_view Between(std::string_view text, std::string_view from, std::string_view to) {
    const size_t start = text.find(from);
    if (start == std::string_view::npos) return {};
    text.remove_prefix(start + from.size());
    const size_t end = to.empty() ? std::string_view::npos : text.find(to);
    return text.substr(0, end);
}

// ANGLE names the card and the driver inside its renderer: "ANGLE (vendor, card (0xID) Direct3D11 vs_5_0 ps_5_0, D3D11-driver)".
void ReadAngleDevice(std::string_view line, LogDiagnostics& found) {
    const std::string_view renderer = Between(line, ", renderer ", ", version");
    std::string_view card = Between(renderer, "ANGLE (", " Direct3D");
    if (const size_t vendor = card.find(", "); vendor != std::string_view::npos) card.remove_prefix(vendor + 2);
    found.gpu = std::string(card.empty() ? renderer : card.substr(0, card.rfind(" (0x")));
    const std::string_view driver = Between(renderer, ", D3D11-", ")");
    const std::string_view angle = Between(line, "(ANGLE ", " git hash");
    found.driver = std::string(driver);
    if (!angle.empty()) found.driver += (driver.empty() ? "ANGLE " : " (ANGLE ") + std::string(angle) + (driver.empty() ? "" : ")");
}

// nullopt when the description, once filtered, is too short.
std::optional<IncidentPackage> MakePackage(std::string_view description, const ReportFacts& facts, const LogDiagnostics& graphics,
                                           const std::string& log_name, bool clipped, std::string text, const PrivateFacts& private_facts) {
    std::string summary = ScrubText(TrimmedDescription(description), private_facts);
    summary.resize(BytesOfCharacters(summary, kMostDescriptionCharacters));
    summary = TrimmedDescription(summary);
    if (CountCharacters(summary) < kFewestDescriptionCharacters) return std::nullopt;

    std::string values[] = {std::move(summary),
                            Clamped(facts.launcher_version, kMostMetadataCharacters),
                            Clamped(facts.game_build, kMostMetadataCharacters),
                            IsGameVersion(facts.game_version) ? facts.game_version : std::string(),
                            IsTitleId(facts.cusa) ? facts.cusa : std::string(),
                            IsSha256(facts.eboot_sha256) ? facts.eboot_sha256 : std::string(),
                            Clamped(facts.operating_system, kMostMetadataCharacters),
                            Clamped(graphics.renderer, kMostMetadataCharacters),
                            Clamped(graphics.gpu, kMostDetailCharacters),
                            Clamped(graphics.driver, kMostDetailCharacters),
                            Clamped(graphics.render_resolution, kMostMetadataCharacters),
                            log_name,
                            clipped ? "yes" : "no",
                            std::move(text)};
    static_assert(std::size(values) == std::size(kFieldNames), "one value per field");
    IncidentPackage package;
    for (size_t i = 0; i < std::size(kFieldNames); ++i) package.fields.push_back({kFieldNames[i].key, kFieldNames[i].label, std::move(values[i])});
    return package;
}

} // namespace

LogDiagnostics ReadLogDiagnostics(std::string_view log_start) {
    LogDiagnostics found;
    found.renderer = std::string(Between(AfterLabel(log_start, "Renderer: "), "active ", ""));
    if (const std::string_view vulkan = AfterLabel(log_start, "GPU: Vulkan device "); !vulkan.empty()) {
        const size_t open = vulkan.rfind(" (");
        found.gpu = std::string(vulkan.substr(0, open));
        if (open != std::string_view::npos && vulkan.back() == ')') found.driver = std::string(vulkan.substr(open + 2, vulkan.size() - open - 3));
    } else if (const std::string_view angle = AfterLabel(log_start, "Direct3D 11: vendor "); !angle.empty()) {
        ReadAngleDevice(angle, found);
    } else if (const std::string_view opengl = AfterLabel(log_start, "OpenGL: vendor "); !opengl.empty()) {
        found.gpu = std::string(Between(opengl, ", renderer ", ", version"));
        found.driver = std::string(Between(opengl, ", version ", ", GLSL"));
    }
    std::string_view resolution = AfterLabel(log_start, "Settings: Render resolution ");
    if (resolution.empty()) resolution = Between(AfterLabel(log_start, "Render resolution: requested "), "main render target ", "");
    found.render_resolution = std::string(resolution);
    return found;
}

std::string Clamped(std::string_view text, size_t most) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) out += (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) ? ' ' : c;
    out = TrimmedDescription(out);
    out.resize(BytesOfCharacters(out, most));
    return TrimmedDescription(out);
}

std::vector<GameLog> FindGameLogs(const fs::path& folder, const fs::path& running_log, size_t most) {
    std::vector<GameLog> logs;
    std::vector<Candidate> candidates = LogCandidates(folder, running_log);
    if (candidates.size() > kLogsLookedAt) candidates.resize(kLogsLookedAt);
    for (const Candidate& candidate : candidates) {
        if (logs.size() == most) break;
        const Session session = ReadSession(candidate.path);
        // A session that ended without closing the launcher stays: that is what a launcher crash leaves.
        if (session.closed_in_launcher && !candidate.running) continue;
        LogRole role = LogRole::kNone;
        if (candidate.running) {
            role = session.activity == LogActivity::kGameplay ? LogRole::kCurrentGameplay : LogRole::kCurrentLauncher;
        }
        logs.push_back({candidate.path, candidate.name, SystemTimeOf(candidate.written), candidate.bytes, session.activity, role});
    }
    MarkLastGameplay(logs);
    return logs;
}

size_t DefaultGameLog(const std::vector<GameLog>& logs) {
    const auto running = [](const GameLog& log) {
        return log.role == LogRole::kCurrentLauncher || log.role == LogRole::kCurrentGameplay;
    };
    const auto first = [&](auto wanted) {
        const auto found = std::find_if(logs.begin(), logs.end(), [&](const GameLog& log) { return !running(log) && wanted(log); });
        return found == logs.end() ? logs.size() : size_t(found - logs.begin());
    };
    for (const LogActivity activity : {LogActivity::kGameplay, LogActivity::kGameStarted}) {
        const size_t found = first([&](const GameLog& log) { return log.activity == activity; });
        if (found < logs.size()) return found;
    }
    const size_t earlier = first([](const GameLog&) { return true; });
    return earlier < logs.size() ? earlier : 0;
}

const char* LogRoleText(LogRole role) {
    switch (role) {
    case LogRole::kCurrentLauncher: return "Current launcher session";
    case LogRole::kCurrentGameplay: return "Current session \xC2\xB7 Launcher + gameplay";
    case LogRole::kLastGameplay: return "Last gameplay";
    case LogRole::kOtherGameplay: return "Gameplay session";
    case LogRole::kOtherLauncher: return "Launcher only";
    case LogRole::kNone: break;
    }
    return nullptr;
}

const char* PreviewButtonText(bool preview_open) { return preview_open ? "Close preview" : "Open preview"; }

std::string LogDateText(std::time_t written) {
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &written);
#else
    localtime_r(&written, &local);
#endif
    char text[40];
    if (localization::PortugueseBrazilSelected()) {
        std::snprintf(text, sizeof(text), "%02d/%02d/%04d %02d:%02d", local.tm_mday, local.tm_mon + 1, local.tm_year + 1900, local.tm_hour, local.tm_min);
        return text;
    }
    std::snprintf(text, sizeof(text), "%s %d, %04d %02d:%02d", kMonths[std::clamp(local.tm_mon, 0, 11)], local.tm_mday,
                  local.tm_year + 1900, local.tm_hour, local.tm_min);
    return text;
}

std::string LogSizeText(uintmax_t bytes) {
    constexpr uintmax_t kKilobyte = 1024, kMegabyte = kKilobyte * 1024;
    char text[32];
    if (bytes < kMegabyte) {
        std::snprintf(text, sizeof(text), "%llu KB", static_cast<unsigned long long>(std::max<uintmax_t>(1, (bytes + kKilobyte / 2) / kKilobyte)));
    } else {
        std::snprintf(text, sizeof(text), "%.1f MB", double(bytes) / double(kMegabyte));
    }
    return text;
}

size_t BytesOfCharacters(std::string_view text, size_t most) {
    size_t characters = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) continue;
        if (characters == most) return i;
        ++characters;
    }
    return text.size();
}

size_t CountCharacters(std::string_view text) {
    return size_t(std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

DraftProblem CheckDraft(std::string_view description, bool has_log) {
    if (CountCharacters(TrimmedDescription(description)) < kFewestDescriptionCharacters) return DraftProblem::kDescriptionTooShort;
    return has_log ? DraftProblem::kNone : DraftProblem::kNoLog;
}

std::string OperatingSystemText() {
#ifdef _WIN32
    return WindowsVersionText();
#else
    const std::string distribution = LinuxDistributionText();
    return distribution.empty() ? "Linux" : "Linux: " + distribution;
#endif
}

const std::string& IncidentPackage::Value(std::string_view key) const {
    static const std::string missing;
    const auto found = std::find_if(fields.begin(), fields.end(), [&](const IncidentField& field) { return field.key == key; });
    return found == fields.end() ? missing : found->value;
}

static LogDiagnostics ReadGraphics(const fs::path& file, const LogOutline& outline, const PrivateFacts& private_facts) {
    const auto read = [&](uint64_t at) { return ReadLogDiagnostics(ScrubText(ReadLogPart(file, at, kSessionHeadBytes), private_facts)); };
    LogDiagnostics found = read(0);
    if (!outline.first_start || !*outline.first_start) return found;
    const LogDiagnostics game = read(*outline.first_start);
    for (std::string LogDiagnostics::* field : {&LogDiagnostics::renderer, &LogDiagnostics::gpu, &LogDiagnostics::driver, &LogDiagnostics::render_resolution}) {
        if ((found.*field).empty()) found.*field = game.*field;
    }
    return found;
}

std::optional<IncidentPackage> BuildIncidentPackage(std::string_view description, const GameLog& log, const ReportFacts& facts,
                                                    const PrivateFacts& private_facts) {
    const LogOutline outline = OutlineLog(log.path);
    std::optional<ReportLog> read = LogForReport(log.path, outline, private_facts);
    if (!read || read->text.find_first_not_of(" \t\n") == std::string::npos) return std::nullopt;
    std::optional<IncidentPackage> package = MakePackage(description, facts, ReadGraphics(log.path, outline, private_facts), log.name,
                                                         read->shortened, std::move(read->text), private_facts);
    if (package) package->whole_diagnosis = std::move(read->whole_diagnosis);
    return package;
}

std::string AttemptDescription(const AttemptReport& attempt) {
    std::string text = "The game could not be installed: " + attempt.reason;
    if (attempt.reason.find(attempt.game) == std::string::npos) text += " (" + attempt.game + ")";
    text.resize(BytesOfCharacters(text, kMostDescriptionCharacters));
    return text;
}

std::optional<IncidentPackage> BuildAttemptPackage(std::string_view description, const AttemptReport& attempt, const ReportFacts& facts,
                                                   const PrivateFacts& private_facts) {
    const std::string scrubbed = ScrubText(attempt.text, private_facts);
    if (scrubbed.find_first_not_of(" \t\n") == std::string::npos) return std::nullopt;
    ReportFacts selected = facts;
    selected.game_build = attempt.game;
    selected.game_version = attempt.app_ver;
    selected.cusa = attempt.title_id;
    selected.eboot_sha256 = attempt.eboot_sha256;
    const std::string log_name = IsGameLogName(attempt.log_name) ? attempt.log_name : kNoLogName;
    ReportLog report = DiagnosisForReport(scrubbed);
    std::optional<IncidentPackage> package = MakePackage(description, selected, {}, log_name, report.shortened, std::move(report.text), private_facts);
    if (package) package->whole_diagnosis = std::move(report.whole_diagnosis);
    return package;
}

std::string IncidentPreviewText(const IncidentPackage& package) {
    std::string out;
    for (const IncidentField& field : package.fields) {
        const std::string label = Tr(std::string(field.label));
        if (field.key == kDescriptionKey || field.key == kLogTextKey) {
            out += (out.empty() ? "" : "\n") + label + ":\n" + field.value + "\n";
            if (field.key == kDescriptionKey) out += "\n";
        } else {
            out += label + ": " + (field.value.empty() ? "-" : field.value) + "\n";
        }
    }
    return out;
}

std::string IncidentRequestJson(const IncidentPackage& package) {
    std::string out = "{";
    for (const IncidentField& field : package.fields) {
        if (out.size() > 1) out += ',';
        out += json::Quote(field.key) + ':' + json::Quote(field.value);
    }
    return out + '}';
}

IncidentPackage SentReportOf(const json::Value& report) {
    IncidentPackage package;
    for (const FieldName& name : kFieldNames) package.fields.push_back({name.key, name.label, report.StringOr(name.key)});
    return package;
}

bool IsTicket(std::string_view text) {
    if (text.size() != kTicketLength || !text.starts_with(kTicketPrefix)) return false;
    return std::all_of(text.begin() + kTicketPrefix.size(), text.end(), [](char c) { return kTicketAlphabet.find(c) != std::string_view::npos; });
}

bool IsReceipt(std::string_view text) { return IsSha256(text); }

fs::path SaveIncidentReport(const IncidentPackage& package, const fs::path& folder) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    const std::time_t now = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", std::localtime(&now));
    fs::path file = folder / ("tsr_report_" + std::string(stamp) + ".txt");
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << IncidentPreviewText(package);
    if (!package.whole_diagnosis.empty()) out << "\n" << Tr("The whole installation report, which does not fit what is sent") << ":\n" << package.whole_diagnosis;
    return out.flush() ? file : fs::path();
}

} // namespace tsr
