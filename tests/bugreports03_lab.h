// The European base game that five players reported, made up: its param.sfo, file list and refusals, and the update that
// completes it. The hashes are the made-up files' own; nothing here has or claims the hash of the reported executable.
#pragma once

#include "executable_lab.h"

#include "build_diagnostics.h"
#include "pkg_extract.h"

namespace europe {

using namespace lab;
using Status = InstallStatus;

inline constexpr PackageKind kBase = PackageKind::kBase, kUpdate = PackageKind::kUpdate;
inline constexpr InstallSource kPackage = InstallSource::kPackage, kFolder = InstallSource::kFolder;
inline constexpr InstallSource kSources[] = {kPackage, kFolder};
inline constexpr char kReportedEboot[] = "bcee9bea5f6a146efbdec240cfd6cf43ce8bdc63165b2d4aebc7feac9a4f8039";
inline constexpr char kLibc[] = "sce_module/libc.prx";
inline constexpr char kEurope100[] = "CUSA19620-1.00", kEurope101[] = "CUSA19620-1.01";

inline bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }
inline bool Says(const InstallResult& result, std::string_view part) {
    const InstallMessage message = DescribeInstall(result);
    return Has(message.title, part) || Has(message.text, part);
}
inline std::string Joined(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) {
        text += line + "\n";
    }
    return text;
}
inline std::string By(InstallSource from) { return from == kPackage ? "from a package" : "from a folder"; }

inline std::string ModuleFile(size_t module) { return std::string("sce_module/") + kBundledModules[module]; }

// The modules of the update packaged for older firmware.
inline Files OlderModules() {
    const std::span<const char* const> real = RealBuild(LabBuild(kEurope101)).alternate_modules;
    Files files;
    for (size_t i = 0; i < real.size(); ++i) {
        files[ModuleFile(i)] = Pack(MakeSpec(real[i], kOlderSdk, true)).file;
    }
    return files;
}

// The lab's builds with the archive sizes and the older modules of its own files.
class SizedLab {
public:
    SizedLab() {
        for (GameBuild build : Labs()) {
            if (!build.archive_sizes.empty()) {
                const Files game = LabGame(build);
                sizes_.push_back(game.at(build.regional_archive).size());
                for (const char* name : build.extra_files) {
                    sizes_.push_back(game.at(name).size());
                }
                build.archive_sizes = sizes_;
            }
            if (!build.alternate_modules.empty()) {
                for (size_t i = 0; i < std::size(kBundledModules); ++i) {
                    modules_.push_back(texts_.emplace_back(Sha256(OlderModules().at(ModuleFile(i)))).c_str());
                }
                build.alternate_modules = modules_;
            }
            builds_.push_back(build);
        }
    }
    std::span<const GameBuild> builds() const { return builds_; }

private:
    std::deque<std::string> texts_;
    std::vector<uint64_t> sizes_;
    std::vector<const char*> modules_;
    std::vector<GameBuild> builds_;
};
inline std::span<const GameBuild> Known() {
    static const SizedLab lab;
    return lab.builds();
}
inline const GameBuild& Of(std::string_view key) { return Find(Known(), key); }
inline const GameBuild& Base() { return Of(kEurope100); }
inline const GameBuild& Update() { return Of(kEurope101); }

inline Spec LibcSpec() { return MakeSpec(RealBuild(Base()).modules[0], kSdk, true); }

// A base game whose executable is whole and nobody's; its modules are the known ones.
inline Files UnknownExecutable() { return WithEboot(LabGame(Base()), LabEboot(Base(), kCodeByte)); }
// As the players reported it: the executable and libc.prx are both unknown, everything else is the known game's.
inline Files Reported() { return Overlay(UnknownExecutable(), {{kLibc, Changed(LibcSpec(), kDataByte)}}); }
// The official update brings no modules, the one for older firmware brings all three.
inline Files OfficialUpdate() { return LabUpdate(Update()); }
inline Files OlderUpdate() { return Overlay(WithEboot(LabUpdate(Update()), LabEboot(Update(), 1)), OlderModules()); }

inline fs::path PutNamed(const Port& port, const fs::path& name, const Files& files) {
    const fs::path package = port.temp() / "player" / name;
    Write(package, FakePackage(files));
    return package;
}

inline InstallResult Install(const Port& port, InstallSource from, const fs::path& path, PackageKind kind = PackageKind::kAny,
                             InstallHooks hooks = {}) {
    hooks.expected = kind;
    return FollowedInstall(port, from, path, std::move(hooks), Known());
}
inline InstallResult Join(const Port& port, const InstallPart& base, const InstallPart& update, InstallHooks hooks = {}) {
    hooks.base = base;
    return Install(port, update.source, update.path, PackageKind::kUpdateOfBase, std::move(hooks));
}

inline bool Ready(const Port& port, const GameBuild& build) {
    const GameCheck check = CheckGameFiles(port.Paths(build), Known());
    return check.state == GameFileState::kValid && check.build == &build;
}
inline bool Holds(const Port& port, const GameBuild& build, const Files& files) {
    Files installed = ReadTree(port.Paths(build).app0);
    return Ready(port, build) && installed.erase(kPreparedMarker) == 1 && installed == files;
}

// Everything a refused, cancelled or failed installation leaves as it was.
class Untouched {
public:
    explicit Untouched(const Port& port) : port_(port), games_(port.GameFiles()) {
        fs::create_directories(port.temp() / "player");
        originals_ = Take(port.temp() / "player");
    }
    void Check() const {
        CHECK(Take(port_.temp() / "player") == originals_);
        CHECK(port_.GameFiles() == games_);
        CHECK(port_.UserFilesIntact());
        CHECK(port_.Clean());
    }

private:
    const Port& port_;
    Files games_;
    Snapshot originals_;
};

inline InstallResult Refuse(const Port& port, InstallSource from, const fs::path& path, PackageKind kind, Status status, InstallHooks hooks = {}) {
    const Untouched before(port);
    const InstallResult result = Install(port, from, path, kind, std::move(hooks));
    CHECK(Expect(result, status));
    before.Check();
    return result;
}
inline InstallResult RefuseGame(const Files& game, Status status, PackageKind kind = kBase, InstallSource from = kPackage) {
    const Port port;
    return Refuse(port, from, Put(port, from, "game", game), kind, status);
}
inline InstallResult RefuseJoin(const Port& port, const InstallPart& base, const InstallPart& update, Status status, InstallHooks hooks = {}) {
    const Untouched before(port);
    const InstallResult result = Join(port, base, update, std::move(hooks));
    CHECK(Expect(result, status));
    before.Check();
    return result;
}

// A base game and an update as the player has them.
struct Pair {
    Pair(const Port& port, const Files& game, const Files& patch, InstallSource base_from = kPackage, InstallSource update_from = kPackage)
        : base{base_from, Put(port, base_from, "base", game)}, update{update_from, Put(port, update_from, "update", patch)} {}
    InstallPart base, update;
};
inline InstallResult RefusePair(const Files& game, const Files& patch, Status status) {
    const Port port;
    const Pair pair(port, game, patch);
    return RefuseJoin(port, pair.base, pair.update, status);
}
inline void InstallsPair(const Files& game, const Files& patch) {
    const Port port;
    const Pair pair(port, game, patch);
    const Snapshot originals = Take(port.temp() / "player");
    const InstallResult result = Join(port, pair.base, pair.update);
    CHECK(Expect(result, Status::kInstalled) && result.build == &Update());
    CHECK(Holds(port, Update(), Overlay(game, patch)));
    CHECK(!port.Installed(Base()));
    CHECK(Take(port.temp() / "player") == originals);
    CHECK(port.UserFilesIntact() && port.Clean());
}

inline FileIdentity Identified(const std::string& eboot, const GameBuild& named = Base()) { return Identify(eboot, named, Known()); }
inline FileIdentity IdentifiedModule(const std::string& file, size_t module, const GameBuild& named = Base()) {
    return IdentifyModule(Bytes(file), module, &named, named.title_id, Known());
}

inline auto FailOn(std::string operation, std::string name, std::errc error, int after = 0) {
    return [=, seen = 0](std::string_view running, const fs::path& path) mutable {
        return running == operation && Has(Utf8(path), name) && seen++ >= after ? std::make_error_code(error) : std::error_code();
    };
}

// A file of `size` bytes that takes no space for what was not written.
inline bool MakeSparse(const fs::path& file, uint64_t size, const std::vector<std::pair<uint64_t, std::string>>& parts) {
    Write(file, "");
#ifdef _WIN32
    const HANDLE handle = CreateFileW(Long(file).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    DWORD returned = 0;
    const bool sparse = handle != INVALID_HANDLE_VALUE && DeviceIoControl(handle, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
    if (!sparse) {
        return false;
    }
#endif
    std::error_code ec;
    fs::resize_file(Long(file), size, ec);
    std::fstream out(Long(file), std::ios::binary | std::ios::in | std::ios::out);
    for (const auto& [offset, bytes] : parts) {
        out.seekp(static_cast<std::streamoff>(offset));
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    return !ec && bool(out.flush());
}

#ifdef _WIN32
// Nobody else can open the file or folder in this scope.
class Held {
public:
    explicit Held(const fs::path& path)
        : handle_(CreateFileW(Long(path).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr)) {
        REQUIRE(handle_ != INVALID_HANDLE_VALUE);
    }
    ~Held() { CloseHandle(handle_); }
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;

private:
    HANDLE handle_;
};
#else
// Without the owner's rights in this scope.
class Held {
public:
    explicit Held(const fs::path& path) : path_(path), rights_(fs::status(path).permissions()) {
        REQUIRE(account_.ordinary());
        fs::permissions(path, fs::perms::none);
    }
    ~Held() { fs::permissions(path_, rights_); }
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;

private:
    const OrdinaryAccount account_;
    fs::path path_;
    fs::perms rights_;
};
#endif

} // namespace europe
