// Report 13S-3GVHS6 in every supported build and with every feature of the port: the real images where they are here.
#include "bugreports05_checks.h"

#include "announced.h"
#include "capture_readback.h"
#include "cheat_hooks.h"
#include "cheats.h"
#include "menu_buttons.h"
#include "wide_view.h"

using namespace cpu;

namespace {

// ----------------------------------------------------------- 121-145: builds and features ---

struct Expected {
    const char* key;
    size_t moved;
};
constexpr Expected kBuilds[] = {{"CUSA19610-1.00", 79}, {"CUSA19610-1.01", 79}, {"CUSA19610-1.02", 41}, {"CUSA19620-1.00", 79}, {"CUSA19620-1.01", 79},
                                {"CUSA10602-1.00", 73}, {"CUSA10602-1.03", 79}, {"CUSA10602-1.04", 41}, {"CUSA18093-1.00", 73}};
bool ReadsAlike(Machine& machine) {
    const std::vector<uint64_t> readers = Readers(machine.original(), machine.size());
    if (readers.empty()) {
        return false;
    }
    const ReaderResult result = CompareReader(machine, readers[0]);
    return result.same && result.understood && result.emulated > 400 && (result.moved == result.emulated) == kStubs;
}
template <int index> void OneBuild() {
    const Expected& expected = kBuilds[index];
    const std::string before = Sha256(RealBootOf(expected.key));
    if (const std::optional<Adapted> adapted = Adapt(expected.key)) {
        const auto machine = Load(*adapted);
        const Census census = MovedInstructions(*machine);
        if (kStubs && census.moved != expected.moved) {
            std::printf("  %s: %d emulated instructions moved\n", expected.key, int(census.moved));
        }
        CHECK(!census.wrong && census.moved == (kStubs ? expected.moved : 0));
        CHECK(ReadsAlike(*machine));
        if (kStubs && !std::strcmp(expected.key, kReported)) {
            // The report's 8336, what is emulated without touching memory, and two functions its rewritten LZCNT kept out.
            CHECK(machine->moved() == 8369);
        }
        CHECK(Sha256(ReadWhole(RealImages() / expected.key / "boot.bin")) == before);
        std::printf("coverage: Processors without MOVBE, BMI1 and LZCNT | %s\n", expected.key);
    }
}
// Regions that share their code are the same to all of this, whatever their files are called.
void SharedCode() {
    std::optional<Adapted> usa = Adapt("CUSA19610-1.00"), europe = Adapt("CUSA19620-1.00");
    if (usa && europe) {
        CHECK(usa->patches.size() == europe->patches.size() && usa->guest.entry == europe->guest.entry);
        const uint64_t first = Load(*usa)->moved(), second = Load(*europe)->moved();
        CHECK(first == second);
        CHECK(Readers(usa->guest.bytes, usa->guest.size) == Readers(europe->guest.bytes, europe->guest.size));
    }
}
// Another packaging changes data, never the code: neither the rewrite nor the emulation asks for the file's hash.
void OtherData() {
    std::optional<Guest> guest = OpenGuest(RealBootOf(kReported));
    if (!guest) {
        return Skip(kNoImages);
    }
    const Segments segments = SegmentsOf(RealBootOf(kReported));
    size_t data = 0;
    while (data < segments.size() && ((segments[data + 2] & 1) || segments[data + 1] < 0x1000 || !(segments[data + 2] & 2))) {
        data += 3;
    }
    REQUIRE(data < segments.size());
    guest->bytes[segments[data] + segments[data + 1] - 1] ^= 1;
    const LzcntBuild* build = nullptr;
    CHECK(lzcnt_compat_install(guest->image(), guest->size, guest->entry, guest->stubs(), kStubRoom, &build) == LZCNT_COMPAT_OK);
    Machine machine(*guest, segments, kBothSets);
    CHECK(ReadsAlike(machine));
}
void UnknownImage() {
    CHECK(LeavesUnknownImage());
    CHECK(RunsAlike("whole")); // it is one too: what traps is emulated wherever the image's code comes from
    if (std::optional<Guest> guest = OpenGuest(RealBootOf(kReported))) {
        const std::vector<uint8_t> before = guest->bytes;
        const LzcntBuild* build = nullptr;
        CHECK(lzcnt_compat_install(guest->image(), guest->size, guest->entry + 16, guest->stubs(), kStubRoom, &build) == LZCNT_COMPAT_UNKNOWN_IMAGE && guest->bytes == before);
    }
}

using Changed = std::vector<std::pair<uint64_t, uint64_t>>;
Changed Differences(const std::vector<uint8_t>& before, const Guest& after) {
    Changed changed;
    for (uint64_t at = 0; at < after.size; ++at) {
        if (!(at & 0xfff) && at + 0x1000 <= after.size && !std::memcmp(&before[at], &after.bytes[at], 0x1000)) {
            at += 0xfff;
        } else if (before[at] != after.bytes[at]) {
            if (!changed.empty() && changed.back().second == at) {
                ++changed.back().second;
            } else {
                changed.emplace_back(at, at + 1);
            }
        }
    }
    return changed;
}
enum Feature : unsigned { kSkipIntro = 1, kExitGame = 2, kThumbnails = 4, kCheats = 8, kButtons = 16, kResolution = 32, kUltrawide = 64, kAspect = 128 };
// The features on one image in the loader's order, none over what another has changed; then the game's reader, refused.
void WithFeatures(const std::string& key, unsigned features, bool run = true) {
    const About about(key);
    std::optional<Adapted> adapted = Adapt(key);
    if (!adapted) {
        return;
    }
    const GameBuild& build = *std::ranges::find_if(SupportedBuilds(), [&](const GameBuild& one) { return BuildKey(one) == key; });
    const std::string code = CodeBuildKey(build);
    Guest& guest = adapted->guest;
    std::vector<Changed> taken{Differences(OpenGuest(RealBootOf(key))->bytes, guest)};
    const auto step = [&](unsigned feature, size_t room, const std::function<bool(uint8_t*)>& install, bool changes = true) {
        if (!(features & feature)) {
            return;
        }
        const std::vector<uint8_t> before = guest.bytes;
        CHECK(install(guest.stubs() + adapted->used));
        adapted->used += room;
        const Changed changed = Differences(before, guest);
        CHECK(changed.empty() != changes);
        for (const Changed& other : taken) {
            CHECK(std::ranges::none_of(changed, [&](const auto& mine) { return std::ranges::any_of(other, [&](const auto& theirs) { return mine.first < theirs.second && theirs.first < mine.second; }); }));
        }
        taken.push_back(changed);
    };
    const auto wide = [&](int width, int height) {
        return [&, width, height](uint8_t* stubs) {
            char why[320] = "";
            TsrResolution size = tsr_resolutions[0];
            size.width = width;
            size.height = height;
            return wide_view_install(guest.image(), guest.size, guest.entry, code.c_str(), width, height, stubs, wide_view_stub_bytes(), why, sizeof(why)) &&
                   tsr_apply_resolution(guest.image(), guest.size, build.resolution_sites.data(), build.resolution_sites.size(), &size, why, sizeof(why));
        };
    };
    step(kUltrawide, wide_view_stub_bytes(), wide(3440, 1440));
    step(kAspect, wide_view_stub_bytes(), wide(1920, 1200));
    step(kResolution, 0, [&](uint8_t*) { return InstallResolution(guest, code.c_str()) == 1; });
    step(kSkipIntro, skip_intro_stub_bytes(), [&](uint8_t* at) { return skip_intro_install(guest.image(), guest.size, guest.entry, code.c_str(), at, skip_intro_stub_bytes()) == 1; });
    step(kExitGame, exit_game_stub_bytes(), [&](uint8_t* at) {
        const int installed = exit_game_install(guest.image(), guest.size, guest.entry, code.c_str(), at, exit_game_stub_bytes());
        exit_game_reset();
        return installed == 1;
    });
    step(kThumbnails, capture_readback_stub_bytes(), [&](uint8_t* at) { return capture_readback_install(guest.image(), guest.size, guest.entry, code.c_str(), at, capture_readback_stub_bytes()) == 1; });
    step(kCheats, cheat_sites_stub_bytes(), [&](uint8_t* at) {
        cheats_start(nullptr);
        return cheat_sites_install(guest.image(), guest.size, guest.entry, code.c_str(), at, cheat_sites_stub_bytes()) == CHEAT_COUNT;
    });
    step(kButtons, 0, [&](uint8_t*) { return menu_buttons_select(guest.image(), guest.size, code.c_str(), 1) == 1; }, false);
    CHECK(adapted->used <= kStubRoom);
    if (run) {
        const auto machine = Load(*adapted);
        const Census census = MovedInstructions(*machine);
        const Expected& expected = *std::ranges::find_if(kBuilds, [&](const Expected& one) { return key == one.key; });
        CHECK(!census.wrong && census.moved == (kStubs ? expected.moved : 0)); // a feature leaves none behind
        CHECK(ReadsAlike(*machine));
        // The hooks' own jumps are still what they were: the protection leaves a function a feature has changed.
        for (const Changed& changed : taken) {
            CHECK(std::ranges::all_of(changed, [&](const auto& range) { return std::equal(guest.bytes.begin() + std::ptrdiff_t(range.first), guest.bytes.begin() + std::ptrdiff_t(range.second), machine->image() + range.first); }));
        }
    }
}
template <unsigned features> void Feature05() {
    WithFeatures(kReported, features);
    WithFeatures("CUSA10602-1.00", features);
}
constexpr unsigned kEveryFeature = kSkipIntro | kExitGame | kThumbnails | kCheats | kButtons;
void Together() {
    WithFeatures(kReported, kEveryFeature | kUltrawide);
    WithFeatures("CUSA18093-1.00", kEveryFeature | kAspect);
    WithFeatures("CUSA19620-1.01", kEveryFeature | kResolution);
}
void NoOverlap() {
    CHECK(RefusesOverlap());
    for (const Expected& build : kBuilds) {
        WithFeatures(build.key, kEveryFeature | kUltrawide, false);
    }
}
// The protection changes the functions that need it and no other byte, and never the image file.
void KeepsTheImage() {
    const auto machine = LabMachine();
    std::vector<uint8_t> after(machine->image(), machine->image() + machine->original().size());
    for (const char* name : {"framed", "plain"}) {
        const auto [begin, end] = TheMadeUp().functions.at(name);
        CHECK(std::equal(after.begin() + std::ptrdiff_t(begin), after.begin() + std::ptrdiff_t(end), machine->original().begin() + std::ptrdiff_t(begin)));
    }
    CHECK(std::equal(after.begin() + kFrames, after.end(), machine->original().begin() + kFrames));
    CHECK(std::equal(after.begin(), after.begin() + kCode, machine->original().begin()));
    if (const Adapted* adapted = Reported()) {
        CHECK(Sha256(ReadWhole(RealImages() / kReported / "boot.bin")) == Sha256(RealBootOf(kReported)));
        CHECK(adapted->guest.size == OpenGuest(RealBootOf(kReported))->size);
    }
}
void RollsBack() {
    NothingPublishedNothingEmulated();
    if (std::optional<Guest> guest = OpenGuest(RealBootOf(kReported))) {
        const LzcntBuild* build = nullptr;
        REQUIRE(lzcnt_compat_check(guest->image(), guest->size, guest->entry, &build) == LZCNT_COMPAT_OK);
        guest->bytes[build->offsets[build->count - 1]] ^= 1; // the last site: the ones before it are right
        const std::vector<uint8_t> before = guest->bytes;
        CHECK(lzcnt_compat_install(guest->image(), guest->size, guest->entry, guest->stubs(), kStubRoom, nullptr) == LZCNT_COMPAT_BAD_SITE && guest->bytes == before);
    }
}
void CleanDiagnosis() {
    CHECK(NamesMovedCode());
    const auto machine = LabMachine();
    char text[320], sets[96];
    const uintptr_t image = reinterpret_cast<uintptr_t>(machine->image());
    static constexpr uint8_t kUd2[20] = {0x0f, 0x0b, 0xc3};
    IsaFault fault{};
    Stopped thread(image + kCode);
    CHECK(!isa_fault_resume(&thread.context, kUd2, &fault));
    isa_fault_describe(text, sizeof(text), &fault, kUd2, sizeof(kUd2));
    CHECK(std::string(text) == "in the image at guest offset 0x1000, no known extension: not an instruction the port emulates, bytes 0f 0b c3 00 00 00 00 00 00 00 00 00 00 00 00");
    Stopped other(reinterpret_cast<uintptr_t>(&std::puts));
    CHECK(!isa_fault_resume(&other.context, kUd2, &fault));
    isa_fault_describe(text, sizeof(text), &fault, kUd2, sizeof(kUd2));
    CHECK(std::string(text) == "outside the game's code, no known extension: not the game's code"); // and none of its bytes
    isa_fault_describe_counts(text, sizeof(text));
    CHECK(std::string(text) == "0 instructions emulated");
    const auto function = TheMadeUp().functions.at("whole");
    machine->Trap(function.first, function.second, kBothSets);
    Call(*machine, function.first, Input());
    Call(*machine, function.first, Input());
    machine->Untrap();
    const IsaFaultCounts counts = isa_fault_counts();
    CHECK(counts.movbe == 2 && counts.bmi1 == 2 && counts.moved == (kStubs ? 4u : 0u) && counts.first == EmulatedIn(*machine, "whole").at(0).offset);
    CHECK(isa_present_sets(Host(Cpu("Core i5-3470")), sets, sizeof(sets)) == 4 && std::string(sets) == "SSE4.1, SSE4.2, POPCNT, AVX");
}

constexpr Scenario kScenarios[] = {
    {121, "USA 1.00", OneBuild<0>},
    {122, "USA 1.01", OneBuild<1>},
    {123, "USA 1.02", OneBuild<2>},
    {124, "Europe 1.00", OneBuild<3>},
    {125, "Europe 1.01", OneBuild<4>},
    {126, "Japan 1.00", OneBuild<5>},
    {127, "Japan 1.03", OneBuild<6>},
    {128, "Japan 1.04", OneBuild<7>},
    {129, "Asia, VERSION 01.01", OneBuild<8>},
    {130, "regions with the same code", SharedCode},
    {131, "other packaging: other data, the same code", OtherData},
    {132, "an unknown image", UnknownImage},
    {133, "with Skip Intro", Feature05<kSkipIntro>},
    {134, "with Exit Game", Feature05<kExitGame>},
    {135, "with True Ultrawide", Feature05<kUltrawide>},
    {136, "with True Aspect Ratio", Feature05<kAspect>},
    {137, "with every cheat", Feature05<kCheats>},
    {138, "with thumbnails", Feature05<kThumbnails>},
    {139, "with Japanese Menu Buttons", Feature05<kButtons>},
    {140, "with the 4K internal resolution", Feature05<kResolution>},
    {141, "with all of them", Together},
    {142, "no overlap, in the nine builds", NoOverlap},
    {143, "the original image is kept", KeepsTheImage},
    {144, "a preparation that fails changes nothing", RollsBack},
    {145, "the diagnosis tells nothing private", CleanDiagnosis},
};

} // namespace

int main(int argc, char** argv) {
    Start(argc, argv);
    return RunAnnounced<kScenarios>("bugreports05 build tests", argc, argv);
}
