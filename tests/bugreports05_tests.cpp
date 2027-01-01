// Report 13S-3GVHS6: a MOVBE the port had moved out of the image stopped the game on a processor without MOVBE. The game's
// code runs with real #UD exceptions on this processor (bugreports05_lab.h); other processors are their CPUID words.
#include "bugreports05_checks.h"

#include "announced.h"

#include <chrono>

using namespace cpu;

namespace {

// The image as 0.1.0 left it: what it emulates is unknown to the red-zone protection.
struct Version010 {
    std::unique_ptr<Machine> machine;
    uintptr_t rip = 0;
};
const Version010* Before() {
    static const Version010 before = [] {
        Version010 made;
        if (const Adapted* adapted = Reported()) {
            made.machine = std::make_unique<Machine>(adapted->guest, adapted->segments, 0u);
            made.rip = made.machine->Now(kReportedOffset);
        }
        return made;
    }();
    return before.machine ? &before : nullptr;
}

// ---------------------------------------------------------------- 001-020: the report ---

void ReportedIdentity() {
    if (const Adapted* adapted = Reported()) {
        CHECK(adapted->guest.size == 0x19a9150 && adapted->guest.entry == 0x3bdbd0);
        const LzcntBuild* build = nullptr;
        const Guest guest = *OpenGuest(RealBootOf(kReported));
        CHECK(lzcnt_compat_check(guest.bytes.data(), guest.size, guest.entry, &build) == LZCNT_COMPAT_OK && std::string(build->build) == kReported);
    }
}
void ReportedOffset() {
    if (const Adapted* adapted = Reported()) {
        const std::vector<uint64_t> readers = Readers(adapted->guest.bytes, adapted->guest.size);
        CHECK(!readers.empty() && readers[0] + kReaderInstruction == kReportedOffset);
        const auto machine = Load(*adapted);
        const std::vector<Instruction> found = machine->Emulated(readers[0], kReportedOffset + 4);
        CHECK(found.size() == 1 && found[0].offset == kReportedOffset);
    }
}
void OriginalInstruction() {
    if (const Adapted* adapted = Reported()) {
        static constexpr uint8_t kMovbe32[] = {0x0f, 0x38, 0xf0, 0x0f}; // movbe ecx, [rdi]
        const uint8_t* const code = adapted->guest.bytes.data() + kReportedOffset;
        CHECK(!std::memcmp(code, kMovbe32, 4) && isa_emulated_set(code, kLongest) == ISA_EMULATE_MOVBE);
        uint64_t gpr[16] = {}, flags = 0x2d7;
        const uint32_t word = 0xc8c3c100; // "HCA" with the high bits the game masks
        gpr[1] = ~0ull;
        gpr[7] = reinterpret_cast<uint64_t>(&word);
        CHECK(isa_emulate(code, 0, gpr, &flags) == 4 && gpr[1] == 0x00c1c3c8 && flags == 0x2d7);
    }
}
void MovedInstruction() {
    if (const Version010* before = Before()) {
        CHECK(before->machine->Moved(kReportedOffset) == kStubs);
        CHECK(isa_emulated_set(BytesAt(before->rip), kLongest) == ISA_EMULATE_MOVBE);
        CHECK(!std::memcmp(BytesAt(before->rip), before->machine->original().data() + kReportedOffset, 4));
    }
}
void RealStub() {
    const Version010* before = Before();
    if (!before) {
        return;
    }
    if (!kStubs) {
        CHECK(before->rip == reinterpret_cast<uintptr_t>(before->machine->image()) + kReportedOffset);
        return;
    }
    static constexpr uint8_t kStub[] = {0x48, 0x8d, 0x64, 0x24, 0x80, 0x0f, 0x38, 0xf0, 0x0f, 0x81, 0xe1, 0x7f,
                                        0x7f, 0x7f, 0x7f, 0x48, 0x8d, 0xa4, 0x24, 0x80, 0,    0,    0,    0xe9};
    const uintptr_t stub = before->machine->StubOf(kReportedOffset);
    REQUIRE(stub);
    CHECK(!std::memcmp(BytesAt(stub), kStub, sizeof(kStub)));
    CHECK(ReadStub(stub).returns == reinterpret_cast<uintptr_t>(before->machine->image()) + kReportedOffset + 10);
    CHECK(before->machine->moved() == 8336);      // the report's own line
    CHECK((before->rip & 0xffff) == 0x4765);      // and its RIP, 0x7a0004765, in the first block
}
bool OldHandlerTakes(uintptr_t rip, uintptr_t image) { return rip - image < 0x20000000; }
void OutsideTheImage() {
    CHECK(!OldHandlerTakes(0x7a0004765, 0x800000000));
    if (const Version010* before = Before()) {
        CHECK((before->rip - reinterpret_cast<uintptr_t>(before->machine->image()) >= before->machine->size()) == kStubs);
    }
}
void NamesTheMove() {
    if (const Adapted* adapted = Reported()) {
        const auto machine = Load(*adapted);
        GuestPlace place;
        CHECK(isa_fault_place(machine->Now(kReportedOffset), &place) && place.offset == kReportedOffset);
        CHECK(place.kind == (kStubs ? GUEST_PLACE_MOVED : GUEST_PLACE_IMAGE) && place.into_stub == (kStubs ? 5 : 0) && place.lowered == kStubs);
    }
    CHECK(NamesMovedCode());
}
void ReportedProcessor() {
    CHECK(Decides(Cpu("Core i5-3470")));
    char text[96];
    CHECK(isa_missing_sets(Host(Cpu("Core i5-3470")), 1, text, sizeof(text)) == 3 && std::string(text) == "LZCNT, MOVBE, BMI1"); // the report's line
}
void AvxAlone() {
    const Processor& ivy = Cpu("Core i5-3470");
    char text[96];
    CHECK(!(ivy.leaf7 & kAvx2) && isa_avx_state(ivy.leaf1, ivy.xcr0) == ISA_AVX_READY);
    CHECK(isa_missing_sets(Host(ivy), 0, text, sizeof(text)) == 0);
}
void AbsentSets() {
    CHECK(isa_emulation_needed(Host(Cpu("Core i5-3470"))) == kBothSets && lzcnt_compat_needed(Host(Cpu("Core i5-3470"))));
    CHECK(RunsAlike("sequence", true, kBothSets));
}
void OldHandler() {
    CHECK(Child("old") == kIllegalInstruction);
}
void NewHandler() {
    CHECK(Child("recovered") == kFineExit);
    if (const Adapted* adapted = Reported()) {
        const auto machine = Load(*adapted);
        CHECK(ResumesAt(*machine, kReportedOffset));
    }
}
void ReaderResults() {
    if (const Adapted* adapted = Reported()) {
        const auto machine = Load(*adapted);
        const ReaderResult result = CompareReader(*machine, kReportedOffset - kReaderInstruction);
        CHECK(result.same);
        CHECK(result.understood); // 48000 Hz, answer 0
        std::printf("  %d instructions emulated, %d of them moved\n", int(result.emulated), int(result.moved));
        CHECK(result.emulated > 400 && (result.moved == result.emulated) == kStubs);
    }
    CHECK(RunsAlike("whole"));
}
void RipAfter() { CHECK(ResumesEveryPlace()); }
void StubReturns() { CHECK(StubsReturn()); }
void KeepsRsp() { CHECK(RunsAlike("pointer")); }
void KeepsRedZone() {
    CHECK(RunsAlike("whole"));
    const auto machine = LabMachine();
    const auto function = TheMadeUp().functions.at("whole");
    machine->Trap(function.first, function.second, kBothSets);
    const Words out = Call(*machine, function.first, Input());
    for (uint64_t i = 0; i < 16; ++i) {
        CHECK(out[i] == 0x0101010101010101 + i + 1);
    }
}
void Twice() {
    CHECK(RunsAlike("pair") && RunsAlike("sequence"));
}
void SecondThread() {
    bool alike = false;
    std::thread([&alike] { alike = RunsAlike("whole") && RunsAlike("stack"); }).join();
    CHECK(alike);
}
void WithoutOverlay() {
#ifdef _WIN32
    for (const wchar_t* overlay : {L"atiadlxx.dll", L"vulkan-1.dll", L"GameOverlayRenderer64.dll", L"RTSSHooks64.dll", L"graphics-hook64.dll"}) {
        CHECK(!GetModuleHandleW(overlay));
    }
#endif
    CHECK(Child("old") == kIllegalInstruction && Child("recovered") == kFineExit);
}

// -------------------------------------------------------------------- 021-045: addresses ---

void FirstAddress() {
    const auto machine = LabMachine();
    GuestPlace place;
    CHECK(isa_fault_place(reinterpret_cast<uintptr_t>(machine->image()) + kCode, &place) && place.kind == GUEST_PLACE_IMAGE && place.offset == kCode);
    CHECK(KnowsSegmentLimits());
}
// A MOVBE whose last byte is the segment's last.
void LastInstruction() {
    MadeUp lab = MakeMadeUp();
    const uint64_t end = lab.segments[0] + lab.segments[1];
    std::memcpy(lab.guest.bytes.data() + end - 4, Form("movbe32_load").begin, 4);
    Machine machine(lab.guest, lab.segments, kBothSets);
    CHECK(ResumesAt(machine, end - 4));
}
void OutsideAddress() { CHECK(KnowsSegmentLimits() && LeavesForeignCode()); }
std::vector<uint64_t> StubSites(const Machine& machine) {
    std::vector<uint64_t> sites;
    for (uint64_t site = kCode; site < kCode + machine.segments()[1]; ++site) {
        uint64_t named = 0;
        if (const uintptr_t stub = machine.StubOf(site); stub && runtime_redzone_site(stub, &named) && named == site) {
            sites.push_back(site);
        }
    }
    return sites;
}
bool HoldsSite(const Machine& machine, uint64_t site) {
    const uintptr_t stub = machine.StubOf(site);
    RedzonePlace first, last;
    uintptr_t end = stub;
    while (runtime_redzone_locate(end, &last) && last.site == site) {
        ++end;
    }
    return runtime_redzone_locate(stub, &first) && first.site == site && !first.into_stub && runtime_redzone_locate(end - 1, &last) && last.site == site;
}
void InPlace() { // Linux: nothing is moved, the kernel keeps clear of the red zone
    const auto machine = LabMachine();
    CHECK(!machine->moved() && std::equal(machine->original().begin(), machine->original().end(), machine->image()));
    CHECK(ResumesEveryPlace());
}
void FirstStub() {
    if (!kStubs) return InPlace();
    const auto machine = LabMachine();
    const std::vector<uint64_t> sites = StubSites(*machine);
    REQUIRE(sites.size() > 20);
    CHECK(HoldsSite(*machine, sites.front()));
    CHECK(!runtime_redzone_site(machine->StubOf(sites.front()) - 1, nullptr));
}
void LastStub() {
    if (!kStubs) return InPlace();
    const auto machine = LabMachine();
    const std::vector<uint64_t> sites = StubSites(*machine);
    REQUIRE(!sites.empty());
    CHECK(std::ranges::all_of(sites, [&](uint64_t site) { return HoldsSite(*machine, site); }));
}
void ManyBlocks() {
    if (!kStubs) return InPlace();
    const MadeUp lab = MakeMadeUp(50);
    Machine machine(lab.guest, lab.segments, kBothSets);
    std::set<uintptr_t> blocks;
    for (int copy = 1; copy < 50; copy += 7) {
        const auto [begin, end] = lab.functions.at("sequence" + std::to_string(copy));
        for (const Instruction& one : machine.Emulated(begin, end)) {
            blocks.insert(machine.Now(one.offset) >> 16);
            CHECK(ResumesAt(machine, one.offset));
        }
        CHECK(Compare(machine, {begin, end}, Inputs()).same);
    }
    CHECK(blocks.size() > 1);
}
void BetweenStubs() { CHECK(LeavesStubGaps()); }
void Padding() {
    if (!kStubs) { // the filler between two functions of the image is code of nobody's either
        const auto machine = LabMachine();
        const auto [begin, end] = TheMadeUp().functions.at("whole");
        CHECK(machine->original()[end] == 0xcc && begin < end);
        CHECK(Refuses(reinterpret_cast<uintptr_t>(machine->image()) + end, BytesAt(reinterpret_cast<uintptr_t>(machine->image()) + end), ISA_FAULT_UNKNOWN));
        return;
    }
    const auto machine = LabMachine();
    size_t seen = 0;
    for (const uint64_t site : StubSites(*machine)) {
        uintptr_t end = machine->StubOf(site);
        for (RedzonePlace place; runtime_redzone_locate(end, &place) && place.site == site;) {
            ++end;
        }
        for (; end % 16; ++end, ++seen) {
            CHECK(*BytesAt(end) == 0xcc && Refuses(end, Form("movbe32_load").begin, ISA_FAULT_FOREIGN));
        }
    }
    CHECK(seen > 50);
}
void NoStub() {
    const auto machine = LabMachine(0);
    machine->Untrap();
    CHECK(machine->Now(EmulatedIn(*machine, "framed").at(0).offset) - reinterpret_cast<uintptr_t>(machine->image()) < machine->size());
    CHECK(!runtime_redzone_site(0x7a0004765, nullptr) || kStubs);
    CHECK(Refuses(0x10, Form("movbe32_load").begin, ISA_FAULT_FOREIGN));
}
void CutStub() { CHECK(LeavesStubGaps() && RefusesTruncated()); }
void NotExecutable() {
    const auto machine = LabMachine();
    CHECK(Refuses(reinterpret_cast<uintptr_t>(machine->image()) + kFrames, Form("movbe32_load").begin, ISA_FAULT_FOREIGN));
    CHECK(Refuses(reinterpret_cast<uintptr_t>(machine->image()), Form("movbe32_load").begin, ISA_FAULT_FOREIGN));
}
void NullAddress() {
    const auto machine = LabMachine();
    CHECK(Refuses(0, Form("movbe32_load").begin, ISA_FAULT_FOREIGN));
}
void ForeignAddress() { CHECK(LeavesForeignCode()); }
void ForeignModule() {
    CHECK(LeavesForeignCode());
    CHECK(Child("foreign") == kIllegalInstruction); // ud2 in a program's own code still ends it
}
void DriverCode() { CHECK(LeavesGeneratedCode()); }
void RecoveryBesideCrashReport() {
    CHECK(Child("watched") == kFineExit);
#ifndef _WIN32
    CHECK(Child("displaced") == kIllegalInstruction); // the report over the recovery
    struct sigaction now {};
    CHECK(!sigaction(SIGILL, nullptr, &now) && now.sa_sigaction == OnFault);
#endif
}
void UnknownInstruction() { CHECK(RefusesUnknown() && Child("unknown") == kIllegalInstruction); }
void TruncatedInstruction() { CHECK(RefusesTruncated()); }
// The code ends with a page and the next one cannot be read; and an instruction in two pages.
void AtPageLimit() {
    MadeUp lab = MakeMadeUp();
    lab.segments[1] = 0x20000 - kCode;
    std::memcpy(lab.guest.bytes.data() + 0x20000 - 4, Form("movbe32_load").begin, 4);
    std::memcpy(lab.guest.bytes.data() + 0x10000 - 2, Form("movbe32_load").begin, 4);
    Machine machine(lab.guest, lab.segments, kBothSets);
    uint8_t* const next = machine.image() + 0x20000;
    REQUIRE(Protect(next, kPage, Access::kNone));
    Stopped thread(reinterpret_cast<uintptr_t>(next) - 4);
    const uint32_t word = 0x11223344;
    thread.Set(3, reinterpret_cast<uint64_t>(&word));
    IsaFault fault;
    CHECK(isa_fault_resume(&thread.context, next - 4, &fault) && thread.Get(0) == 0x44332211 && thread.Rip() == reinterpret_cast<uintptr_t>(next));
    CHECK(Refuses(reinterpret_cast<uintptr_t>(next) - 3, next - 3, ISA_FAULT_UNKNOWN));
    CHECK(ResumesAt(machine, 0x10000 - 2));
    Protect(next, kPage, Access::kAll);
}
void RipRelative() { CHECK(RunsAlike("relative") && FormAlike("movbe_relative")); }
void RipWhenRefused() { CHECK(RefusesUnknown() && RefusesTruncated() && LeavesForeignCode()); }
void OriginalAddress() {
    const auto machine = LabMachine();
    for (const Instruction& one : EmulatedIn(*machine, "sequence")) {
        GuestPlace place;
        CHECK(isa_fault_place(machine->Now(one.offset), &place) && place.offset == one.offset);
    }
}
void OwnGuest() { CHECK(ResumesEveryPlace() && NamesMovedCode()); }
void TakesNothingElse() {
    CHECK(LeavesForeignCode() && LeavesStubGaps());
    CHECK(Child("pointer") == kBadAddress);
}
void NoLoop() {
    const auto machine = LabMachine();
    const auto function = TheMadeUp().functions.at("loop");
    machine->Trap(function.first, function.second, kBothSets);
    const uint64_t before = resumed;
    Call(*machine, function.first, Input());
    CHECK(resumed - before == 16); // once each time round
    CHECK(Child("unknown") == kIllegalInstruction);
}

// -------------------------------------------------------------------- 046-075: semantics ---

void Movbe16() { CHECK(FormAlike("movbe16_load") && FormAlike("movbe16_store")); }
void Movbe32() { CHECK(FormAlike("movbe32_load") && FormAlike("movbe32_store")); }
void Movbe64() { CHECK(FormAlike("movbe64_load") && FormAlike("movbe64_store")); }
void MovbeLoads() { CHECK(FormAlike("movbe16_load") && FormAlike("movbe32_load") && FormAlike("movbe64_load") && RunsAlike("pair")); }
void MovbeStores() { CHECK(FormAlike("movbe16_store") && FormAlike("movbe32_store") && FormAlike("movbe64_store") && RunsAlike("store")); }
void UpperRegisters() { CHECK(FormAlike("movbe_upper") && FormAlike("movbe_upper_store") && FormAlike("blsi64") && RunsAlike("upper")); }
void Sib() { CHECK(FormAlike("movbe_sib") && FormAlike("movbe_sib_upper") && FormAlike("andn_memory")); }
void NegativeDisplacement() { CHECK(FormAlike("movbe_negative") && FormAlike("movbe_negative_far") && FormAlike("bextr_memory")); }
void Relative() { CHECK(FormAlike("movbe_relative") && RunsAlike("relative")); }
void Andn32() { CHECK(FormAlike("andn32")); }
void Andn64() { CHECK(FormAlike("andn64") && FormAlike("andn_memory")); }
void Bextr32() { CHECK(FormAlike("bextr32")); }
void Bextr64() { CHECK(FormAlike("bextr64") && FormAlike("bextr_memory")); }
void Blsi32() { CHECK(FormAlike("blsi32")); }
void Blsi64() { CHECK(FormAlike("blsi64")); }
void Blsmsk32() { CHECK(FormAlike("blsmsk32")); }
void Blsmsk64() { CHECK(FormAlike("blsmsk64")); }
void Blsr32() { CHECK(FormAlike("blsr32")); }
void Blsr64() { CHECK(FormAlike("blsr64")); }
GuestRegisters05 RunOn(const char* form, uint64_t value) {
    GuestRegisters05 state{};
    state.gpr[0] = 0x77;
    state.gpr[6] = value;
    state.flags = 0x202;
    g05_run(&state, Form(form).begin);
    return state;
}
// A processor without BMI1 runs TZCNT as BSF: the port leaves it alone because the game asks no result for zero. Its own
// functions test for zero before, which the images show: each site follows a test, or has a nonzero operand by construction.
void TzcntZero() {
    CHECK(RunOn("tzcnt64", 0).gpr[0] == 64 && RunOn("bsf64", 0).gpr[0] == 0x77);
    const uint8_t* const tzcnt = Form("tzcnt64").begin;
    CHECK(!isa_emulated_set(tzcnt, LengthOf(Form("tzcnt64")))); // it does not trap, so nothing emulates it
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build);
        const std::optional<Guest> guest = OpenGuest(RealBootOf(key));
        if (!guest) {
            Skip(key + ": " + kNoImages);
            continue;
        }
        // ffs and ffsl of the C library: test, je over it.
        static constexpr uint8_t kFfsl[] = {0x48, 0x85, 0xf6, 0x74, 0x09, 0xf3, 0x48, 0x0f, 0xbc, 0xc6};
        CHECK(std::search(guest->bytes.begin(), guest->bytes.end(), std::begin(kFfsl), std::end(kFfsl)) != guest->bytes.end());
        size_t sites = 0;
        const Segments segments = SegmentsOf(RealBootOf(key));
        for (size_t s = 0; s < segments.size(); s += 3) {
            for (uint64_t at = segments[s]; (segments[s + 2] & 1) && at + 5 < segments[s] + segments[s + 1]; ++at) {
                const uint8_t* const code = guest->bytes.data() + at;
                sites += code[0] == 0xf3 && ((code[1] == 0x0f && code[2] == 0xbc) || ((code[1] & 0xf0) == 0x40 && code[2] == 0x0f && code[3] == 0xbc));
            }
        }
        CHECK(sites == 11);
    }
}
void TzcntNonzero() {
    for (const uint64_t value : kValues) {
        CHECK(!value || RunOn("tzcnt64", value).gpr[0] == RunOn("bsf64", value).gpr[0]);
    }
}
void LzcntZero() { CHECK(LzcntAlike("lzcnt64", true) && LzcntAlike("lzcnt32", true)); }
void LzcntNonzero() { CHECK(LzcntAlike("lzcnt64", false) && LzcntAlike("lzcnt32", false)); }
void CarryFlag() { CHECK(EveryForm(kFlags, 0x001)); }
void ZeroFlag() { CHECK(EveryForm(kFlags, 0x040)); }
void SignFlag() { CHECK(EveryForm(kFlags, 0x080)); }
void OverflowFlag() { CHECK(EveryForm(kFlags, 0x800)); }
void OtherFlags() {
    CHECK(EveryForm(kFlags));
    CHECK(RunsAlike("flags")); // the flags of an addition across a MOVBE
}
void OtherRegisters() { CHECK(EveryForm(kRegisters | kMemory)); }
void Lengths() { CHECK(EveryForm(kLength)); }

// ------------------------------------------------------------------- 076-100: red zone ---

void Leaf() { CHECK(RunsAlike("whole") && RunsAlike("memory")); }
void Framed() { CHECK(RunsAlike("framed", false)); } // nothing below rsp to keep: it stays where it is
void WholeRedZone() { KeepsRedZone(); }
// The 128 bytes below the lowered rsp are lost, the ones of the function are not.
void Sentinels() {
    const auto machine = LabMachine();
    const uint64_t offset = EmulatedIn(*machine, "whole").at(0).offset;
    const uintptr_t rip = machine->Now(offset);
    Stopped thread(rip);
    const uint64_t word = 0x1122334455667788;
    thread.Set(7, reinterpret_cast<uint64_t>(&word));
    IsaFault fault;
    REQUIRE(isa_fault_resume(&thread.context, BytesAt(rip), &fault));
    const uint8_t* const rsp = thread.stack.data() + 512;
    CHECK(std::all_of(rsp, rsp + 512, [](uint8_t byte) { return byte == 0x5a; })); // the function's, 128 above
    CHECK(std::all_of(rsp - 512, rsp - 128, [](uint8_t byte) { return byte == 0x5a; }));
    CHECK(std::all_of(rsp - 128, rsp, [](uint8_t byte) { return byte == (kStubs ? 0xcc : 0x5a); })); // the test mode's frame
}
void WithoutMemory() { CHECK(RunsAlike("registers")); }
void WithMemory() { CHECK(RunsAlike("memory") && RunsAlike("stack") && RunsAlike("store")); }
void MovedTogether() {
    CHECK(RunsAlike("pair"));
    if (kStubs) {
        const auto machine = LabMachine();
        const std::vector<Instruction> found = EmulatedIn(*machine, "pair");
        RedzonePlace first, second;
        REQUIRE(found.size() == 3);
        CHECK(runtime_redzone_locate(machine->Now(found[0].offset), &first) && runtime_redzone_locate(machine->Now(found[1].offset), &second));
        CHECK(first.site == second.site && second.instruction == found[1].offset);
    }
}
void InSequence() { CHECK(RunsAlike("sequence")); }
void NearConditional() { CHECK(RunsAlike("conditional") && RunsAlike("loop")); }
void NearUnconditional() { CHECK(RunsAlike("unconditional")); }
void NearJumpTable() { CHECK(RunsAlike("table")); }
void ReturnsToImage() { CHECK(StubsReturn()); }
void RelocatesRelative() { CHECK(RunsAlike("relative")); }
void Alignment() {
    CHECK(RunsAlike("pointer"));
    const auto machine = LabMachine();
    const auto function = TheMadeUp().functions.at("pointer");
    machine->Trap(function.first, function.second, kBothSets);
    const Words out = Call(*machine, function.first, Input());
    CHECK(out[0] == 0 && out[1] == 8 && out[2] == 0);
}
void VectorState() { CHECK(RunsAlike("vectors")); }
void FlagState() { CHECK(RunsAlike("flags") && RunsAlike("conditional")); }
void Again() {
    const auto machine = LabMachine();
    const auto function = TheMadeUp().functions.at("sequence");
    const Words expected = Call(*machine, function.first, Input());
    machine->Trap(function.first, function.second, kBothSets);
    bool same = true;
    const uint64_t before = resumed;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i) {
        same &= Call(*machine, function.first, Input()) == expected;
    }
    const std::chrono::duration<double, std::micro> took = std::chrono::steady_clock::now() - start;
    CHECK(same && resumed - before == 6000);
    std::printf("  %.1f microseconds for each emulated instruction on this processor\n", took.count() / 6000);
}
void TwoThreads() { CHECK(InThreads(2)); }
void EightThreads() { CHECK(InThreads(8)); }
void StartAndEnd() {
    CHECK(ForgetsTheOtherImage());
    for (int i = 0; i < 20; ++i) {
        const auto machine = LabMachine();
        CHECK(machine->published() && (machine->moved() > 0) == kStubs);
    }
    GuestPlace place;
    CHECK(!isa_fault_place(0x800000000, &place));
}
void UnchangedWhileRunning() {
    const auto machine = LabMachine();
    const auto places = [&machine] {
        std::vector<uint64_t> seen;
        for (const char* name : {"whole", "sequence", "registers", "table"}) {
            for (const Instruction& one : EmulatedIn(*machine, name)) {
                GuestPlace place{};
                CHECK(isa_fault_place(machine->Now(one.offset), &place));
                seen.insert(seen.end(), {machine->Now(one.offset), place.offset, place.into_stub, place.available, uint64_t(place.kind)});
            }
        }
        return seen;
    };
    const std::vector<uint64_t> before = places();
    const auto function = TheMadeUp().functions.at("whole");
    machine->Trap(function.first, function.second, kBothSets);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 200; ++i) {
                Call(*machine, function.first, Input());
            }
        });
    }
    CHECK(places() == before);
    for (std::thread& thread : threads) {
        thread.join();
    }
    machine->Untrap();
    CHECK(places() == before);
}
// The emulated store hits a page the renderer has write protected: the fault inside the emulation is the renderer's.
void TrackedPage() {
    const auto machine = LabMachine();
    const auto function = TheMadeUp().functions.at("store");
    uint8_t* const page = NewPages(kPage);
    using Function = __attribute__((sysv_abi)) uint64_t (*)(const uint64_t*, uint64_t*);
    const uint64_t input = 0x1122334455667788;
    machine->Trap(function.first, function.second, kBothSets);
    tracked_page = page;
    REQUIRE(Protect(page, kPage, Access::kRead));
    const uint64_t before = unprotected;
    reinterpret_cast<Function>(machine->image() + function.first)(&input, reinterpret_cast<uint64_t*>(page));
    tracked_page = nullptr;
    CHECK(unprotected == before + 1);
    CHECK(reinterpret_cast<uint64_t*>(page)[0] == 0x8877665544332211 && reinterpret_cast<uint64_t*>(page)[1] == input);
    machine->Untrap();
    FreePages(page, kPage);
}
void GenuineFault() {
    CHECK(Child("pointer") == kBadAddress);
    CHECK(Child("unknown") == kIllegalInstruction);
}
void NoRoom() {
    const MadeUp& lab = TheMadeUp();
#ifdef _WIN32
    // Every free region the stubs could go to is taken: nothing moves and the emulation still works in place.
    Guest guest = lab.guest;
    uint8_t* const pages = NewPages(guest.bytes.size());
    std::memcpy(pages, guest.bytes.data(), guest.bytes.size());
    runtime_redzone_install(pages, guest.size, nullptr, 0, 0, nullptr, 0); // the stubs of an earlier image go
    std::vector<void*> taken;
    const uintptr_t base = reinterpret_cast<uintptr_t>(pages), low = base > 0x68000000 ? base - 0x68000000 : 0x10000;
    MEMORY_BASIC_INFORMATION info;
    for (uintptr_t at = low; at < base + 0x68000000 && VirtualQuery(reinterpret_cast<void*>(at), &info, sizeof(info)); at = uintptr_t(info.BaseAddress) + info.RegionSize) {
        const uintptr_t start = (std::max(at, uintptr_t(info.BaseAddress)) + 0xffff) & ~uintptr_t(0xffff), end = uintptr_t(info.BaseAddress) + info.RegionSize;
        if (info.State == MEM_FREE && start < end) {
            const size_t bytes = std::min<uintptr_t>(end, base + 0x70000000) - start;
            if (void* const region = VirtualAlloc(reinterpret_cast<void*>(start), bytes, MEM_RESERVE, PAGE_NOACCESS)) {
                taken.push_back(region);
            }
        }
    }
    const uint64_t moved = runtime_redzone_install(pages, guest.size, lab.segments.data(), 2, kBothSets, nullptr, 0);
    for (void* const region : taken) {
        VirtualFree(region, 0, MEM_RELEASE);
    }
    CHECK(!taken.empty() && !moved && std::equal(guest.bytes.begin(), guest.bytes.end(), pages));
    const GuestCode code{pages, guest.size, lab.segments.data(), 2, nullptr, 0};
    GuestPlace place;
    CHECK(isa_fault_publish(&code) && isa_fault_place(base + Begin("framed"), &place) && place.kind == GUEST_PLACE_IMAGE);
    FreePages(pages, guest.bytes.size());
#endif
    CHECK(RunsAlike("framed", false));
    CHECK(lab.segments.size() == 6);
}
// Too little room for a stub, and nowhere to keep where the code is: the image is as it was, and nothing is emulated.
void NoMemory() {
    NothingPublishedNothingEmulated();
    std::vector<uint8_t> bytes(kPage, 0xcc);
    LzcntShape shape{5, 0, 0, {}};
    std::memcpy(shape.bytes, Form("lzcnt64").begin, 5);
    std::memcpy(bytes.data() + 16, shape.bytes, 5);
    const std::vector<uint8_t> before = bytes;
    const uint32_t offset = 16;
    CHECK(lzcnt_compat_apply(bytes.data(), 2048, &offset, &shape, 1, bytes.data() + 2048, 4) == LZCNT_COMPAT_NO_ROOM && bytes == before);
}
void NothingElseChanged() {
    const auto machine = LabMachine();
    const std::vector<uint8_t> before(machine->image(), machine->image() + machine->original().size());
    for (const auto& [name, function] : TheMadeUp().functions) {
        if (name != "undefined" && name != "plain") {
            CHECK(Compare(*machine, function, Inputs()).same);
        }
    }
    CHECK(std::equal(before.begin(), before.end(), machine->image()));
}

// ----------------------------------------------------------------- 101-120: processors ---

template <int index> void OneProcessor() {
    const Processor& processor = kProcessors[index];
    const About about(processor.name);
    CHECK(Decides(processor));
    if (processor.runs && processor.emulated) {
        for (const char* name : {"whole", "sequence", "stack"}) {
            const auto machine = LabMachine(processor.emulated);
            const auto function = TheMadeUp().functions.at(name);
            const Comparison result = Compare(*machine, function, Inputs(), processor.emulated);
            CHECK(result.same && (result.emulated > 0 || !machine->Emulated(function.first, function.second, processor.emulated).size()));
        }
    } else if (processor.runs) {
        const auto machine = LabMachine(0); // nothing is refused and nothing is emulated
        const uint64_t before = resumed;
        CHECK(Compare(*machine, TheMadeUp().functions.at("whole"), Inputs(), 0).same && resumed == before);
    } else {
        char missing[96];
        CHECK(isa_missing_sets(Host(processor), 0, missing, sizeof(missing)) >= 1 && std::string(missing).find("AVX") != std::string::npos);
        CHECK(std::string(missing).find("AVX2") == std::string::npos);
    }
}

constexpr Scenario kScenarios[] = {
    {1, "the reported build: CUSA19610 1.02", ReportedIdentity},
    {2, "guest offset 0x43e61f", ReportedOffset},
    {3, "the original instruction: movbe ecx, [rdi]", OriginalInstruction},
    {4, "the same instruction where 0.1.0 moved it", MovedInstruction},
    {5, "the stub 0.1.0 made, with the report's counts and address", RealStub},
    {6, "RIP outside the image", OutsideTheImage},
    {7, "a moved access is named", NamesTheMove},
    {8, "Core i5-3470", ReportedProcessor},
    {9, "AVX without AVX2 is enough", AvxAlone},
    {10, "LZCNT, MOVBE and BMI1 are missing", AbsentSets},
    {11, "the handler of 0.1.0 refuses: the process ends with an illegal instruction", OldHandler},
    {12, "the handler now", NewHandler},
    {13, "the game's header reader gives the same results", ReaderResults},
    {14, "RIP afterwards", RipAfter},
    {15, "the way back from the stub", StubReturns},
    {16, "RSP is kept", KeepsRsp},
    {17, "the red zone is kept", KeepsRedZone},
    {18, "a second one right after", Twice},
    {19, "on another thread", SecondThread},
    {20, "no overlay or driver is involved", WithoutOverlay},
    {21, "the image's first address", FirstAddress},
    {22, "the last instruction", LastInstruction},
    {23, "outside the image", OutsideAddress},
    {24, "the first stub", FirstStub},
    {25, "the last stub, and every other", LastStub},
    {26, "several blocks of stubs", ManyBlocks},
    {27, "between stubs", BetweenStubs},
    {28, "alignment padding", Padding},
    {29, "no stub there", NoStub},
    {30, "an incomplete stub", CutStub},
    {31, "nothing published", NothingPublishedNothingEmulated},
    {32, "memory that is not code", NotExecutable},
    {33, "address zero", NullAddress},
    {34, "an address of the program", ForeignAddress},
    {35, "code of another module", ForeignModule},
    {36, "code a driver generates", DriverCode},
    {37, "an unknown instruction", UnknownInstruction},
    {38, "a truncated instruction", TruncatedInstruction},
    {39, "at the limit of a page", AtPageLimit},
    {40, "RIP relative", RipRelative},
    {41, "RIP stays when it is refused", RipWhenRefused},
    {42, "the original address is kept", OriginalAddress},
    {43, "each place belongs to its guest offset", OwnGuest},
    {44, "nothing else is taken", TakesNothingElse},
    {45, "no endless loop", NoLoop},
    {46, "MOVBE 16", Movbe16},
    {47, "MOVBE 32", Movbe32},
    {48, "MOVBE 64", Movbe64},
    {49, "MOVBE loads", MovbeLoads},
    {50, "MOVBE stores", MovbeStores},
    {51, "r8 to r15", UpperRegisters},
    {52, "SIB", Sib},
    {53, "negative displacement", NegativeDisplacement},
    {54, "RIP relative operand", Relative},
    {55, "ANDN 32", Andn32},
    {56, "ANDN 64", Andn64},
    {57, "BEXTR 32", Bextr32},
    {58, "BEXTR 64", Bextr64},
    {59, "BLSI 32", Blsi32},
    {60, "BLSI 64", Blsi64},
    {61, "BLSMSK 32", Blsmsk32},
    {62, "BLSMSK 64", Blsmsk64},
    {63, "BLSR 32", Blsr32},
    {64, "BLSR 64", Blsr64},
    {65, "TZCNT of zero, in the nine builds", TzcntZero},
    {66, "TZCNT of other values", TzcntNonzero},
    {67, "LZCNT of zero", LzcntZero},
    {68, "LZCNT of other values", LzcntNonzero},
    {69, "carry", CarryFlag},
    {70, "zero", ZeroFlag},
    {71, "sign", SignFlag},
    {72, "overflow", OverflowFlag},
    {73, "the other flags", OtherFlags},
    {74, "the other registers and memory", OtherRegisters},
    {75, "lengths", Lengths},
    {76, "a leaf function", Leaf},
    {77, "a function with a frame", Framed},
    {78, "all 128 bytes in use", WholeRedZone},
    {79, "sentinels below RSP", Sentinels},
    {80, "without memory access", WithoutMemory},
    {81, "with memory access", WithMemory},
    {82, "two moved together", MovedTogether},
    {83, "one after the other", InSequence},
    {84, "next to a conditional jump", NearConditional},
    {85, "next to an unconditional jump and a jump table", [] { NearUnconditional(); NearJumpTable(); }},
    {86, "back to the image", ReturnsToImage},
    {87, "RIP relative, moved", RelocatesRelative},
    {88, "stack alignment", Alignment},
    {89, "XMM registers", VectorState},
    {90, "flags", FlagState},
    {91, "a thousand times", Again},
    {92, "two threads", TwoThreads},
    {93, "eight threads", EightThreads},
    {94, "start and end", StartAndEnd},
    {95, "the tables do not change while code runs", UnchangedWhileRunning},
    {96, "a page the renderer protects", TrackedPage},
    {97, "a real fault stays one", GenuineFault},
    {98, "no memory for a preparation", NoMemory},
    {99, "no room for a stub", NoRoom},
    {100, "no other byte changes", NothingElseChanged},
    {101, "Sandy Bridge", OneProcessor<0>},
    {102, "Ivy Bridge", OneProcessor<1>},
    {103, "Core i5-3470", OneProcessor<2>},
    {104, "Core i7-3770", OneProcessor<3>},
    {105, "Haswell", OneProcessor<4>},
    {106, "Skylake", OneProcessor<5>},
    {107, "current Intel", OneProcessor<6>},
    {108, "Bulldozer", OneProcessor<7>},
    {109, "Piledriver", OneProcessor<8>},
    {110, "Ryzen", OneProcessor<9>},
    {111, "Zen 2", OneProcessor<10>},
    {112, "Steam Deck", OneProcessor<11>},
    {113, "AVX without AVX2", OneProcessor<12>},
    {114, "AVX without OSXSAVE", OneProcessor<13>},
    {115, "AVX state not in XCR0", OneProcessor<14>},
    {116, "without BMI1", OneProcessor<15>},
    {117, "without MOVBE", OneProcessor<16>},
    {118, "without LZCNT", OneProcessor<17>},
    {119, "every extension", OneProcessor<18>},
    {120, "below the game's needs", OneProcessor<19>},
    {176, "the crash report of the tests leaves the recovery in place", RecoveryBesideCrashReport},
};

} // namespace

int main(int argc, char** argv) {
    Start(argc, argv);
    return RunAnnounced<kScenarios>("bugreports05 tests", argc, argv);
}
