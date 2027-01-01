// The metadata entries of a package: contents of every length, sealed and plain, and what is refused.
// Scenarios 1 to 5 are the cases dwpickett wrote for pull request 9.
#include "pr09_lab.h"

#include "announced.h"

#include "install_report.h"

using namespace pr09;

namespace {

bool IsRefused(const PackageResult& result, PackageFault::Kind kind) {
    return result.code == PackageResult::kReadFailed && result.fault.kind == kind;
}

template <size_t size, bool sealed, bool truncated> void PullRequestCase() {
    std::string contents(size, '\x5A');
    if (size == kBindSize) {
        contents = contents.substr(0, 512) + Sha1Of(std::string_view(contents).substr(0, 512));
    }
    const Unsealed done = Unseal(Envelope({{kNpBind, contents, sealed}}, truncated ? Aligned(size) - size : 0));
    CHECK(done.opened.ok());
    if (truncated) {
        CHECK(done.result.code == PackageResult::kReadFailed && !done.files.contains(kBindFile));
        return;
    }
    CHECK(done.result.ok() && done.files.at(kBindFile) == contents);
    CHECK(size != kBindSize || FooterIsRight(done.files.at(kBindFile)));
}

template <size_t size> void Length() {
    const std::string contents = Noise(size, uint32_t(size) + 1);
    const Unsealed done = Unseal(Envelope({{kNpBind, contents}, {kNpTitle, contents, false}}));
    REQUIRE(done.result.ok());
    CHECK(done.files.at(kBindFile) == contents);
    CHECK(done.files.at(kTitleFile) == contents);
}

void EveryByte() {
    const std::string contents = Noise(3 * 4096 + 7, 26);
    const Unsealed done = Unseal(Envelope({{kNpBind, contents}}));
    REQUIRE(done.result.ok() && done.files.at(kBindFile).size() == contents.size());
    size_t different = 0;
    for (size_t i = 0; i < contents.size(); ++i) {
        different += done.files.at(kBindFile)[i] != contents[i];
    }
    CHECK(different == 0);
}
void ExactLength() {
    for (size_t size = 528; size <= kSealedBindSize; ++size) {
        const About about(std::to_string(size) + " bytes");
        const Unsealed done = Unseal(Envelope({{kNpBind, Noise(size, 27)}}));
        CHECK(done.result.ok() && done.files.at(kBindFile).size() == size);
    }
}
void Footer() {
    const std::string bind = NpBind(28);
    REQUIRE(FooterIsRight(bind) && !FooterIsRight(BindOf010(bind)));
    const Unsealed done = Unseal(Envelope({{kNpBind, bind}}));
    CHECK(done.result.ok() && FooterIsRight(done.files.at(kBindFile)));
}
void LastBlockThenOthers() {
    const std::string bind = NpBind(29);
    const Unsealed done = Unseal(Envelope({{kNpBind, bind}}) + Noise(100, 29));
    CHECK(done.result.ok() && done.files.at(kBindFile) == bind);
}
void EndsWithTheFile() {
    for (const bool sealed : {true, false}) {
        const std::string contents = NpBind(30), package = Envelope({{kNpBind, contents, sealed}});
        CHECK(package.size() % 16 == (sealed ? 0u : kBindSize % 16));
        const Unsealed done = Unseal(package);
        CHECK(done.result.ok() && done.files.at(kBindFile) == contents);
    }
}

void CutBy(std::initializer_list<size_t> cuts) {
    for (const size_t cut : cuts) {
        const About about("without its last " + std::to_string(cut) + " bytes");
        const Unsealed done = Unseal(Envelope({{kNpBind, NpBind(31)}}, cut));
        // The table's own size still fits when only padding is missing.
        CHECK(done.opened.ok() == (cut <= kSealedBindSize - kBindSize));
        CHECK(IsRefused(done.result, PackageFault::kInvalidRange) && !done.files.contains(kBindFile));
        CHECK(!done.opened.ok() || (done.result.file == kBindFile && done.result.fault.expected == kSealedBindSize));
    }
}
void CutByOne() { CutBy({1}); }
void CutBySeveral() { CutBy({2, 5, 11, 13, 100}); }

void Claims(uint32_t offset, uint32_t size) {
    std::string package = Envelope({{kNpBind, NpBind(33)}});
    PutBe(package, Field(1, kOffsetField), offset);
    PutBe(package, Field(1, kSizeField), size);
    const Unsealed done = Unseal(package);
    CHECK(IsRefused(done.opened, PackageFault::kInvalidRange) && done.files.empty());
}
void OffsetOutside() { Claims(0x01000000, kBindSize); }
void SizeOutside() { Claims(kTableEnd, 0x7FFFFFFF); }
void SumWraps() { Claims(0xFFFFFFF0, 0x20); }

// Rounded up in 32 bits this length is zero. The contents fit in the sparse file, the padding does not.
void LengthWraps() {
    constexpr uint32_t kOffset = 0x3000, kSize = 0xFFFFFFFF;
    const TempFolder folder;
    const fs::path file = folder.path() / "metadata.pkg";
    std::string package = Envelope({{kNpBind, "x"}});
    REQUIRE(package.size() <= kOffset);
    PutBe(package, Field(1, kOffsetField), kOffset);
    PutBe(package, Field(1, kSizeField), kSize);
    REQUIRE(MakeSparse(file, uint64_t(kOffset) + kSize, {{0, package}}));
    Package source;
    REQUIRE(source.Open(Long(file)).ok());
    const PackageResult result = source.Extract(folder.path() / "out", {});
    CHECK(IsRefused(result, PackageFault::kInvalidRange) && result.fault.expected == uint64_t(1) << 32);
    CHECK(!Exists(folder.path() / "out" / kBindFile));
}

void SideBySide() {
    const std::string bind = NpBind(37), title = Noise(21, 37);
    const std::string package = Envelope({{kNpBind, bind}, {kNpTitle, title}});
    const Unsealed done = Unseal(package);
    CHECK(done.result.ok() && done.files.at(kBindFile) == bind && done.files.at(kTitleFile) == title);
}
void GoodThenBad() {
    const Unsealed done = Unseal(Envelope({{kNpTitle, Noise(160, 38)}, {kNpBind, NpBind(38)}}, 3));
    CHECK(IsRefused(done.result, PackageFault::kInvalidRange) && done.result.file == kBindFile && !done.files.contains(kBindFile));
    const Port port;
    const Untouched before(port);
    const fs::path file = PutGame(port, "game", WithoutTrophies(BaseGame(Usa())), 3);
    CHECK(Expect(Install(port, kPackage, file, kBase), Status::kReadFailed));
    CHECK(!port.Installed(Usa()) && port.Clean() && port.UserFilesIntact());
}

void SourceChanges() {
    const std::string package = Envelope({{kNpBind, NpBind(39)}});
    const Unsealed cut = Unseal(package, [](const fs::path& file) { fs::resize_file(Long(file), fs::file_size(Long(file)) - 100); });
    CHECK(IsRefused(cut.result, PackageFault::kUnexpectedEnd) && cut.result.fault.source_changed && !cut.files.contains(kBindFile));
    CHECK(cut.result.fault.expected == kSealedBindSize && cut.result.fault.received == kSealedBindSize - 100);
    const Unsealed grown = Unseal(package, [](const fs::path& file) { std::ofstream(Long(file), std::ios::binary | std::ios::app) << "more"; });
    CHECK(IsRefused(grown.result, PackageFault::kSourceChanged));
}
void WriteFails() {
    for (const char* operation : {"create file", "write", "flush"}) {
        const About about(operation);
        const std::string package = Envelope({{kNpBind, NpBind(40)}});
        const Faults faults(FailOn(operation, "npbind.dat", std::errc::io_error));
        const PackageResult result = Unseal(package).result;
        CHECK(result.code == PackageResult::kWriteFailed && result.file == kBindFile && result.error.operation == operation);
    }
}

// Sealed by an AES written apart from the port and its libraries.
void SealedElsewhere() {
    const std::string contents = "made-up metadata, thirty-seven bytes.";
    const std::vector<uint8_t> stored = FromHex("c9ac08472d14b2c4c88738e7de72d92a49da57098e87ed62ced2e3cfa15edaf5f38e28af3b072d9eead9c6e7d3534eae");
    std::string package = WithEntries(EmptyEnvelope(), {{kNpBind, std::string(contents.size(), '?')}, {kSfo, GameSfo(Usa()), false}}, kKeysNotLoaded);
    package.replace(kTableEnd, stored.size(), std::string(stored.begin(), stored.end()));
    const Unsealed done = Unseal(package);
    CHECK(done.result.ok() && done.files.at(kBindFile) == contents);
}
void PaddingOfAnother() {
    const std::string sound = Envelope({{kNpBind, NpBind(102)}, {kNpTitle, Noise(4, 102), false}});
    const auto place = [&](uint32_t past_contents, uint32_t size) {
        std::string package = sound;
        PutBe(package, Field(2, kOffsetField), Be32At(package, Field(1, kOffsetField)) + uint32_t(kBindSize) + past_contents);
        PutBe(package, Field(2, kSizeField), size);
        return Unseal(package);
    };
    for (const uint32_t inside : {0u, 11u}) {
        const Unsealed done = place(inside, 4);
        CHECK(IsRefused(done.result, PackageFault::kInvalidRange) && !done.files.contains(kBindFile));
    }
    CHECK(place(12, 4).result.ok());
    CHECK(place(0, 0).result.ok());
}
void EveryName() {
    const std::pair<uint32_t, const char*> names[] = {
        {0x0400, "license.dat"}, {0x0401, "license.info"}, {0x0402, "nptitle.dat"}, {0x0403, "npbind.dat"}, {0x0404, "selfinfo.dat"},
        {0x0408, "origin-deltainfo.dat"}, {0x0409, "psreserved.dat"}, {0x1001, "playgo-chunk.dat"}, {0x1006, "pic1.png"},
        {0x1009, "app/playgo-chunk.sha"}, {0x100B, "shareparam.json"}, {0x1200, "icon0.png"}, {0x1260, "4704"}, {0x1280, "icon0.dds"},
        {0x1400, "trophy/trophy00.trp"}};
    std::vector<Meta> metas;
    Files expected{{kSfoFile, GameSfo(Usa())}};
    for (const auto& [id, name] : names) {
        metas.push_back({id, Noise(37, id)});
        expected[std::string("sce_sys/") + name] = metas.back().contents;
    }
    const Unsealed done = Unseal(Envelope(metas));
    CHECK(done.result.ok() && done.files == expected);
}
void Diagnostics() {
    const Port port;
    const InstallResult result = Install(port, kPackage, PutGame(port, "game", WithoutTrophies(BaseGame(Usa())), 3), kBase);
    REQUIRE(result.status == Status::kReadFailed);
    CHECK(result.stage == "Unpacking the game files..." && Line(result, "file") == kBindFile);
    CHECK(Has(Line(result, "position"), "expected 544 bytes") && Line(result, "problem") == PackageFaultName(PackageFault::kInvalidRange));
    CHECK(Line(result, "temporary files") == "removed" && Line(result, "installation before this one") == "none");
    CHECK(Says(result, "Copy the package again"));
    const auto report = ReportOfAttempt(result, "13_sentinels_aegis_rim_001.log");
    REQUIRE(report != nullptr);
    const EntryKey key = PackageKey();
    for (const std::string& hidden : {Utf8(port.temp().filename()), std::string(kNpId), Hex(key.data(), 8)}) {
        CHECK(!Has(report->text, hidden));
    }
}
// The key entries lie across the 4 GiB mark, so their fourth key starts past what 32 bits hold.
void KeysPast4GiB() {
    constexpr uint32_t kKeysAt = 0xFFFFFC00;
    const Files game = LabGame(Usa());
    const Crafted package(game, {.far_file = kArchive, .far_at = 4 * kGiB + 0x35000,
                                 .head = [](std::string& head) { PutBe(head, Field(0, kOffsetField), kKeysAt); }});
    const Port port;
    const fs::path file = package.In(port);
    {
        const std::string keys = PackageHead(game.at(kSfoFile), 0).substr(0x2000, 0x800);
        std::fstream out(Long(file), std::ios::binary | std::ios::in | std::ios::out);
        out.seekp(std::streamoff(kKeysAt));
        out.write(keys.data(), std::streamsize(keys.size()));
        REQUIRE(bool(out.flush()));
    }
    CHECK(Expect(Install(port, kPackage, file, kBase), Status::kInstalled) && Holds(port, Usa(), game));
}

// Only read: the extraction is cancelled after its first files.
void RealPackages() {
    const char* folder = std::getenv("TSR_TEST_PACKAGES");
    if (!folder || !*folder) {
        return Skip("the real packages: TSR_TEST_PACKAGES is not set");
    }
    size_t read = 0;
    for (const fs::directory_entry& entry : fs::directory_iterator(PathFromUtf8(folder))) {
        if (entry.path().extension() != ".pkg") {
            continue;
        }
        const About about(Utf8(entry.path().filename()));
        Package package;
        REQUIRE(package.Open(Long(entry.path())).ok() && package.LoadFiles().ok());
        const TempFolder out;
        const PackageResult result = package.Extract(out.path() / "out", [](uint64_t, uint64_t) { return false; });
        CHECK(result.code == PackageResult::kCancelled);
        CHECK(FooterIsRight(Read(out.path() / "out" / kBindFile)));
        CHECK(trophies::ReadNpCommId(out.path() / "out" / kBindFile).has_value());
        ++read;
    }
    CHECK(read > 0);
}

constexpr Scenario kScenarios[] = {
    {1, "pull request: 532 bytes with their footer", PullRequestCase<532, true, false>},
    {2, "pull request: 32 bytes, whole blocks", PullRequestCase<32, true, false>},
    {3, "pull request: 5 bytes", PullRequestCase<5, true, false>},
    {4, "pull request: 532 bytes without the padding", PullRequestCase<532, true, true>},
    {5, "pull request: 5 plain bytes", PullRequestCase<5, false, false>},
    {6, "an empty entry", Length<0>},
    {7, "1 byte", Length<1>},
    {8, "7 bytes", Length<7>},
    {9, "15 bytes", Length<15>},
    {10, "16 bytes", Length<16>},
    {11, "17 bytes", Length<17>},
    {12, "31 bytes", Length<31>},
    {13, "33 bytes", Length<33>},
    {14, "63 bytes", Length<63>},
    {15, "64 bytes", Length<64>},
    {16, "65 bytes", Length<65>},
    {17, "127 bytes", Length<127>},
    {18, "128 bytes", Length<128>},
    {19, "129 bytes", Length<129>},
    {20, "511 bytes", Length<511>},
    {21, "512 bytes", Length<512>},
    {22, "513 bytes", Length<513>},
    {23, "531 bytes", Length<531>},
    {24, "533 bytes", Length<533>},
    {25, "544 bytes", Length<544>},
    {26, "every byte of a longer entry", EveryByte},
    {27, "the exact length, never the stored one", ExactLength},
    {28, "the footer of npbind.dat", Footer},
    {29, "the last block with other data behind it", LastBlockThenOthers},
    {30, "an entry that ends with the file", EndsWithTheFile},
    {31, "an entry without its last byte", CutByOne},
    {32, "an entry without several bytes", CutBySeveral},
    {33, "an offset outside the package", OffsetOutside},
    {34, "a size past the end", SizeOutside},
    {35, "offset and size that wrap in 32 bits", SumWraps},
    {36, "a size whose padding wraps in 32 bits", LengthWraps},
    {37, "two entries side by side", SideBySide},
    {38, "a good entry before a damaged one", GoodThenBad},
    {39, "the package changed while it is read", SourceChanges},
    {40, "a file that cannot be written", WriteFails},
    {101, "an entry sealed by another implementation", SealedElsewhere},
    {102, "an entry in the padding of another", PaddingOfAnother},
    {103, "every kind of entry under its name", EveryName},
    {104, "what the log and a report say", Diagnostics},
    {105, "the package's keys past 4 GiB", KeysPast4GiB},
    {106, "the real packages that are here", RealPackages},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("pull request 9, metadata", argc, argv); }
