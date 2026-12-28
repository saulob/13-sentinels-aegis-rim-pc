// Report 13S-FHA699: packages that cannot be read or unpacked. Large ones are sparse files, so nothing takes gigabytes, and
// the system's errors come from the installer's fault hook.
#include "bugreports04_lab.h"

#include "announced.h"

#include "pkg_extract.h"

using namespace repair;

namespace {

constexpr char kSmallFile[] = "b.bin";

// Two files and what makes a package of them.
Files SmallFiles(size_t bytes = 3 * kPfsBlock + 77) {
    return {{"a.bin", "the first file"}, {kSmallFile, Noise(bytes, 3)}, {"sce_sys/param.sfo", GameSfo(Usa())}};
}

struct Unpacked {
    PackageResult result;
    Files files;
};
Unpacked Unpack(const fs::path& file) {
    const TempFolder folder;
    Package package;
    Unpacked done{package.Open(Long(file)), {}};
    if (done.result.ok()) {
        done.result = package.LoadFiles();
    }
    if (done.result.ok()) {
        done.result = package.Extract(folder.path() / "out", {});
        done.files = ReadTree(folder.path() / "out");
    }
    return done;
}
Unpacked Unpack(const Crafted& crafted) {
    const TempFolder folder;
    REQUIRE(crafted.WriteTo(folder.path() / "game.pkg"));
    return Unpack(folder.path() / "game.pkg");
}
void Unpacks(const Files& files, const Shape& shape = {}) {
    const Unpacked done = Unpack(Crafted(files, shape));
    CHECK(done.result.ok() && done.files == files);
}

// An opened package and its file.
class Opened {
public:
    explicit Opened(const Crafted& crafted) {
        REQUIRE(crafted.WriteTo(folder_.path() / "game.pkg"));
        REQUIRE(package.Open(Long(folder_.path() / "game.pkg")).ok() && package.LoadFiles().ok());
    }
    std::string Range(const std::string& file, uint64_t offset, size_t length) {
        std::vector<uint8_t> bytes;
        const PackageResult read = package.ReadFileRange(file, offset, length, bytes);
        CHECK(read.ok());
        return {bytes.begin(), bytes.end()};
    }

private:
    const TempFolder folder_;

public:
    Package package;
};

// The reported situation: after the first 16 MiB of ROBO_US.CPK 30 percent of the game is in place.
const Files& ReportedGame() {
    static const Files game = LargeGame(Usa(), 55'000'000);
    return game;
}
const Crafted& ReportedPackage() {
    static const Crafted package(ReportedGame(), {.compressed = true});
    return package;
}
constexpr uint64_t kChunkBlocks = kChunk / kPfsBlock;

// ---------------------------------------------------------------- valid packages ---

void SmallPackage() {
    for (const bool compressed : {false, true}) {
        const Site port;
        const Files game = LabGame(Usa());
        CHECK(Expect(Install(port, kPackage, Crafted(game, {.compressed = compressed}).In(port), kBase), Status::kInstalled));
        CHECK(Holds(port, Usa(), game) && port.Clean());
    }
}
void LargePackage() {
    const Site port;
    CHECK(Expect(Install(port, kPackage, ReportedPackage().In(port), kBase), Status::kInstalled));
    CHECK(Holds(port, Usa(), ReportedGame()) && port.Clean());
}
void Beyond(uint64_t limit) {
    const Site port;
    const Files game = LabGame(Usa());
    const Crafted package(game, {.far_file = kArchive, .far_at = limit + 0x35000});
    REQUIRE(package.size() > limit && package.At(kArchive) == limit + 0x35000);
    CHECK(Expect(Install(port, kPackage, package.In(port), kBase), Status::kInstalled));
    CHECK(Holds(port, Usa(), game));
}
void Beyond2GiB() { Beyond(2 * kGiB); }
// Also a file of 5 GiB inside the package, which is read in places and not written out.
void Beyond4GiB() {
    Beyond(4 * kGiB);
    const uint64_t blocks = 5 * kGiB / kPfsBlock, at_2 = 2 * kGiB / kPfsBlock, at_4 = 4 * kGiB / kPfsBlock;
    Opened open(Crafted(SmallFiles(), {.long_file = "z.bin", .long_blocks = blocks, .marked = {0, at_2 - 1, at_2, at_4 - 1, at_4, blocks - 1}}));
    CHECK(open.package.total_bytes() > 5 * kGiB);
    for (const uint64_t limit : {at_2, at_4}) {
        CHECK(open.Range("z.bin", limit * kPfsBlock - 10, 20) == MarkedBlock(limit - 1).substr(kPfsBlock - 10) + MarkedBlock(limit).substr(0, 10));
        CHECK(open.Range("z.bin", limit * kPfsBlock, 20) == MarkedBlock(limit).substr(0, 20));
    }
    CHECK(open.Range("z.bin", 0, 20) == MarkedBlock(0).substr(0, 20));
    CHECK(open.Range("z.bin", blocks * kPfsBlock - 20, 20) == MarkedBlock(blocks - 1).substr(kPfsBlock - 20));
    CHECK(open.Range("z.bin", (at_4 + 1) * kPfsBlock, 20) == std::string(20, '\0'));
}

void FarFile(uint64_t at) {
    const About about("data at " + std::to_string(at));
    const Shape shape{.far_file = kSmallFile, .far_at = at};
    CHECK(Crafted(SmallFiles(), shape).At(kSmallFile) == at);
    Unpacks(SmallFiles(), shape);
}
void Before2GiB() {
    FarFile(2 * kGiB - kPfsBlock);
    FarFile(2 * kGiB - 0x1000);
}
void At2GiB() { FarFile(2 * kGiB); }
void After2GiB() { FarFile(2 * kGiB + 0x1000); }
void Before4GiB() {
    FarFile(4 * kGiB - kPfsBlock);
    FarFile(4 * kGiB - 0x1000);
}
void At4GiB() { FarFile(4 * kGiB); }
void After4GiB() { FarFile(4 * kGiB + 0x1000); }

void LastPartialBlock() {
    for (const size_t size : {size_t(1), kPfsBlock - 1, kPfsBlock, kPfsBlock + 1, 2 * kPfsBlock + 10}) {
        const About about(std::to_string(size) + " bytes");
        for (const bool compressed : {false, true}) {
            Unpacks(SmallFiles(size), {.compressed = compressed});
        }
    }
    Unpacks(Overlay(SmallFiles(), {{"empty.bin", ""}}));
}
void FirstBlock() {
    const Files files = SmallFiles();
    Opened open{Crafted(files)};
    for (const size_t length : {size_t(1), size_t(0x1001), kPfsBlock}) {
        CHECK(open.Range(kSmallFile, 0, length) == files.at(kSmallFile).substr(0, length));
    }
}
void LastBlock() {
    const Files files = SmallFiles();
    const std::string& bytes = files.at(kSmallFile);
    Opened open{Crafted(files)};
    for (const size_t length : {size_t(1), size_t(77), size_t(78), kPfsBlock}) {
        CHECK(open.Range(kSmallFile, bytes.size() - length, length) == bytes.substr(bytes.size() - length));
    }
}
void AcrossChunks() {
    const std::string& bytes = ReportedGame().at(kArchive);
    Opened open(ReportedPackage());
    CHECK(open.Range(kArchive, kChunk - 100, 200) == bytes.substr(kChunk - 100, 200));
    CHECK(open.Range(kArchive, kChunk - kPfsBlock - 5, kChunk + 2 * kPfsBlock) == bytes.substr(kChunk - kPfsBlock - 5, kChunk + 2 * kPfsBlock));
}

// ---------------------------------------------------------------- reads that end early ---

void PartialReads() {
    const std::string source = Noise(100'000, 5);
    for (const size_t most : {size_t(1), size_t(7), size_t(4096), source.size()}) {
        std::string bytes(source.size(), '\0');
        size_t received = 0;
        CHECK(installfs::ReadAllWith(bytes.data(), bytes.size(), [&](size_t done, void* to, size_t size) {
            const size_t now = std::min(most, size);
            std::memcpy(to, source.data() + done, now);
            return int64_t(now);
        }, received));
        CHECK(received == source.size() && bytes == source);
    }
}

// The package loses its end after `share` percent of the game is in place.
InstallResult CutWhileReading(const Port& port, int share) {
    const fs::path package = ReportedPackage().In(port);
    const uint64_t cut = ReportedPackage().At(kArchive, kChunkBlocks + 40);
    bool reached = false, done = false;
    InstallHooks hooks;
    hooks.progress = [&](uint64_t at, uint64_t total) { return reached |= 100 * at / total >= uint64_t(share), true; };
    const Faults faults([&](std::string_view operation, const fs::path&) {
        if (reached && operation == "read file" && !std::exchange(done, true)) {
            fs::resize_file(Long(package), cut);
        }
        return std::error_code();
    });
    const InstallResult result = Install(port, kPackage, package, kBase, hooks);
    CHECK(done && result.fault.offset < cut && result.fault.received == cut - result.fault.offset);
    return result;
}
void UnexpectedEnd() {
    const Site port;
    const InstallResult result = CutWhileReading(port, 30);
    CHECK(Expect(result, Status::kReadFailed) && result.fault.kind == PackageFault::kUnexpectedEnd && !result.access.failed());
    CHECK(result.fault.received < result.fault.expected && result.fault.source_changed);
    CHECK(result.file == kArchive && port.GameFiles().empty() && port.Clean());
}
void Truncated() {
    const Site port;
    const Crafted whole(LabGame(Usa()));
    const fs::path package = whole.In(port);
    fs::resize_file(Long(package), whole.size() - 5000);
    const InstallResult cut = Refuse(port, kPackage, package, kBase, Status::kIncomplete);
    CHECK(cut.bytes_present == whole.size() - 5000 && cut.bytes_expected == whole.size() && Says(cut, "The package is incomplete"));

    // A copy that has its full size and holes where its data was never written.
    REQUIRE(whole.WriteTo(package));
    {
        std::fstream hole(Long(package), std::ios::binary | std::ios::in | std::ios::out);
        hole.seekp(std::streamoff((whole.At(kArchive) + 0xFFF) & ~uint64_t(0xFFF)));
        hole << std::string(0x2000, '\0');
    }
    const InstallResult empty = Refuse(port, kPackage, package, kBase, Status::kReadFailed);
    CHECK(empty.fault.kind == PackageFault::kNeverWritten && empty.file == kArchive);
    CHECK(empty.fault.block == whole.layout.first.at(kArchive) && Says(empty, "a part of it is empty"));
}
void ChangedWhileReading() {
    const Files game = LabGame(Usa());
    for (const bool grows : {true, false}) {
        const Site port;
        const fs::path package = Crafted(game).In(port);
        bool changed = false;
        InstallHooks hooks;
        hooks.progress = [&](uint64_t, uint64_t) {
            if (!std::exchange(changed, true)) {
                if (grows) {
                    std::ofstream(Long(package), std::ios::binary | std::ios::app) << "more";
                } else {
                    fs::last_write_time(Long(package), fs::last_write_time(Long(package)) + std::chrono::hours(1));
                }
            }
            return true;
        };
        const InstallResult result = Install(port, kPackage, package, kBase, hooks);
        CHECK(Expect(result, Status::kReadFailed) && result.fault.source_changed && Says(result, "The package changed during the installation"));
        CHECK(port.GameFiles().empty() && port.Clean());
    }
}

// ---------------------------------------------------------------- the system's errors ---

InstallResult FailsWith(const Site& port, int share, std::errc error) {
    const fs::path package = ReportedPackage().In(port);
    const FailsAt failing(share, error);
    return Refuse(port, kPackage, package, kBase, Status::kReadFailed, failing.hooks);
}
void DeviceGone() {
    for (const std::errc error : {std::errc::no_such_device, std::errc::no_such_device_or_address}) {
        const Site port;
        const InstallResult result = FailsWith(port, 30, error);
        CHECK(result.access.code == error && result.fault.kind == PackageFault::kSystem);
        CHECK(Says(result, "Check that the drive is connected"));
    }
}
void ReadError() {
    const Site port;
    const fs::path package = Crafted(LabGame(Usa())).In(port);
    int reads = 0;
    {
        const Port other;
        const Faults counting([&](std::string_view operation, const fs::path&) { return reads += operation == "read file", std::error_code(); });
        REQUIRE(Install(other, kPackage, package, kBase).ok());
    }
    REQUIRE(reads > 8);
    for (const int after : {0, 1, 2, 4, reads / 2, reads - 1}) {
        const About about("after " + std::to_string(after) + " of " + std::to_string(reads) + " reads");
        const Faults faults(FailOn("read file", "game.pkg", std::errc::io_error, after));
        const InstallResult result = Refuse(port, kPackage, package, kBase, Status::kReadFailed);
        CHECK(result.access.code == std::errc::io_error && result.fault.kind == PackageFault::kSystem);
        CHECK(!Says(result, "damaged") && !Says(result, "not valid") && !Says(result, "ncomplete"));
    }
}

// ---------------------------------------------------------------- damaged packages ---

// The game with the damage is refused for it, and without it installed.
InstallResult Damaged(Shape shape, PackageFault::Kind kind) {
    const Site port;
    const Files game = LabGame(Usa());
    const InstallResult result = Refuse(port, kPackage, Crafted(game, shape).In(port), kBase, Status::kReadFailed);
    CHECK(result.fault.kind == kind && !result.access.failed() && !result.fault.source_changed);
    CHECK(Line(result, "problem") == PackageFaultName(kind));
    shape.inner = {};
    shape.blocks = {};
    shape.map = {};
    shape.block_header = shape.head = {};
    CHECK(Expect(Install(port, kPackage, Crafted(game, shape).In(port), kBase), Status::kInstalled) && Holds(port, Usa(), game));
    return result;
}

void DoesNotUnpack() {
    const std::pair<std::string, int> cases[] = {{"\x78\x01 this is not what zlib writes", Z_DATA_ERROR}, {Zipped(std::string(3 * kPfsBlock, 'x')), Z_BUF_ERROR}};
    for (const auto& [block, code] : cases) {
        Shape shape{.compressed = true};
        size_t at = 0;
        shape.blocks = [&](std::vector<std::string>& stored, const InnerLayout& layout) { stored[at = layout.first.at(kArchive)] = block; };
        const InstallResult result = Damaged(shape, PackageFault::kDecompression);
        CHECK(result.fault.decompression == code && result.fault.block == at && result.fault.expected == block.size() && result.file == kArchive);
        CHECK(Line(result, "unpacking") == "zlib result " + std::to_string(code));
        CHECK(Says(result, "could not be unpacked"));
    }
}
void WrongBlockSize() {
    for (const uint64_t size : {uint64_t(0), kPfsBlock + 1, uint64_t(40) << 20}) {
        Shape shape;
        shape.map = [size](std::vector<uint64_t>& map, const InnerLayout& layout) {
            const size_t first = layout.first.at(kArchive);
            map[first + 1] = map[first] + size;
        };
        const InstallResult result = Damaged(shape, PackageFault::kInvalidBlock);
        CHECK(result.fault.received == size && result.file == kArchive);
    }
    // The real package of CUSA18093 VERSION 01.01 has such a block. It belongs to no file, so nothing is wrong with it.
    const Site port(Of(kAsia100));
    const Files game = LabGame(Of(kAsia100));
    const Crafted package(game, {.compressed = true, .far_file = "ROBO_TW.CPK", .far_at = 64ull << 20});
    CHECK(Expect(Install(port, kPackage, package.In(port), kBase), Status::kInstalled) && Holds(port, Of(kAsia100), game));
}
void WrongBlockRange() {
    for (const uint32_t first : {uint32_t(0x00FFFFFF), uint32_t(0xFFFFFFFF)}) {
        Damaged({.inner = [first](std::string& inner, const InnerLayout& layout) { SetValue(inner, InodeAt(layout, kArchive) + kInodeFirstAt, first); }},
                PackageFault::kInvalidRange);
    }
}
void OffsetPastTheEnd() {
    Shape shape{.far_file = kArchive, .far_at = 32ull << 20};
    shape.map = [](std::vector<uint64_t>& map, const InnerLayout& layout) {
        for (size_t i = layout.unused + 1; i < map.size(); ++i) {
            map[i] += kGiB;
        }
    };
    const InstallResult result = Damaged(shape, PackageFault::kInvalidRange);
    CHECK(result.fault.offset > kGiB && result.file == kArchive);
}
void WrongBlockCount() {
    Damaged({.block_header = [](std::string& header) { SetValue(header, 0x28, uint64_t(6 * kPfsBlock)); }}, PackageFault::kInvalidRange);
    Damaged({.inner = [](std::string& inner, const InnerLayout& layout) { SetValue(inner, InodeAt(layout, kArchive) + kInodeBlocksAt, uint32_t(0)); }},
            PackageFault::kInvalidRange);
}
void Overflows() {
    const auto inode = [](size_t field, auto value) {
        return [=](std::string& inner, const InnerLayout& layout) { SetValue(inner, InodeAt(layout, kArchive) + field, value); };
    };
    constexpr uint64_t kMost = std::numeric_limits<uint64_t>::max();
    Damaged({.inner = inode(kInodeSizeAt, std::numeric_limits<int64_t>::max())}, PackageFault::kInvalidRange);
    Damaged({.inner = inode(kInodeBlocksAt, std::numeric_limits<uint32_t>::max())}, PackageFault::kInvalidRange);
    Damaged({.map = [](std::vector<uint64_t>& map, const InnerLayout& layout) { map[layout.first.at(kArchive) + 1] = kMost - 0xFF; }}, PackageFault::kInvalidBlock);
    for (const size_t field : {size_t(0x18), size_t(0x28)}) {
        Damaged({.block_header = [field](std::string& header) { SetValue(header, field, std::numeric_limits<int64_t>::max()); }}, PackageFault::kInvalidRange);
    }
    for (const size_t field : {size_t(0x30), size_t(0x38), size_t(0x410), size_t(0x418)}) {
        Damaged({.head = [field](std::string& head) { PutBe(head, field, kMost - 0xFFF); }}, PackageFault::kInvalidRange);
    }
    constexpr size_t kSfoRow = 0x1000 + 2 * 32;
    Damaged({.head = [](std::string& head) { PutBe(head, kSfoRow + 16, uint32_t(0xFFFFFFFF)); PutBe(head, kSfoRow + 20, uint32_t(0xFFFFFFFF)); }},
            PackageFault::kInvalidRange);
}
void Underflows() {
    Damaged({.inner = [](std::string& inner, const InnerLayout& layout) { SetValue(inner, InodeAt(layout, kArchive) + kInodeSizeAt, int64_t(-1)); }},
            PackageFault::kInvalidRange);
    const Files files = SmallFiles();
    const uint64_t size = files.at(kSmallFile).size();
    Opened open{Crafted(files)};
    std::vector<uint8_t> bytes;
    CHECK(!open.package.ReadFileRange(kSmallFile, size + 1, 1, bytes).ok());
    CHECK(!open.package.ReadFileRange(kSmallFile, size, 1, bytes).ok());
    CHECK(!open.package.ReadFileRange(kSmallFile, 1, std::numeric_limits<size_t>::max(), bytes).ok() && bytes.empty());
    CHECK(open.package.ReadFileRange(kSmallFile, size, 0, bytes).ok() && bytes.empty());
}
void NoAdvance() {
    char byte = 0;
    for (const int64_t answer : {int64_t(0), int64_t(-1)}) {
        int calls = 0;
        size_t received = 0;
        CHECK(!installfs::ReadAllWith(&byte, 1, [&](size_t, void*, size_t) { return ++calls, answer; }, received));
        CHECK(calls == 1 && received == 0);
    }
    // A folder entry without a length ends its folder.
    const Site port;
    const Crafted package(LabGame(Usa()), {.inner = [](std::string& inner, const InnerLayout&) { SetValue(inner, 3 * kPfsBlock + 12, int32_t(0)); }});
    CHECK(!Install(port, kPackage, package.In(port), kBase).ok() && port.GameFiles().empty() && port.Clean());
}
void ReadsAgainAfterAnError() {
    const TempFolder folder;
    const fs::path file = folder.path() / "game.bin";
    const std::string contents = Noise(5000, 9);
    Write(file, contents);
    installfs::OpenFile in;
    installfs::FsError error;
    uint64_t size = 0;
    size_t received = 0;
    std::string bytes(100, '\0');
    REQUIRE(installfs::OpenToRead(file, in, size, error));
    {
        const Faults faults(FailOn("read file", "game.bin", std::errc::io_error));
        CHECK(!installfs::ReadAt(in, 0, bytes.data(), bytes.size(), received, file, error) && error.code == std::errc::io_error);
    }
    error = {};
    CHECK(!installfs::ReadAt(in, 4950, bytes.data(), bytes.size(), received, file, error) && received == 50 && !error.failed());
    CHECK(installfs::ReadAt(in, 1000, bytes.data(), bytes.size(), received, file, error) && bytes == contents.substr(1000, 100));
}

// ---------------------------------------------------------------- at 30 percent ---

void CancelledInArchive() {
    const Site port;
    SetUp(port);
    const fs::path package = ReportedPackage().In(port);
    InstallHooks hooks = Replacing();
    uint64_t stopped = 0;
    hooks.progress = [&](uint64_t done, uint64_t total) { return 100 * done / total < 30 || (stopped = done, false); };
    Refuse(port, kPackage, package, kBase, Status::kCancelled, hooks);
    CHECK(stopped >= kChunk && Holds(port, Usa(), LabGame(Usa())));
}
void AtThirtyPercent() {
    const Site port;
    const InstallResult result = FailsWith(port, 30, std::errc::io_error);
    CHECK(PercentDone(result) == "30%" && result.file == kArchive && result.stage == "Unpacking the game files...");
    CHECK(result.fault.first_block == ReportedPackage().layout.first.at(kArchive) + kChunkBlocks && result.fault.block_count == kChunkBlocks);
    CHECK(result.fault.offset == (ReportedPackage().At(kArchive, kChunkBlocks) - kPackagePfs) / 0x1000 * 0x1000 + kPackagePfs);
    CHECK(Has(Line(result, "progress"), " bytes (30%)") && Line(result, "file") == kArchive);
    CHECK(Says(result, "It stopped at 30%, with ROBO_US.CPK."));
}
void SamePointTwice() {
    const Site port;
    const InstallResult first = FailsWith(port, 30, std::errc::io_error), second = FailsWith(port, 30, std::errc::io_error);
    CHECK(first.diagnostics == second.diagnostics && first.fault.offset == second.fault.offset);
}
void DifferentPoints() {
    const Site port;
    const InstallResult first = FailsWith(port, 30, std::errc::io_error), second = FailsWith(port, 60, std::errc::io_error);
    CHECK(first.fault.offset < second.fault.offset && first.fault.first_block + kChunkBlocks == second.fault.first_block);
    CHECK(second.bytes_done == first.bytes_done + kChunk && second.bytes_total == first.bytes_total);
    CHECK(PercentDone(first) == "30%" && PercentDone(second) != PercentDone(first) && Line(first, "position") != Line(second, "position"));
}

// ---------------------------------------------------------------- writing ---

InstallResult FailsToWrite(const Site& port, const char* operation, std::errc error, Status status, int after = 0) {
    const fs::path package = ReportedPackage().In(port);
    const Faults faults(FailOn(operation, kArchive, error, after));
    const InstallResult result = Refuse(port, kPackage, package, kBase, status);
    CHECK(result.cause.operation == operation && result.cause.code == error && result.file == kArchive && !result.access.failed());
    CHECK(result.folder == "game/prepared/CUSA19610-1.00" && Line(result, "temporary files") == "removed");
    return result;
}
void WriteError() {
    const Site port;
    const InstallResult result = FailsToWrite(port, "write", std::errc::io_error, Status::kWriteFailed, 1);
    CHECK(PercentDone(result) == "30%" && Says(result, "could not be written to the port's folder game/prepared/CUSA19610-1.00"));
}
void FlushError() {
    const Site port;
    FailsToWrite(port, "flush", std::errc::io_error, Status::kWriteFailed);
}
void SpaceRunsOut() {
    const Site port;
    CHECK(Says(FailsToWrite(port, "write", std::errc::no_space_on_device, Status::kNoSpace, 1), "Not enough free space"));
    const fs::path package = Crafted(LabGame(Usa())).In(port, "small.pkg");
    const Faults faults(FailOn("write", kPreparedMarker, std::errc::no_space_on_device));
    Refuse(port, kPackage, package, kBase, Status::kNoSpace);
}
void InstallsAfterAnError() {
    const Site port;
    FailsWith(port, 30, std::errc::io_error);
    CHECK(Expect(Install(port, kPackage, port.temp() / "player" / "game.pkg", kBase), Status::kInstalled));
    CHECK(Holds(port, Usa(), ReportedGame()) && port.Clean());
}
void CleansUp() {
    const Site port;
    CHECK(Line(FailsWith(port, 30, std::errc::io_error), "temporary files") == "removed");
    FailsToWrite(port, "write", std::errc::io_error, Status::kWriteFailed, 2);
    FailsToWrite(port, "create file", std::errc::io_error, Status::kWriteFailed);
    CHECK(!Exists(port.Paths(Usa()).app0) && !Exists(port.Paths(Usa()).image_dir));
}
void NeverPartlyInstalled() {
    const Site port;
    const fs::path package = Crafted(LabGame(Usa()), {.compressed = true}).In(port);
    const char* const steps[] = {"read file", "create file", "write", "flush", "create folder", "rename"};
    for (const char* step : steps) {
        const About about(step);
        const Faults faults(FailOn(step, step == std::string_view("rename") ? "CUSA19610-1.00.install-temp" : "", std::errc::io_error, 0));
        CHECK(!Install(port, kPackage, package, kBase).ok());
        CHECK(port.GameFiles().empty() && !Ready(port, Usa()));
    }
    InstallHooks failing;
    failing.build_image = [](const fs::path&, const fs::path&) { return std::string("no boot image"); };
    Refuse(port, kPackage, package, kBase, Status::kPrepareFailed, failing);
    CHECK(port.GameFiles().empty());
}
void EveryByte() {
    Files files = SmallFiles();
    for (uint32_t i = 0; i < 24; ++i) {
        const size_t size = 1 + (i * 40503u) % (3 * kPfsBlock);
        files["folder " + std::to_string(i % 5) + "/file " + std::to_string(i)] = i % 2 ? Noise(size, i) : std::string(size, char('A' + i));
    }
    for (const bool compressed : {false, true}) {
        Unpacks(files, {.compressed = compressed});
        Opened open(Crafted(files, {.compressed = compressed}));
        for (const PackageFile& file : open.package.Files()) {
            std::vector<uint8_t> bytes;
            CHECK(open.package.ReadFile(file.path, 1ull << 30, bytes).ok() && std::string(bytes.begin(), bytes.end()) == files.at(file.path));
        }
    }
}

constexpr Scenario kScenarios[] = {
    {56, "a small package", SmallPackage},
    {57, "a package with a large archive", LargePackage},
    {58, "a package beyond 2 GiB", Beyond2GiB},
    {59, "a package, and a file in one, beyond 4 GiB", Beyond4GiB},
    {60, "data right before 2 GiB", Before2GiB},
    {61, "data at 2 GiB", At2GiB},
    {62, "data right behind 2 GiB", After2GiB},
    {63, "data right before 4 GiB", Before4GiB},
    {64, "data at 4 GiB", At4GiB},
    {65, "data right behind 4 GiB", After4GiB},
    {66, "the last block partly used", LastPartialBlock},
    {67, "the first block", FirstBlock},
    {68, "the last block", LastBlock},
    {69, "a read across the chunks", AcrossChunks},
    {70, "reads that bring a part each", PartialReads},
    {71, "the package ends while it is read", UnexpectedEnd},
    {72, "a cut package, and one with holes", Truncated},
    {73, "the package changes while it is read", ChangedWhileReading},
    {74, "the drive is gone", DeviceGone},
    {75, "the system fails to read", ReadError},
    {76, "a block that does not unpack", DoesNotUnpack},
    {77, "a block of an impossible size, used and unused", WrongBlockSize},
    {78, "blocks the package does not have", WrongBlockRange},
    {79, "an offset past the end", OffsetPastTheEnd},
    {80, "a wrong number of blocks", WrongBlockCount},
    {81, "sizes and offsets that overflow", Overflows},
    {82, "sizes that would go below zero", Underflows},
    {83, "reads that do not advance", NoAdvance},
    {84, "a read after an error", ReadsAgainAfterAnError},
    {85, "cancelled in the middle of ROBO_US.CPK", CancelledInArchive},
    {86, "the failure at exactly 30 percent", AtThirtyPercent},
    {87, "two attempts that fail at the same point", SamePointTwice},
    {88, "two attempts that fail at different points", DifferentPoints},
    {89, "a file cannot be written", WriteError},
    {90, "a file cannot be flushed", FlushError},
    {91, "the space runs out while unpacking", SpaceRunsOut},
    {92, "the same package after an error", InstallsAfterAnError},
    {93, "nothing is left of a failure", CleansUp},
    {94, "nothing is ever partly installed", NeverPartlyInstalled},
    {95, "every byte of every file", EveryByte},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, packages", argc, argv); }
