// Every rule of the emulation, its moved instructions and the processor checks against the defect it is there for: it
// holds, it fails with the defect and it holds again without it. The defects are in bugreports05_defects/.
#include "bugreports05_checks.h"

#include "announced.h"

#include "bugreports05_defects/defects.h"

using namespace cpu;

Defect05 active_defect = kNoDefect;

namespace {

template <typename Rule> void Detects(Defect05 defect, Rule&& rule) {
    CHECK(rule());
    active_defect = defect;
    bool held = true;
    try {
        held = rule();
    } catch (...) {
        active_defect = kNoDefect;
        throw;
    }
    active_defect = kNoDefect;
    CHECK(!held);
    CHECK(rule());
}
// The registers and flags the port leaves a thread with, without running any code after it.
bool FirstOfWhole() {
    const auto machine = LabMachine();
    return ResumesAt(*machine, EmulatedIn(*machine, "whole").at(0).offset);
}
bool FirstBmi() {
    const auto machine = LabMachine();
    return ResumesAt(*machine, EmulatedIn(*machine, "registers").at(0).offset);
}
bool CpuDecides(const char* name) {
    return Decides(*std::ranges::find_if(kProcessors, [name](const Processor& processor) { return !std::strcmp(processor.name, name); }));
}
// Where there are no stubs, the port's own changes are what lies outside the image.
bool ResumesOutside() {
    if (kStubs) {
        return FirstOfWhole();
    }
    MadeUp lab = TheMadeUp();
    std::memcpy(lab.guest.stubs() + 32, Form("movbe32_load").begin, 4);
    Machine machine(lab.guest, lab.segments, kBothSets);
    const uint32_t word = 0x11223344;
    Stopped thread(reinterpret_cast<uintptr_t>(machine.image()) + machine.size() + 32);
    thread.Set(3, reinterpret_cast<uint64_t>(&word));
    IsaFault fault;
    return isa_fault_resume(&thread.context, BytesAt(uintptr_t(thread.Rip())), &fault) && fault.place.kind == GUEST_PLACE_PATCH && thread.Get(0) == 0x44332211;
}
// The numbers a function kept below rsp, after a real exception.
bool KeepsNumbers() { return RunsAlike("whole"); }

void OldCondition() { Detects(kOldCondition, ResumesOutside); }
void StubsIgnored() { Detects(kIgnoreStubs, ResumesOutside); }
void AnyRegion() { Detects(kAnyExecutable, LeavesGeneratedCode); }
void WrongAddress() { Detects(kWrongOffset, FirstOfWhole); }
void PaddingAccepted() {
    // On Linux the bytes after the port's own stubs are the padding.
    Detects(kAcceptPadding, kStubs ? LeavesStubGaps : [] {
        const auto machine = LabMachine();
        uint8_t* const other = NewPages(kPage);
        other[0] = 0xcc;
        const bool left = Refuses(reinterpret_cast<uintptr_t>(other), Form("movbe32_load").begin, ISA_FAULT_FOREIGN);
        FreePages(other, kPage);
        return left;
    });
}
void NotEmulated() { Detects(kSkipInstruction, FirstOfWhole); }
void WrongResults() { Detects(kWrongResult, FirstOfWhole); }
void WrongLengths() { Detects(kWrongLength, FirstOfWhole); }
void FlagsLost() { Detects(kLoseFlags, FirstBmi); }
void RegisterBroken() { Detects(kBreakRegister, FirstOfWhole); }
void RedZoneBroken() { Detects(kBreakRedZone, KeepsNumbers); }
void WrongReturn() {
    if (kStubs) {
        Detects(kWrongReturn, StubsReturn);
    } else {
        Detects(kWrongLength, StubsReturn); // in place, the way back is the instruction's length
    }
}
void RspMoved() { Detects(kMoveRsp, FirstOfWhole); }
void MovbeIgnored() { Detects(kIgnoreMovbe, [] { return CpuDecides("without MOVBE") && CpuDecides("Core i5-3470"); }); }
void Bmi1Ignored() { Detects(kIgnoreBmi1, [] { return CpuDecides("without BMI1") && CpuDecides("Core i5-3470"); }); }
void Avx2Needed() { Detects(kNeedAvx2, [] { return CpuDecides("Core i5-3470"); }); }
void OsxsaveIgnored() { Detects(kIgnoreOsxsave, [] { return CpuDecides("AVX without OSXSAVE"); }); }
void Xcr0Ignored() { Detects(kIgnoreXcr0, [] { return CpuDecides("AVX state not in XCR0"); }); }
void LzcntMisread() {
    // The prefix off, this processor computes what one without LZCNT does.
    Detects(kLzcntAsBsr, [] { return LzcntAlike("lzcnt64", false); });
    Detects(kLzcntAsBsr, [] { return LzcntAlike("lzcnt64", true); });
}
void UnknownAccepted() { Detects(kAcceptUnknown, RefusesUnknown); }
void TruncatedAccepted() { Detects(kAcceptTruncated, RefusesTruncated); }
void LimitIgnored() { Detects(kIgnoreSegmentEnd, KnowsSegmentLimits); }
void ThreadsMixed() { Detects(kMixThreads, [] { return InThreads(2); }); }
void NothingPublished() { Detects(kNotPublished, FirstOfWhole); }
void OldImageKept() {
    Detects(kKeepOldImage, [] {
        const MadeUp two = MakeMadeUp(2);
        const auto first = std::make_unique<Machine>(two.guest, two.segments, kBothSets);
        const auto second = LabMachine();
        GuestPlace place;
        const uintptr_t old = reinterpret_cast<uintptr_t>(first->image()) + kCode, now = reinterpret_cast<uintptr_t>(second->image()) + kCode;
        return !isa_fault_place(old, &place) && isa_fault_place(now, &place) && place.offset == kCode;
    });
}
void Unprotected() { Detects(kNoProtection, KeepsNumbers); }
void UnknownPatched() { Detects(kPatchUnknown, LeavesUnknownImage); }
void OverlapAccepted() { Detects(kAcceptOverlap, RefusesOverlap); }
void MoveLost() { Detects(kLoseMove, NamesMovedCode); }
void CrashWithoutRecovery() {
    CHECK(Child("recovered") == kFineExit);
    CHECK(Child("old") == kIllegalInstruction);
    CHECK(Child("recovered") == kFineExit);
}

constexpr Scenario kScenarios[] = {
    {146, "the condition of 0.1.0", OldCondition},
    {147, "stubs ignored", StubsIgnored},
    {148, "any executable memory accepted", AnyRegion},
    {149, "a stub given another address", WrongAddress},
    {150, "padding accepted", PaddingAccepted},
    {151, "RIP moved on without the instruction", NotEmulated},
    {152, "a wrong result", WrongResults},
    {153, "a wrong length", WrongLengths},
    {154, "flags lost", FlagsLost},
    {155, "a register broken", RegisterBroken},
    {156, "the red zone broken", RedZoneBroken},
    {157, "back to a wrong address", WrongReturn},
    {158, "RSP moved", RspMoved},
    {159, "no MOVBE, ignored", MovbeIgnored},
    {160, "no BMI1, ignored", Bmi1Ignored},
    {161, "AVX taken for AVX2", Avx2Needed},
    {162, "OSXSAVE ignored", OsxsaveIgnored},
    {163, "XCR0 ignored", Xcr0Ignored},
    {164, "LZCNT read as BSR", LzcntMisread},
    {165, "an unknown instruction accepted", UnknownAccepted},
    {166, "a truncated instruction emulated", TruncatedAccepted},
    {167, "the segment's end ignored", LimitIgnored},
    {168, "registers of two threads mixed", ThreadsMixed},
    {169, "the tables not published", NothingPublished},
    {170, "the tables of another image kept", OldImageKept},
    {171, "red-zone protection off", Unprotected},
    {172, "an unknown image changed", UnknownPatched},
    {173, "overlapping patches accepted", OverlapAccepted},
    {174, "a moved access not recognized", MoveLost},
    {175, "the report's crash without the recovery", CrashWithoutRecovery},
};

} // namespace

int main(int argc, char** argv) {
    Start(argc, argv);
    return RunAnnounced<kScenarios>("bugreports05 counterproofs", argc, argv);
}
