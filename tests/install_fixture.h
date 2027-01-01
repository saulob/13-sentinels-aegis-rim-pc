// Synthetic games for the installation tests: made-up executables, modules, archives and packages in temporary folders.
// Nothing here comes from the game.
#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>
#include <process.h>
#else
#include <linux/capability.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "../launcher/boot_image.h" // tests/ has a header of this name
#include "crypto.h"
#include "game_files.h"
#include "game_install.h"
#include "game_profile.h"
#include "install_fs.h"
#include "install_lock.h"
#include "utf8.h"

namespace fixture {

namespace fs = std::filesystem;

// ---------------------------------------------------------------- results ---

inline int checks = 0;
inline int failures = 0;
inline int skips = 0;
inline int left_behind = 0; // temporary folders that could not be removed
inline int last_line = 0; // of the last check, for a crash after it

struct Surrounding {
    std::string what;
    std::function<std::string()> state;
};
inline std::vector<Surrounding> surroundings;
inline std::string WhereNow() {
    std::string where;
    for (const Surrounding& outer : surroundings) {
        where += (where.empty() ? "" : " > ") + outer.what;
    }
    return where;
}
inline std::string interrupted; // the innermost place an exception has left

// Names what a scope is about; it is printed only with a failure in it, the first time with the state it is in then.
class About {
public:
    explicit About(std::string what, std::function<std::string()> state = {}) {
        if (!exceptions_) {
            interrupted.clear();
        }
        surroundings.push_back({std::move(what), std::move(state)});
    }
    ~About() {
        if (std::uncaught_exceptions() > exceptions_ && interrupted.empty()) {
            interrupted = WhereNow();
        }
        surroundings.pop_back();
    }
    About(const About&) = delete;
    About& operator=(const About&) = delete;

private:
    const int exceptions_ = std::uncaught_exceptions();
};

// Folders of this PC and what is printed in their place.
inline std::vector<std::pair<std::string, std::string>>& PrivateFolders() {
    static std::vector<std::pair<std::string, std::string>> folders = [] {
        std::error_code ec;
        const fs::path temp = fs::temp_directory_path(ec);
        return std::vector<std::pair<std::string, std::string>>{{tsr::Utf8(fs::weakly_canonical(temp, ec)), "<temp>"}, {tsr::Utf8(temp), "<temp>"}};
    }();
    return folders;
}
inline std::string Masked(std::string text) {
    for (auto [folder, name] : PrivateFolders()) {
        while (!folder.empty() && (folder.back() == '/' || folder.back() == '\\')) {
            folder.pop_back();
        }
        for (size_t at = 0; !folder.empty() && (at = text.find(folder, at)) != std::string::npos; at += name.size()) {
            text.replace(at, folder.size(), name);
        }
    }
    return text;
}

// Whether a line is still being written, piece by piece.
inline bool unfinished_line = false;
inline void StartLine() {
    if (std::exchange(unfinished_line, false)) {
        std::printf("\n");
    }
}

// The last number a check has found to be another one.
struct Compared {
    double received = 0, expected = 0, tolerance = 0;
    bool differs = false;
};
inline Compared compared;

inline void Check(bool passed, int line, const std::string& what) {
    ++checks;
    last_line = line;
    const Compared numbers = std::exchange(compared, {});
    if (!passed) {
        ++failures;
        StartLine();
        std::printf("FAIL %s%s\n", line ? ("line " + std::to_string(line) + ": ").c_str() : "", Masked(what).c_str());
        if (numbers.differs) {
            std::printf("  received %.6g, expected %.6g within %.3g\n", numbers.received, numbers.expected, numbers.tolerance);
        }
        const std::string where = line || interrupted.empty() ? WhereNow() : interrupted;
        std::string state;
        for (Surrounding& outer : surroundings) {
            if (const auto describe = std::exchange(outer.state, {})) {
                state += describe();
            }
        }
        if (!where.empty()) {
            std::printf("  in %s\n", Masked(where).c_str());
        }
        for (size_t from = 0; from < state.size();) {
            const size_t end = std::min(state.find('\n', from), state.size());
            std::printf("    %s\n", Masked(state.substr(from, end - from)).c_str());
            from = end + 1;
        }
        std::fflush(stdout);
    }
}
#define CHECK(condition) fixture::Check(static_cast<bool>(condition), __LINE__, #condition)

// A check the rest of the scenario depends on: when it fails the scenario fails and stops there.
struct Unprepared : std::runtime_error {
    using std::runtime_error::runtime_error;
};
inline void Require(bool passed, int line, const std::string& what) {
    Check(passed, line, what);
    if (!passed) {
        throw Unprepared("line " + std::to_string(line));
    }
}
#define REQUIRE(condition) fixture::Require(static_cast<bool>(condition), __LINE__, #condition)

inline void Skip(const std::string& why) {
    ++skips;
    std::printf("skipped: %s\n", why.c_str());
}

// Something this platform does not have, so nothing is owed.
inline void NotApplicable(const std::string& why) {
    ++skips;
    std::printf("not applicable: %s\n", why.c_str());
}

struct Scenario {
    int number;
    const char* name;
    void (*run)();
};

inline int RunScenarios(const char* program, std::span<const Scenario> scenarios) {
    for (const Scenario& scenario : scenarios) {
        const int checks_before = checks, failures_before = failures, skips_before = skips;
        const About running(std::to_string(scenario.number) + " " + scenario.name);
        const auto began = std::chrono::steady_clock::now();
        try {
            scenario.run();
        } catch (const Unprepared& stop) {
            StartLine();
            std::printf("  the scenario stopped at %s: what it needs could not be prepared\n", stop.what());
            if (failures == failures_before) Check(false, 0, std::string("not prepared: ") + stop.what());
        } catch (const std::exception& error) {
            Check(false, 0, std::string("exception: ") + error.what());
        }
        tsr::installfs::SetFaultHookForTesting({});
        if (checks == checks_before && skips == skips_before) {
            interrupted.clear();
            Check(false, 0, "the scenario checked nothing");
        }
        const int done = checks - checks_before;
        const char* state = failures != failures_before ? "failed" : done ? "ok" : "not run";
        StartLine();
        std::printf("%-7s %02d %s (%d)\n", state, scenario.number, scenario.name, done);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        if (seconds >= 5) std::printf("  scenario %02d took %.1f s\n", scenario.number, seconds);
        std::fflush(stdout);
    }
    std::printf("%s: %d checks, %d failed\n", program, checks, failures);
    return failures ? 1 : 0;
}

// Sets an environment variable, or clears it, until the end of the scope.
class Environment {
public:
    Environment(const char* name, const std::optional<std::string>& value) : name_(name) {
        if (const char* old = std::getenv(name)) {
            saved_ = old;
        }
        Set(value);
    }
    ~Environment() { Set(saved_); }
    Environment(const Environment&) = delete;
    Environment& operator=(const Environment&) = delete;

private:
    void Set(const std::optional<std::string>& value) {
#ifdef _WIN32
        _putenv_s(name_, value ? value->c_str() : "");
#else
        if (value) {
            setenv(name_, value->c_str(), 1);
        } else {
            unsetenv(name_);
        }
#endif
    }

    const char* name_;
    std::optional<std::string> saved_;
};

// ------------------------------------------------------------------ files ---

inline fs::path Long(const fs::path& path) { return tsr::installfs::Extended(path); }

inline void Write(const fs::path& file, std::string_view contents) {
    fs::create_directories(Long(file.parent_path()));
    std::ofstream out(Long(file), std::ios::binary | std::ios::trunc);
    out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    if (!out.flush()) {
        throw std::runtime_error("cannot write " + tsr::Utf8(file));
    }
}

inline std::string Read(const fs::path& file) {
    std::ifstream in(Long(file), std::ios::binary);
    std::error_code ec;
    const uint64_t size = fs::file_size(Long(file), ec);
    std::string out(ec ? 0 : size_t(size), '\0');
    in.read(out.data(), std::streamsize(out.size())); // whole: in small pieces a shared folder takes minutes
    out.resize(size_t(in.gcount()));
    if (in) out.append(std::istreambuf_iterator<char>(in), {});
    return out;
}

inline bool Exists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(Long(path), ec));
}

inline bool Remove(const fs::path& path) {
    tsr::installfs::FsError error;
    return tsr::installfs::RemoveTree(path, error);
}

class TempFolder {
public:
    explicit TempFolder(const fs::path& parent = fs::temp_directory_path()) {
        static int next = 0;
#ifdef _WIN32
        const int process = _getpid();
#else
        const int process = getpid();
#endif
        path_ = fs::weakly_canonical(parent) / ("tsr-install-" + std::to_string(process) + "-" + std::to_string(next++));
        if (!Remove(path_)) {
            throw std::runtime_error("cannot clear " + tsr::Utf8(path_));
        }
        fs::create_directories(path_);
    }
    ~TempFolder() {
        tsr::installfs::SetFaultHookForTesting({});
        if (!Remove(path_)) {
            ++left_behind;
            std::printf("note: %s was left behind\n", tsr::Utf8(path_.filename()).c_str());
        }
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;

    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

#ifndef _WIN32
// The administrator opens every file. In this scope the files' permissions count for the tests' thread, and for those it
// starts, as for any other account.
class OrdinaryAccount {
public:
    OrdinaryAccount() {
        if (!Call(SYS_capget, own_)) {
            return;
        }
        Capabilities fewer = own_;
        fewer[0].effective &= ~(CAP_TO_MASK(CAP_DAC_OVERRIDE) | CAP_TO_MASK(CAP_DAC_READ_SEARCH));
        lowered_ = fewer[0].effective != own_[0].effective && Call(SYS_capset, fewer);
        ordinary_ = lowered_ || fewer[0].effective == own_[0].effective;
    }
    ~OrdinaryAccount() {
        if (lowered_ && !Call(SYS_capset, own_)) {
            std::abort();
        }
    }
    OrdinaryAccount(const OrdinaryAccount&) = delete;
    OrdinaryAccount& operator=(const OrdinaryAccount&) = delete;

    bool ordinary() const { return ordinary_; }

private:
    using Capabilities = std::array<__user_cap_data_struct, _LINUX_CAPABILITY_U32S_3>;
    static bool Call(long call, Capabilities& capabilities) {
        __user_cap_header_struct header{_LINUX_CAPABILITY_VERSION_3, 0};
        return syscall(call, &header, capabilities.data()) == 0;
    }

    Capabilities own_{};
    bool lowered_ = false, ordinary_ = false;
};
#endif

using Files = std::map<std::string, std::string>; // relative path with '/', contents

inline std::string Relative(const fs::path& path, const fs::path& root) {
    std::string text = tsr::Utf8(path.lexically_relative(root));
    std::replace(text.begin(), text.end(), '\\', '/');
    return text;
}

inline Files ReadTree(const fs::path& folder) {
    Files files;
    const fs::path root = Long(folder);
    if (Exists(folder)) {
        for (const fs::directory_entry& entry : fs::recursive_directory_iterator(root)) {
            if (entry.is_regular_file()) {
                files[Relative(entry.path(), root)] = Read(entry.path());
            }
        }
    }
    return files;
}

inline void WriteTree(const fs::path& folder, const Files& files) {
    fs::create_directories(Long(folder));
    for (const auto& [name, contents] : files) {
        Write(folder / tsr::PathFromUtf8(name), contents);
    }
}

inline Files Overlay(Files base, const Files& over) {
    for (const auto& [name, contents] : over) {
        base[name] = contents;
    }
    return base;
}

inline Files Without(Files files, const std::string& name) {
    files.erase(name);
    return files;
}

// Everything about a folder's files and subfolders that an installation must leave as it is.
struct FileState {
    std::string contents;
    fs::file_time_type modified;
    unsigned long mode = 0;
    uintmax_t links = 0;
    bool operator==(const FileState&) const = default;
};
using Snapshot = std::map<std::string, FileState>;

inline unsigned long ModeOf(const fs::path& path) {
#ifdef _WIN32
    return GetFileAttributesW(Long(path).c_str());
#else
    struct stat info {};
    return lstat(path.c_str(), &info) == 0 ? info.st_mode : 0;
#endif
}

inline Snapshot Take(const fs::path& folder) {
    Snapshot state;
    const fs::path root = Long(folder);
    state["."] = {{}, fs::last_write_time(root), ModeOf(root), 0};
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(root)) {
        const bool file = entry.is_regular_file();
        state[Relative(entry.path(), root)] = {file ? Read(entry.path()) : std::string(), fs::last_write_time(entry.path()),
                                               ModeOf(entry.path()), file ? entry.hard_link_count() : 0};
    }
    return state;
}

// A folder below `parent` whose full path has exactly `length` characters, made of folders named `word`.
inline fs::path OfLength(const fs::path& parent, size_t length, const fs::path& word) {
    fs::path path = parent;
    while (path.native().size() + word.native().size() + 3 <= length) {
        path /= word;
    }
    if (path.native().size() + 2 > length) {
        throw std::runtime_error(tsr::Utf8(parent) + " is too long for this test");
    }
    return path / std::string(length - path.native().size() - 1, 'x');
}

// Files that share their storage with another path.
inline size_t LinkedFiles(const fs::path& folder) {
    size_t linked = 0;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(Long(folder))) {
        linked += entry.is_regular_file() && entry.hard_link_count() > 1;
    }
    return linked;
}

// --------------------------------------------------------- the made-up game ---

inline std::string Hex(const uint8_t* data, size_t size) {
    static const char digits[] = "0123456789abcdef";
    std::string text;
    for (size_t i = 0; i < size; ++i) {
        text += digits[data[i] >> 4];
        text += digits[data[i] & 15];
    }
    return text;
}

inline std::string Sha256(std::string_view data) {
    uint8_t digest[32];
    if (!tsr::crypto::Sha256(reinterpret_cast<const uint8_t*>(data.data()), data.size(), digest)) {
        throw std::runtime_error("SHA-256 failed");
    }
    return Hex(digest, sizeof(digest));
}

template <typename T> void AppendLe(std::string& out, T value) {
    for (size_t i = 0; i < sizeof(T); ++i) {
        out += static_cast<char>(static_cast<uint64_t>(value) >> (8 * i) & 0xFF);
    }
}
template <typename T> void AppendBe(std::string& out, T value) {
    for (size_t i = sizeof(T); i-- > 0;) {
        out += static_cast<char>(static_cast<uint64_t>(value) >> (8 * i) & 0xFF);
    }
}
template <typename T> void PutBe(std::string& out, size_t at, T value) {
    std::string bytes;
    AppendBe(bytes, value);
    out.replace(at, bytes.size(), bytes);
}

inline std::string Sfo(const std::vector<std::pair<std::string, std::string>>& fields) {
    std::string keys, values, index;
    for (const auto& [key, value] : fields) {
        AppendLe(index, uint16_t(keys.size()));
        AppendLe(index, uint16_t(0x0204));
        AppendLe(index, uint32_t(value.size() + 1));
        AppendLe(index, uint32_t(value.size() + 1));
        AppendLe(index, uint32_t(values.size()));
        keys += key + '\0';
        values += value + '\0';
    }
    std::string out("\0PSF", 4);
    AppendLe(out, uint32_t(0x101));
    AppendLe(out, uint32_t(20 + index.size()));
    AppendLe(out, uint32_t(20 + index.size() + keys.size()));
    AppendLe(out, uint32_t(fields.size()));
    return out + index + keys + values;
}

inline std::string GameSfo(const tsr::GameBuild& build) {
    const tsr::PackageLayer& layer = tsr::FinishedLayer(build);
    return Sfo({{"APP_VER", layer.app_ver},
                {"CATEGORY", layer.update ? "gp" : "gd"},
                {"CONTENT_ID", build.content_id},
                {"TITLE", tsr::kGameTitle},
                {"TITLE_ID", build.title_id},
                {"VERSION", layer.sfo_version}});
}

// The two tables of a CPK: 'S' a string, '4' and '8' numbers of that many bytes.
struct UtfColumn {
    const char* name;
    char type;
};
inline std::string UtfTable(const std::string& name, const std::vector<UtfColumn>& columns,
                            const std::vector<std::vector<std::variant<uint64_t, std::string>>>& rows) {
    std::string strings;
    const auto text = [&](const std::string& value) {
        const auto at = static_cast<uint32_t>(strings.size());
        strings += value + '\0';
        return at;
    };
    const uint32_t name_at = text(name);
    std::string head, body;
    uint16_t width = 0;
    for (const UtfColumn& column : columns) {
        head += static_cast<char>(0x50 | (column.type == 'S' ? 0x0A : column.type == '8' ? 6 : 4));
        AppendBe(head, text(column.name));
        width = uint16_t(width + (column.type == '8' ? 8 : 4));
    }
    for (const auto& row : rows) {
        for (size_t i = 0; i < columns.size(); ++i) {
            if (columns[i].type == 'S') {
                AppendBe(body, text(std::get<std::string>(row[i])));
            } else if (columns[i].type == '8') {
                AppendBe(body, std::get<uint64_t>(row[i]));
            } else {
                AppendBe(body, uint32_t(std::get<uint64_t>(row[i])));
            }
        }
    }
    const size_t rows_at = 32 + head.size(), strings_at = rows_at + body.size(), end = strings_at + strings.size();
    std::string out = "@UTF";
    for (const size_t offset : {end, rows_at, strings_at, end}) {
        AppendBe(out, uint32_t(offset - 8));
    }
    AppendBe(out, name_at);
    AppendBe(out, uint16_t(columns.size()));
    AppendBe(out, width);
    AppendBe(out, uint32_t(rows.size()));
    return out + head + body + strings;
}

inline std::string CpkSection(const char* magic, const std::string& table) {
    std::string out = magic;
    AppendLe(out, uint32_t(0xFF));
    AppendLe(out, uint64_t(table.size()));
    return out + table;
}

// The entries are DirName/FileName; the last one's data ends the file.
inline std::string Cpk(const std::vector<std::pair<std::string, std::string>>& entries) {
    constexpr size_t kBlock = 0x800;
    std::string data;
    std::vector<std::vector<std::variant<uint64_t, std::string>>> rows;
    for (const auto& [path, contents] : entries) {
        data.resize((data.size() + kBlock - 1) / kBlock * kBlock);
        const size_t slash = path.rfind('/');
        rows.push_back({path.substr(0, slash), path.substr(slash + 1), uint64_t(contents.size()), uint64_t(contents.size()),
                        uint64_t(kBlock + data.size())});
        data += contents;
    }
    std::string out = CpkSection("CPK ", UtfTable("CpkHeader", {{"TocOffset", '8'}, {"ContentOffset", '8'}, {"Align", '4'}},
                                                  {{uint64_t(kBlock), uint64_t(2 * kBlock), uint64_t(kBlock)}}));
    out.resize(kBlock);
    out += CpkSection("TOC ", UtfTable("CpkTocInfo",
                                       {{"DirName", 'S'}, {"FileName", 'S'}, {"FileSize", '4'}, {"ExtractSize", '4'}, {"FileOffset", '8'}},
                                       rows));
    if (out.size() > 2 * kBlock) {
        throw std::runtime_error("too many archive entries");
    }
    out.resize(2 * kBlock);
    return out + data;
}

inline constexpr char kAtlas[] = "GUI/Interface.ftx";

inline std::string AtlasOf(const std::string& archive, const std::string& title) {
    std::string atlas = "button atlas of " + archive + " of " + title + " ";
    while (atlas.size() < 512) {
        atlas += static_cast<char>('a' + atlas.size() % 26);
    }
    return atlas;
}

inline std::string GameFile(const std::string& name, const std::string& title) {
    if (name.ends_with(".CPK")) {
        return Cpk({{kAtlas, AtlasOf(name, title)}, {"Sound/" + name + ".bin", std::string(3000, 's') + name + title}});
    }
    return name + " of " + title;
}

// An executable for a fingerprint of the real table, so that builds that share one still do.
inline std::string ExecutableFor(std::string_view real_sha256) {
    return "made-up eboot.bin for " + std::string(real_sha256) + std::string(6000, 'x');
}

// A whole PS4 SELF file with `contents` as its only segment.
inline std::string SelfFile(const std::string& contents) {
    constexpr size_t kElf = 64, kElfHeaders = 64 + 56;
    std::string out("\x4F\x15\x3D\x1D", 4);
    out.resize(24);
    AppendLe(out, uint16_t(1));
    out.resize(32);
    for (const uint64_t field : {uint64_t(0x800), uint64_t(kElf + kElfHeaders), uint64_t(contents.size()), uint64_t(contents.size())}) {
        AppendLe(out, field);
    }
    out += "\x7F" "ELF\2\1\1";
    out.resize(kElf + 18);
    AppendLe(out, uint16_t(62));
    out.resize(kElf + 32);
    AppendLe(out, uint64_t(64));
    out.resize(kElf + 54);
    AppendLe(out, uint16_t(56));
    AppendLe(out, uint16_t(1));
    out.resize(kElf + 64);
    AppendLe(out, uint32_t(1));
    AppendLe(out, uint32_t(5));
    for (const uint64_t field : {uint64_t(kElfHeaders), uint64_t(0), uint64_t(0), uint64_t(contents.size()), uint64_t(contents.size()),
                                 uint64_t(0x4000)}) {
        AppendLe(out, field);
    }
    return out + contents;
}

// A sce_module file for a fingerprint of the real table, likewise.
inline std::string ModuleFor(std::string_view real_sha256) { return SelfFile("made-up module for " + std::string(real_sha256)); }

// The supported builds with the fingerprints of made-up executables and modules; everything else is the real profile.
class Builds {
public:
    Builds() {
        for (const tsr::GameBuild& real : tsr::SupportedBuilds()) {
            tsr::GameBuild build = real;
            build.eboot_sha256 = Keep(Sha256(ExecutableFor(real.eboot_sha256)));
            build.alternate_eboots = MadeUp(real.alternate_eboots, ExecutableFor);
            build.modules = MadeUp(real.modules, ModuleFor);
            builds_.push_back(build);
        }
    }
    Builds(const Builds&) = delete;
    Builds& operator=(const Builds&) = delete;

    std::span<const tsr::GameBuild> all() const { return builds_; }

    const tsr::GameBuild& Of(std::string_view key) const {
        for (const tsr::GameBuild& build : builds_) {
            if (tsr::BuildKey(build) == key) {
                return build;
            }
        }
        throw std::runtime_error("no build " + std::string(key));
    }

private:
    const char* Keep(std::string text) { return texts_.emplace_back(std::move(text)).c_str(); }
    std::span<const char* const> MadeUp(std::span<const char* const> real, std::string (*contents)(std::string_view)) {
        std::vector<const char*>& hashes = lists_.emplace_back();
        for (const char* sha256 : real) {
            hashes.push_back(Keep(Sha256(contents(sha256))));
        }
        return hashes;
    }

    std::deque<std::string> texts_;
    std::deque<std::vector<const char*>> lists_;
    std::vector<tsr::GameBuild> builds_;
};

inline const Builds& TestBuilds() {
    static const Builds builds;
    return builds;
}
inline std::span<const tsr::GameBuild> All() { return TestBuilds().all(); }
inline const tsr::GameBuild& Build(std::string_view key) { return TestBuilds().Of(key); }

inline const tsr::GameBuild& RealBuild(const tsr::GameBuild& build) {
    for (const tsr::GameBuild& real : tsr::SupportedBuilds()) {
        if (tsr::BuildKey(real) == tsr::BuildKey(build)) {
            return real;
        }
    }
    throw std::runtime_error("no real build");
}

inline std::string Executable(const tsr::GameBuild& build) { return ExecutableFor(RealBuild(build).eboot_sha256); }

// The sce_module files the build runs with.
inline Files ModulesOf(const tsr::GameBuild& build) {
    const std::span<const char* const> real = RealBuild(build).modules;
    Files files;
    for (size_t i = 0; i < std::size(tsr::kBundledModules); ++i) {
        files[std::string("sce_module/") + tsr::kBundledModules[i]] = ModuleFor(real[i]);
    }
    return files;
}

inline std::vector<std::string> ArchivesOf(const tsr::GameBuild& build) {
    std::vector<std::string> names{build.regional_archive};
    names.insert(names.end(), build.extra_files.begin(), build.extra_files.end());
    return names;
}

// What an update's own package holds, as in the real ones: none of the base game's archives.
inline Files UpdateAlone(const tsr::GameBuild& update) {
    const std::string title = tsr::BuildKey(update);
    Files files{{"eboot.bin", Executable(update)},
                {"sce_sys/param.sfo", GameSfo(update)},
                {"sce_sys/changeinfo/changeinfo.xml", "changes of " + title}};
    const std::vector<std::string> base = ArchivesOf(*tsr::BaseBuildOf(update, All()));
    for (const std::string& name : ArchivesOf(update)) {
        if (std::find(base.begin(), base.end(), name) == base.end()) {
            files[name] = GameFile(name, title);
        }
    }
    return update.update_modules ? Overlay(files, ModulesOf(update)) : files;
}

// A base game, or the base game with the update's files copied over it.
inline Files CompleteGame(const tsr::GameBuild& build) {
    if (const tsr::GameBuild* base = tsr::BaseBuildOf(build, All())) {
        return Overlay(CompleteGame(*base), UpdateAlone(build));
    }
    const std::string title = tsr::BuildKey(build);
    Files files;
    for (const char* name : tsr::kSharedGameFiles) {
        files[name] = GameFile(name, title);
    }
    for (const std::string& name : ArchivesOf(build)) {
        files[name] = GameFile(name, title);
    }
    files["eboot.bin"] = Executable(build);
    files["sce_sys/param.sfo"] = GameSfo(build);
    files["sce_sys/icon0.png"] = "icon of " + title;
    files["sce_sys/trophy/trophy00.trp"] = "trophies of " + title;
    return Overlay(files, ModulesOf(build));
}

// Stands in for BuildBootImage, which needs the real executable.
inline std::string MakeImage(const fs::path& app0, const fs::path& image) {
    const std::string sfo = Read(app0 / "sce_sys" / "param.sfo"), eboot = Read(app0 / "eboot.bin");
    Write(image / "boot.bin", std::string(tsr::kBootImageMagic) + eboot);
    Write(image / "content.bin", std::string(tsr::kContentProfileMagic) + "content");
    Write(image / "image.json", "{\"title_id\": \"" + tsr::SfoString(sfo, "TITLE_ID") + "\", \"app_ver\": \"" +
                                    tsr::SfoString(sfo, "APP_VER") + "\", \"eboot_sha256\": \"" + Sha256(eboot) + "\"}");
    return {};
}

// ---------------------------------------------------------------- packages ---

inline std::vector<uint8_t> FromHex(std::string_view text) {
    std::vector<uint8_t> bytes;
    const auto digit = [](char c) { return uint8_t(c <= '9' ? c - '0' : c - 'a' + 10); };
    for (size_t i = 0; i + 1 < text.size(); i += 2) {
        bytes.push_back(uint8_t(digit(text[i]) << 4 | digit(text[i + 1])));
    }
    return bytes;
}

// Two made-up 32-byte keys (0x10, 0x11... and 0x40, 0x41...), each encrypted with a public key of the fake-package keysets.
inline constexpr std::string_view kEntryKeyCipher =
    "0f820f8df0bc74744812a784e040c03f8aee3de53efb381c5527150aade6d031000f1e8be6afbc73cc7c7426009a291e54e48cf2b64e61831807f0a1"
    "a8848ae6190552046d8d1a17acf5bfc6049582254bc7985759d3c72c0154ef317b5352662cada728bc4fb9fa7e1bbef918963a15c9db5722eb4633e9"
    "4b5ca124a80ecf1ae93e97f25c982db64c4b197e586ca05808f3718bc169634bdc76b06cda732493ab7b0f878eafce732b83e74edeccc71e48196954"
    "a17f944f2ecc63c8baf8a86ee95af96f471af798299e344c83bdcf5a084aedbde640b8bd8571a4133e6f62acb4431d5795bc715825ad43adf9c8447e"
    "3c472b4e714d575eb085c0520d2a983d";
inline constexpr std::string_view kImageKeyCipher =
    "1e15b23bbc34fed062041f2a47c7d3f59c64ea856c275385a18627bb3e5154e965c3f68b232eb82f9a6977b63a88e0feab4ff5bfa7a677e53b74602c"
    "abb909b31362d73c9340100a78bc6e2d04e8eeda221e5f0f251ae56a454dfb39cf4b0ba450df8f8eeb36d9dcd3192419a1c566d0dfde1a9f977aa1e6"
    "320640bdba2fcb15a5604873a01f9a3a4069ef9990edfcf6ca745c27dd0b65a1517fcc645b4b0c2a683f38650d97c8226176ffb9fed7532480cf5d5e"
    "ccb44ea30fe4b5d6bc364fe021fefc704b4e053ab58d8f6deb95558998bd531a73a83339dc381376f43b36b8470999b234bdb26a29f719f3c6e2d86e"
    "fd1436709ebacec742ee93524091708d";

inline constexpr size_t kPfsBlock = 0x10000;

// Where InnerFileSystem lays things. With `unused_before`, a block that belongs to nothing goes in front of that file.
struct InnerLayout {
    std::string unused_before;
    size_t unused = 0;
    std::map<std::string, size_t> first; // a file's first block
    std::map<std::string, size_t> inode; // a file's place among the inodes
};

// The inner file system of a package: a header, the inodes, then the folders and files in whole blocks.
inline std::string InnerFileSystem(const Files& files, InnerLayout* layout = nullptr) {
    std::vector<std::string> folders{""};
    for (const auto& [path, contents] : files) {
        for (size_t slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1)) {
            if (std::find(folders.begin(), folders.end(), path.substr(0, slash)) == folders.end()) {
                folders.push_back(path.substr(0, slash));
            }
        }
    }
    std::map<std::string, std::string> listings;
    const auto list = [&](const std::string& path, uint32_t inode, uint32_t type) {
        const size_t slash = path.rfind('/');
        const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
        std::string entry;
        AppendLe(entry, inode);
        AppendLe(entry, type);
        AppendLe(entry, uint32_t(name.size()));
        AppendLe(entry, uint32_t((16 + name.size() + 7) & ~size_t(7)));
        entry += name;
        entry.resize((entry.size() + 7) & ~size_t(7));
        listings[slash == std::string::npos ? "" : path.substr(0, slash)] += entry;
    };
    constexpr uint32_t kFile = 2, kFolder = 3;
    uint32_t inode = 1;
    list("uroot", inode++, kFolder);
    std::vector<std::string> contents{std::exchange(listings[""], {})};
    for (size_t i = 1; i < folders.size(); ++i) {
        list(folders[i], inode++, kFolder);
    }
    for (const auto& [path, data] : files) {
        list(path, inode++, kFile);
    }
    for (const std::string& folder : folders) {
        contents.push_back(listings[folder]);
    }
    for (const auto& [path, data] : files) {
        contents.push_back(data);
    }

    std::string inodes, blocks;
    size_t next = 2;
    const size_t folders_end = contents.size() - files.size();
    auto file = files.begin();
    for (size_t i = 0; i < contents.size(); ++i) {
        const std::string& data = contents[i];
        if (layout && i >= folders_end) {
            const std::string& name = file++->first;
            if (name == layout->unused_before) {
                layout->unused = next++;
                blocks.resize((next - 2) * kPfsBlock);
            }
            layout->first[name] = next;
            layout->inode[name] = i;
        }
        const size_t count = std::max<size_t>(1, (data.size() + kPfsBlock - 1) / kPfsBlock);
        std::string node;
        AppendLe(node, uint16_t(0x8000));
        AppendLe(node, uint16_t(1));
        AppendLe(node, uint32_t(0));
        AppendLe(node, uint64_t(data.size()));
        AppendLe(node, uint64_t(data.size()));
        node.resize(0x60);
        AppendLe(node, uint32_t(count));
        AppendLe(node, uint32_t(next));
        node.resize(0xA8);
        inodes += node;
        blocks += data;
        blocks.resize((next - 2 + count) * kPfsBlock);
        next += count;
    }
    std::string header;
    AppendLe(header, uint64_t(1));
    AppendLe(header, uint64_t(20130315));
    header.resize(0x20);
    AppendLe(header, uint32_t(kPfsBlock));
    AppendLe(header, uint32_t(1));
    AppendLe(header, uint64_t(next));
    AppendLe(header, uint64_t(contents.size()));
    AppendLe(header, uint64_t(0));
    AppendLe(header, uint64_t(1));
    AppendLe(header, uint64_t(0));
    header.resize(kPfsBlock);
    inodes.resize(kPfsBlock);
    return header + inodes + blocks;
}

// `from` is where `image` starts in the whole image.
inline void EncryptSector(std::string& image, size_t at, tsr::crypto::AesKey& tweak_key, tsr::crypto::AesKey& data_key, uint64_t from = 0) {
    constexpr size_t kSector = 0x1000;
    uint8_t tweak[16] = {};
    const uint64_t sector = (from + at) / kSector;
    std::memcpy(tweak, &sector, sizeof(sector));
    tweak_key.Encrypt(tweak, sizeof(tweak));
    uint64_t low, high;
    std::memcpy(&low, tweak, 8);
    std::memcpy(&high, tweak + 8, 8);
    std::vector<uint8_t> mask(kSector), data(kSector);
    for (size_t block = 0; block < kSector; block += 16) {
        std::memcpy(&mask[block], &low, 8);
        std::memcpy(&mask[block + 8], &high, 8);
        const uint64_t carry = high >> 63;
        high = high << 1 | low >> 63;
        low = low << 1 ^ (carry ? 0x87 : 0);
    }
    for (size_t i = 0; i < kSector; ++i) {
        data[i] = uint8_t(uint8_t(image[at + i]) ^ mask[i]);
    }
    data_key.Encrypt(data.data(), data.size());
    for (size_t i = 0; i < kSector; ++i) {
        image[at + i] = static_cast<char>(data[i] ^ mask[i]);
    }
}

// Where the parts of a fake package are: the image in the file, the block image in the image.
inline constexpr size_t kPackagePfs = 0x4000, kPackagePfsc = 0x20000;

// Encrypts `image`, which starts at `from` in the whole image; what is in front of the block image stays as it is.
inline void EncryptImage(std::string& image, uint64_t from = 0) {
    uint8_t image_key[32], seed[20] = {1}, keys[32];
    for (uint8_t i = 0; i < 32; ++i) {
        image_key[i] = uint8_t(0x40 + i);
    }
    for (uint8_t i = 0; i < 16; ++i) {
        seed[4 + i] = uint8_t(0xA0 + i);
        if (from == 0) {
            image[0x370 + i] = static_cast<char>(seed[4 + i]);
        }
    }
    tsr::crypto::AesKey tweak_key, data_key;
    if (!tsr::crypto::HmacSha256(image_key, sizeof(image_key), seed, sizeof(seed), keys) ||
        !tweak_key.Init(tsr::crypto::AesMode::kEcb, keys) || !data_key.Init(tsr::crypto::AesMode::kEcb, keys + 16)) {
        throw std::runtime_error("no package keys");
    }
    for (size_t at = from == 0 ? kPackagePfsc : 0; at < image.size(); at += 0x1000) {
        EncryptSector(image, at, tweak_key, data_key, from);
    }
}

// What is in front of the image: the header, the keys and param.sfo.
inline std::string PackageHead(const std::string& sfo, uint64_t image_size) {
    constexpr size_t kTable = 0x1000, kKeys = 0x2000, kImageKey = 0x2800, kSfo = 0x3000;
    std::string out(kPackagePfs, '\0');
    PutBe(out, 0x00, uint32_t(0x7F434E54));
    PutBe(out, 0x10, uint32_t(3));
    PutBe(out, 0x18, uint32_t(kTable));
    PutBe(out, 0x410, uint64_t(kPackagePfs));
    PutBe(out, 0x418, image_size);
    PutBe(out, 0x430, kPackagePfs + image_size);
    PutBe(out, 0x43C, uint32_t(std::min<uint64_t>(image_size, 0x40000000)));
    const auto entry = [&](size_t row, uint32_t id, uint32_t flags, size_t offset, size_t size) {
        PutBe(out, kTable + row * 32, id);
        PutBe(out, kTable + row * 32 + 12, flags);
        PutBe(out, kTable + row * 32 + 16, uint32_t(offset));
        PutBe(out, kTable + row * 32 + 20, uint32_t(size));
    };
    entry(0, 0x10, 0, kKeys, 0x800);
    entry(1, 0x20, 3u << 12, kImageKey, 256);
    entry(2, 0x1000, 0, kSfo, sfo.size());
    const std::vector<uint8_t> entry_cipher = FromHex(kEntryKeyCipher);
    out.replace(kKeys + 32 + 7 * 32 + 3 * 256, 256, reinterpret_cast<const char*>(entry_cipher.data()), 256);

    uint8_t seal[64], iv_key[32], entry_key[32];
    for (uint8_t i = 0; i < 32; ++i) {
        entry_key[i] = uint8_t(0x10 + i);
    }
    std::memcpy(seal, out.data() + kTable + 32, 32);
    std::memcpy(seal + 32, entry_key, 32);
    std::vector<uint8_t> image_cipher = FromHex(kImageKeyCipher);
    tsr::crypto::AesKey seal_key;
    if (!tsr::crypto::Sha256(seal, sizeof(seal), iv_key) || !seal_key.Init(tsr::crypto::AesMode::kCbc, iv_key + 16) ||
        !seal_key.Encrypt(image_cipher.data(), image_cipher.size(), iv_key)) {
        throw std::runtime_error("cannot seal the image key");
    }
    out.replace(kImageKey, 256, reinterpret_cast<const char*>(image_cipher.data()), 256);
    out.replace(kSfo, sfo.size(), sfo);
    return out;
}

// A fake package that holds `files`, with their sce_sys/param.sfo as its metadata entry.
inline std::string FakePackage(Files files) {
    const std::string sfo = files.at("sce_sys/param.sfo");
    files.erase("sce_sys/param.sfo");

    const std::string inner = InnerFileSystem(files);
    std::string image(kPackagePfsc, '\0');
    std::string compressed = "PFSC";
    compressed.resize(0x0C);
    AppendLe(compressed, uint32_t(kPfsBlock));
    AppendLe(compressed, uint64_t(kPfsBlock));
    AppendLe(compressed, uint64_t(0x400));
    AppendLe(compressed, uint64_t(kPfsBlock));
    AppendLe(compressed, uint64_t(inner.size()));
    compressed.resize(0x400);
    for (size_t block = 0; block <= inner.size() / kPfsBlock; ++block) {
        AppendLe(compressed, uint64_t(kPfsBlock + block * kPfsBlock));
    }
    compressed.resize(kPfsBlock);
    image += compressed + inner;

    EncryptImage(image);
    return PackageHead(sfo, image.size()) + image;
}

// ------------------------------------------------------------ the port folder ---

// The file every build needs whose name is the longest.
inline fs::path LongestGameFile(const fs::path& app0) {
    std::string_view longest;
    for (const std::string_view name : tsr::kSharedGameFiles) {
        longest = name.size() > longest.size() ? name : longest;
    }
    return app0 / tsr::PathFromUtf8(std::string(longest));
}

// Places the port where LongestGameFile of an installed build has a path of that many characters.
struct LongestPath {
    size_t characters;
};

// A port folder with the player's own files, and the installer run on it.
class Port {
public:
    explicit Port(const fs::path& name = "port", const fs::path& parent = fs::temp_directory_path())
        : Port(parent, [&](const fs::path& temp) { return temp / name; }) {}
    explicit Port(LongestPath longest)
        : Port(fs::temp_directory_path(), [&](const fs::path& temp) {
              const size_t below = LongestGameFile(fs::path("game") / "prepared" / All().front().folder).native().size() + 1;
              return OfLength(temp, longest.characters - below, "the port");
          }) {}

    const fs::path& temp() const { return temp_.path(); }
    const fs::path& folder() const { return folder_; }
    const tsr::GameRoots& roots() const { return roots_; }
    tsr::GamePaths Paths(const tsr::GameBuild& build) const { return tsr::BuildPaths(roots_, build); }

    // A folder of the player's, outside the port's.
    fs::path Source(const fs::path& name, const Files& files) const {
        const fs::path folder = temp_.path() / "player" / name;
        WriteTree(folder, files);
        return folder;
    }

    tsr::InstallResult Install(const fs::path& source, tsr::PackageKind kind = tsr::PackageKind::kAny, tsr::InstallHooks hooks = {},
                               tsr::InstallSource from = tsr::InstallSource::kFolder) const {
        hooks.expected = kind;
        if (!hooks.build_image) {
            hooks.build_image = MakeImage;
        }
        return tsr::InstallGame(from, source, roots_, hooks, All());
    }
    tsr::InstallResult InstallPackage(const fs::path& package, tsr::PackageKind kind = tsr::PackageKind::kAny,
                                      tsr::InstallHooks hooks = {}) const {
        return Install(package, kind, std::move(hooks), tsr::InstallSource::kPackage);
    }

    bool Ready(const tsr::GameBuild& build) const {
        const tsr::GameCheck check = tsr::CheckGameFiles(Paths(build), All());
        return check.state == tsr::GameFileState::kValid && check.build == &build;
    }
    // The build is installed and its folder holds these files and the marker, nothing else.
    bool Holds(const tsr::GameBuild& build, const Files& files) const {
        Files installed = ReadTree(Paths(build).app0);
        return Ready(build) && installed.erase(tsr::kPreparedMarker) == 1 && installed == files;
    }
    bool Installed(const tsr::GameBuild& build) const { return Exists(Paths(build).app0) || Exists(Paths(build).image_dir); }
    std::string Active() const {
        const tsr::GameBuild* build = tsr::LastPreparedBuild(roots_, All());
        return build ? tsr::BuildKey(*build) : std::string();
    }

    bool UserFilesIntact() const { return Take(folder_ / "user") == user_; }
    // The first staging folder, backup or lock left beside the installed builds; empty when there is none.
    std::string Leftover() const {
        for (const fs::path& root : {roots_.prepared, roots_.image, folder_ / "game"}) {
            std::error_code ec;
            for (fs::directory_iterator it(Long(root), ec), end; !ec && it != end; it.increment(ec)) {
                const std::string name = tsr::Utf8(it->path().filename());
                if (name.find(".install") != std::string::npos || name.find(".removing") != std::string::npos ||
                    name == tsr::kInstallLockFile) {
                    return name;
                }
            }
        }
        return {};
    }
    bool Clean() const {
        const std::string name = Leftover();
        if (!name.empty()) {
            std::printf("left behind: %s\n", name.c_str());
        }
        return name.empty();
    }
    Files GameFiles() const { return ReadTree(folder_ / "game"); }

private:
    Port(const fs::path& parent, const std::function<fs::path(const fs::path& temp)>& place)
        : temp_(parent), folder_(place(temp_.path())), roots_{folder_ / "game" / "prepared", folder_ / "game" / "image"} {
        Write(folder_ / "user" / "tsr.ini", "text_language = english\n");
        Write(folder_ / "user" / "savedata" / "1" / "CUSA19610" / "ROBO13" / "ROBO13.DAT", "a save");
        Write(folder_ / "user" / "trophies" / "CUSA19610.dat", "unlocked trophies");
        user_ = Take(folder_ / "user");
    }

    TempFolder temp_;
    fs::path folder_;
    tsr::GameRoots roots_;
    Snapshot user_;
};

// What the last followed installation was doing when it ended.
struct InstallTrace {
    std::string source, stage, files;
    tsr::InstallStatus status = tsr::InstallStatus::kInstalled;
    std::string detail;
};
inline InstallTrace last_install;

inline bool Expect(const tsr::InstallResult& result, tsr::InstallStatus status) {
    if (result.status != status) {
        std::printf("status %d instead of %d: %s\n", static_cast<int>(result.status), static_cast<int>(status), result.detail.c_str());
        std::printf("  expected \"%s\", received \"%s\"\n", tsr::DescribeInstall(status).title.c_str(), tsr::DescribeInstall(result).title.c_str());
        if (result.status == last_install.status && result.detail == last_install.detail) {
            std::printf("  source: %s\n  stage: %s\n%s", last_install.source.c_str(), last_install.stage.c_str(), last_install.files.c_str());
        }
    }
    return result.status == status;
}

// The files every game needs, as the system finds them in `folder`.
inline std::string StateOfFiles(const fs::path& folder) {
    std::string text;
    for (const std::string name : tsr::kSharedGameFiles) {
        const fs::path file = Long(folder / tsr::PathFromUtf8(name));
        std::error_code ec;
        const uintmax_t size = fs::file_size(file, ec);
        text += "  " + name + ": " + (ec ? "not found, system error " + std::to_string(ec.value()) : std::to_string(size) + " bytes") +
                (std::ifstream(file, std::ios::binary) ? ", opens" : ", does not open");
        if (ec) {
            for (const auto& [other, contents] : ReadTree(folder)) {
                text += other.substr(other.rfind('/') + 1) == name.substr(name.rfind('/') + 1) ? ", found as " + other : "";
            }
        }
        text += "\n";
    }
    return text;
}

// ----------------------------------------------------------- links and faults ---

class Faults {
public:
    explicit Faults(tsr::installfs::FaultHook hook) { tsr::installfs::SetFaultHookForTesting(std::move(hook)); }
    ~Faults() { tsr::installfs::SetFaultHookForTesting({}); }
    Faults(const Faults&) = delete;
    Faults& operator=(const Faults&) = delete;
};

// A link to a folder that needs no privilege: a junction on Windows, a symbolic link elsewhere.
inline void LinkFolder(const fs::path& target, const fs::path& link) {
#ifdef _WIN32
    struct MountPoint {
        DWORD tag;
        WORD data_length, reserved;
        WORD target_offset, target_length, shown_offset, shown_length;
        wchar_t names[1024];
    };
    fs::create_directories(link);
    const std::wstring shown = fs::path(target).make_preferred().native(), native = L"\\??\\" + shown;
    MountPoint data{};
    if (native.size() + shown.size() + 2 > std::size(data.names)) {
        throw std::runtime_error("junction target too long");
    }
    std::copy(native.begin(), native.end(), data.names);
    std::copy(shown.begin(), shown.end(), data.names + native.size() + 1);
    data.tag = IO_REPARSE_TAG_MOUNT_POINT;
    data.target_length = WORD(native.size() * sizeof(wchar_t));
    data.shown_offset = WORD(data.target_length + sizeof(wchar_t));
    data.shown_length = WORD(shown.size() * sizeof(wchar_t));
    data.data_length = WORD(8 + data.shown_offset + data.shown_length + sizeof(wchar_t));
    const HANDLE handle = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    DWORD returned = 0;
    const bool made = handle != INVALID_HANDLE_VALUE &&
                      DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &data, 8u + data.data_length, nullptr, 0, &returned, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
    if (!made) {
        throw std::runtime_error("cannot make a junction");
    }
#else
    fs::create_directories(link.parent_path());
    fs::create_directory_symlink(target, link);
#endif
}

} // namespace fixture
