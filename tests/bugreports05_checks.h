// What bugreports05_tests.cpp and its counterproofs both ask of the port, each true when it is right.
#pragma once

#include "bugreports05_lab.h"

namespace cpu {

inline constexpr char kReported[] = "CUSA19610-1.02";
inline constexpr uint64_t kReportedOffset = 0x43e61f;

// ------------------------------------------------------------- one instruction at a time ---

inline const GuestFunction05& Form(const char* name) {
    for (size_t i = 0; i < g05_form_count; ++i) {
        if (!std::strcmp(g05_forms[i].name, name)) {
            return g05_forms[i];
        }
    }
    throw std::runtime_error(std::string("no form ") + name);
}
inline size_t LengthOf(const GuestFunction05& form) { return size_t(form.end - form.begin) - 1; } // the ret
inline constexpr uint64_t kArithmetic = 0x8d5, kValues[] = {0, 1, 0x80000000u, 0x8000000000000000ull, ~0ull, 0x12345678u, 0xfedcba9876543210ull, 0x100000000ull};

struct FormRun {
    GuestRegisters05 before{}, native{}, emulated{};
    std::vector<uint64_t> memory_native, memory_emulated;
    size_t length = 0;
};
// The instruction by this processor and by the port, from the same registers and memory.
inline FormRun RunForm(const GuestFunction05& form, uint64_t a, uint64_t b, uint64_t control, bool flags) {
    static std::vector<uint64_t> memory(256);
    FormRun run;
    const auto prepare = [&] {
        for (size_t i = 0; i < memory.size(); ++i) {
            memory[i] = a * (i + 3) ^ b << i % 7;
        }
        memory[128] = b;
    };
    for (int i = 0; i < 16; ++i) {
        run.before.gpr[i] = 0x1111111111111111ull * uint64_t(i);
    }
    run.before.gpr[3] = run.before.gpr[13] = reinterpret_cast<uint64_t>(&memory[128]);
    run.before.gpr[1] = 2;
    run.before.gpr[14] = 3;
    run.before.gpr[2] = control;
    run.before.gpr[6] = a;
    run.before.gpr[9] = b;
    run.before.flags = 0x202 | (flags ? kArithmetic : 0);
    prepare();
    run.native = run.before;
    g05_run(&run.native, form.begin);
    run.memory_native = memory;
    prepare();
    run.emulated = run.before;
    run.length = isa_emulate_within(form.begin, LengthOf(form), reinterpret_cast<uint64_t>(form.begin), run.emulated.gpr, &run.emulated.flags);
    run.memory_emulated = memory;
    return run;
}
// The flags the instruction defines; the others are undefined for BMI1.
inline uint64_t DefinedFlags(const std::string& name) { return name.starts_with("movbe") ? kArithmetic : name.starts_with("bextr") ? 0x841 : 0x8c1; }
enum Part : unsigned { kRegisters = 1, kMemory = 2, kFlags = 4, kLength = 8, kWhole = 15 };
inline bool FormAlike(const char* name, unsigned parts = kWhole, uint64_t flags = ~0ull) {
    const GuestFunction05& form = Form(name);
    for (const uint64_t a : kValues) {
        for (const uint64_t b : kValues) {
            for (const uint64_t control : {0x0800ull, 0x4000ull, 0x2008ull, 0x0140ull, 0xff1full, 0x0021ull, 0x203full}) {
                const FormRun run = RunForm(form, a, b, control, (a ^ control) & 1);
                bool same = true;
                if (parts & kRegisters) same &= std::equal(run.native.gpr, run.native.gpr + 16, run.emulated.gpr);
                if (parts & kMemory) same &= run.memory_native == run.memory_emulated;
                if (parts & kFlags) same &= !((run.native.flags ^ run.emulated.flags) & DefinedFlags(name) & flags) && !((run.before.flags ^ run.emulated.flags) & ~kArithmetic);
                if (parts & kLength) same &= run.length == LengthOf(form);
                if (!same) {
                    std::printf("  %s: a %llx, b %llx, control %llx: %llx here, %llx emulated\n", name, (unsigned long long)a, (unsigned long long)b,
                                (unsigned long long)control, (unsigned long long)run.native.gpr[0], (unsigned long long)run.emulated.gpr[0]);
                    return false;
                }
            }
        }
    }
    return true;
}
inline constexpr const char* kBmiForms[] = {"andn32", "andn64", "andn_memory", "bextr32", "bextr64", "bextr_memory", "blsi32", "blsi64", "blsmsk32", "blsmsk64", "blsr32", "blsr64"};
inline constexpr const char* kMovbeForms[] = {"movbe16_load", "movbe16_store", "movbe32_load", "movbe32_store", "movbe64_load", "movbe64_store", "movbe_upper",
                                              "movbe_upper_store", "movbe_sib", "movbe_sib_upper", "movbe_negative", "movbe_negative_far", "movbe_relative"};
inline bool EveryForm(unsigned parts, uint64_t flags = ~0ull) {
    const auto alike = [&](const char* name) { return FormAlike(name, parts, flags); };
    return std::ranges::all_of(kBmiForms, alike) && std::ranges::all_of(kMovbeForms, alike);
}

// ---------------------------------------------------------------- where an instruction is ---

inline std::unique_ptr<Machine> LabMachine(unsigned missing = kBothSets) { return std::make_unique<Machine>(TheMadeUp().guest, TheMadeUp().segments, missing); }
inline uint64_t Begin(const char* name) { return TheMadeUp().functions.at(name).first; }
inline std::vector<Instruction> EmulatedIn(const Machine& machine, const char* name) {
    const auto [begin, end] = TheMadeUp().functions.at(name);
    return machine.Emulated(begin, end);
}
inline const uint8_t* BytesAt(uintptr_t at) { return reinterpret_cast<const uint8_t*>(at); }

// The port resumes a thread at `rip`: the place it names, the address after the instruction and the registers it leaves alone.
inline bool ResumesAt(const Machine& machine, uint64_t offset) {
    const uintptr_t rip = machine.Now(offset);
    const uint8_t* const code = BytesAt(rip);
    alignas(16) static uint64_t memory[64];
    Stopped thread(rip);
    for (int i = 0; i < 16; ++i) {
        thread.Set(i, reinterpret_cast<uint64_t>(memory + 32));
    }
    thread.Set(1, 1); // the made-up functions' only index
    thread.Set(4, reinterpret_cast<uint64_t>(thread.stack.data() + 512));
    GuestRegisters05 expected{};
    for (int i = 0; i < 16; ++i) {
        expected.gpr[i] = thread.Get(i);
    }
    expected.flags = thread.Flags();
    GuestPlace place;
    if (!isa_fault_place(rip, &place) || place.offset != offset || (place.kind == GUEST_PLACE_MOVED) != machine.Moved(offset)) {
        return false;
    }
    std::array<uint64_t, 64> start;
    std::copy(std::begin(memory), std::end(memory), start.begin());
    const size_t length = isa_emulate_within(code, kLongest, rip, expected.gpr, &expected.flags);
    std::copy(start.begin(), start.end(), memory);
    IsaFault fault{};
    if (!length || !isa_fault_resume(&thread.context, code, &fault) || fault.result != ISA_FAULT_EMULATED || fault.place.offset != offset || fault.length != length) {
        return false;
    }
    bool same = thread.Rip() == rip + length && thread.Flags() == expected.flags;
    for (int i = 0; i < 16; ++i) {
        same &= thread.Get(i) == expected.gpr[i];
    }
    return same;
}
inline bool ResumesEveryPlace() {
    const auto machine = LabMachine();
    size_t moved = 0;
    for (const char* name : {"whole", "registers", "pair", "sequence", "framed", "table", "loop"}) {
        for (const Instruction& one : EmulatedIn(*machine, name)) {
            if (!ResumesAt(*machine, one.offset)) {
                std::printf("  %s at +%#x\n", name, unsigned(one.offset - Begin(name)));
                return false;
            }
            moved += machine->Moved(one.offset);
        }
    }
    return kStubs ? moved >= 15 : !moved;
}

// Private memory that runs, as a driver's generated code, with an instruction the port could emulate.
inline bool LeavesGeneratedCode() {
    const auto machine = LabMachine();
    const uint8_t* const movbe = Form("movbe32_load").begin;
    uint8_t* const other = NewPages(kPage);
    std::memcpy(other + 64, movbe, 8);
    const bool left = Refuses(reinterpret_cast<uintptr_t>(other) + 64, movbe, ISA_FAULT_FOREIGN);
    FreePages(other, kPage);
    return left;
}
// Code that is not the game's: this program, the system and memory of nobody.
inline bool LeavesForeignCode() {
    const auto machine = LabMachine();
    const uint8_t* const movbe = Form("movbe32_load").begin;
    return Refuses(reinterpret_cast<uintptr_t>(movbe), movbe, ISA_FAULT_FOREIGN) &&
           Refuses(reinterpret_cast<uintptr_t>(&std::puts), movbe, ISA_FAULT_FOREIGN) && Refuses(0, movbe, ISA_FAULT_FOREIGN) &&
           Refuses(~uintptr_t(0), movbe, ISA_FAULT_FOREIGN);
}
inline bool KnowsSegmentLimits() {
    const auto machine = LabMachine();
    const uintptr_t image = reinterpret_cast<uintptr_t>(machine->image());
    const uint64_t begin = machine->segments()[0], end = begin + machine->segments()[1];
    GuestPlace first, last, outside;
    return isa_fault_place(image + begin, &first) && first.offset == begin && first.available == end - begin && isa_fault_place(image + end - 1, &last) &&
           last.available == 1 && !isa_fault_place(image + begin - 1, &outside) && !isa_fault_place(image + end, &outside) &&
           !isa_fault_place(image + kFrames + 64, &outside) && !isa_fault_place(image + machine->size() + 0x100000, &outside);
}
// Between two stubs, in the stub's own code, inside a moved instruction and in unused stub space.
inline bool LeavesStubGaps() {
    const auto machine = LabMachine();
    const uint8_t* const movbe = Form("movbe32_load").begin;
    if (!kStubs) { // the port's own stubs end, and what follows them is nobody's
        const uintptr_t past = reinterpret_cast<uintptr_t>(machine->image()) + machine->original().size();
        return Refuses(past, movbe, ISA_FAULT_FOREIGN) && Refuses(past + 64, movbe, ISA_FAULT_FOREIGN);
    }
    const uint64_t site = EmulatedIn(*machine, "whole").at(0).offset;
    const uintptr_t stub = machine->StubOf(site), now = machine->Now(site);
    if (!stub || now == stub) {
        return false;
    }
    uintptr_t end = stub;
    for (RedzonePlace place; runtime_redzone_locate(end, &place);) {
        ++end;
        if (end % 16 == 0 && *BytesAt(end) == 0x48) {
            break; // the next stub
        }
    }
    bool padding = true;
    size_t seen = 0;
    for (uintptr_t at = end; at % 16; ++at, ++seen) {
        padding &= *BytesAt(at) == 0xcc && Refuses(at, movbe, ISA_FAULT_FOREIGN);
    }
    const uintptr_t unused = (stub | 0xffff) - 256;
    return padding && Refuses(stub, movbe, ISA_FAULT_NO_INSTRUCTION) && Refuses(now + 1, movbe, ISA_FAULT_NO_INSTRUCTION) && Refuses(unused, movbe, ISA_FAULT_FOREIGN) && seen < 16;
}
inline bool RefusesUnknown() {
    const auto machine = LabMachine();
    const uintptr_t at = reinterpret_cast<uintptr_t>(machine->image()) + Begin("plain");
    static constexpr uint8_t kUnknown[][kLongest] = {
        {0x0f, 0x0b},                               // ud2
        {0xf2, 0x0f, 0x38, 0xf0, 0xc1},             // crc32, the opcode of MOVBE
        {0x0f, 0x38, 0xf0, 0xc8},                   // MOVBE with a register operand
        {0x0f, 0x38, 0xff, 0x0f},                   // no instruction
        {0xc4, 0xe2, 0x75, 0xfe, 0xc2},             // vpaddd, AVX2
        {0xc4, 0xe2, 0x7c, 0xf2, 0xc1},             // ANDN with VEX.L
        {0xc4, 0xe2, 0x78, 0xf3, 0xc1},             // the group of BLSR, /0
        {0xc4, 0xe2, 0x7b, 0xf7, 0xc1},             // shrx, BMI2
        {0xc4, 0xe2, 0x71, 0x98, 0xc2},             // vfmadd132ps
        {0xf3, 0x48, 0x0f, 0xbd, 0xc6},             // lzcnt
        {0x48, 0x8b, 0x07},                         // mov
    };
    return std::ranges::all_of(kUnknown, [&](const auto& code) { return Refuses(at, code, ISA_FAULT_UNKNOWN); });
}
// Every way to cut an instruction short, at the end of the segment.
inline bool RefusesTruncated() {
    const auto machine = LabMachine();
    const uint64_t end = machine->segments()[0] + machine->segments()[1];
    for (const char* name : {"movbe32_load", "movbe_negative_far", "movbe_relative", "andn32", "bextr_memory"}) {
        const GuestFunction05& form = Form(name);
        for (size_t kept = 1; kept < LengthOf(form); ++kept) {
            if (!Refuses(reinterpret_cast<uintptr_t>(machine->image()) + end - kept, form.begin, ISA_FAULT_UNKNOWN)) {
                std::printf("  %s, %d bytes\n", name, int(kept));
                return false;
            }
        }
    }
    return true;
}

// ------------------------------------------------------------------------ the stubs ---

struct Decoded {
    bool lowers = false, raises = false;
    uintptr_t returns = 0;
};
// A stub as it is in memory: rsp down, the instructions, rsp up, the jump back.
inline Decoded ReadStub(uintptr_t stub) {
    static constexpr uint8_t kDown[] = {0x48, 0x8d, 0x64, 0x24, 0x80}, kUp[] = {0x48, 0x8d, 0xa4, 0x24, 0x80, 0, 0, 0};
    Decoded decoded;
    size_t length = 0;
    for (RedzonePlace place; runtime_redzone_locate(stub + length, &place) && place.into_stub == length;) {
        ++length;
    }
    decoded.lowers = !std::memcmp(BytesAt(stub), kDown, sizeof(kDown));
    if (length >= 18 && *BytesAt(stub + length - 5) == 0xe9) {
        int32_t distance;
        std::memcpy(&distance, BytesAt(stub + length - 4), 4);
        decoded.raises = !std::memcmp(BytesAt(stub + length - 13), kUp, sizeof(kUp));
        decoded.returns = stub + length + int64_t(distance);
    }
    return decoded;
}
// The stub of each site goes back to the instruction after the ones it holds.
inline bool StubsReturn() {
    const auto machine = LabMachine();
    if (!kStubs) { // in place: the instruction after it is the next one of the game's
        return ResumesAt(*machine, EmulatedIn(*machine, "whole").at(0).offset);
    }
    size_t seen = 0;
    for (const char* name : {"whole", "registers", "pair", "sequence", "upper", "loop"}) {
        const uint64_t site = EmulatedIn(*machine, name).at(0).offset;
        const uintptr_t stub = machine->StubOf(site);
        if (!stub) {
            continue;
        }
        uint64_t after = site + 5;
        while (machine->image()[after] == 0xcc) {
            ++after;
        }
        const Decoded decoded = ReadStub(stub);
        if (!decoded.lowers || !decoded.raises || decoded.returns != reinterpret_cast<uintptr_t>(machine->image()) + after) {
            std::printf("  %s\n", name);
            return false;
        }
        ++seen;
    }
    return seen >= 4;
}
// What the crash report says about an address in moved code.
inline bool NamesMovedCode() {
    const auto machine = LabMachine();
    const uint64_t offset = EmulatedIn(*machine, "whole").at(0).offset;
    const uintptr_t now = machine->Now(offset);
    char text[320];
    IsaFault fault{ISA_FAULT_UNKNOWN, {}, ISA_EMULATE_MOVBE, 0};
    uint64_t site = 0;
    if (!isa_fault_place(now, &fault.place) || (kStubs && (!runtime_redzone_site(now, &site) || site != offset))) {
        return false;
    }
    isa_fault_describe(text, sizeof(text), &fault, BytesAt(now), kLongest);
    char where[96];
    std::snprintf(where, sizeof(where), kStubs ? "moved from guest offset 0x%llx, +5 in its stub, MOVBE" : "in the image at guest offset 0x%llx, MOVBE", (unsigned long long)offset);
    return std::string(text).starts_with(where);
}

inline bool InThreads(int count) {
    const auto machine = LabMachine();
    const auto function = TheMadeUp().functions.at("upper");
    std::vector<std::vector<Words>> inputs(static_cast<size_t>(count)), expected(inputs.size());
    for (size_t t = 0; t < inputs.size(); ++t) {
        for (uint64_t i = 0; i < 16; ++i) {
            inputs[t].push_back(Input(100 * t + i + 1));
            expected[t].push_back(Call(*machine, function.first, inputs[t].back()));
        }
    }
    machine->Trap(function.first, function.second, kBothSets);
    const uint64_t before = resumed;
    std::atomic<int> wrong = 0, ready = 0;
    std::vector<std::thread> threads;
    for (size_t t = 0; t < inputs.size(); ++t) {
        threads.emplace_back([&, t] {
            for (++ready; ready < count;) {
                std::this_thread::yield();
            }
            for (int round = 0; round < 640; ++round) {
                const size_t i = size_t(round) % 16;
                wrong += Call(*machine, function.first, inputs[t][i]) != expected[t][i];
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    machine->Untrap();
    return !wrong && resumed - before == uint64_t(count) * 640 * 3;
}

// ----------------------------------------------------------------------------- LZCNT ---

// One LZCNT with its neighbour, rewritten as for a processor without it, against this processor's.
inline bool LzcntAlike(const char* name, bool zero) {
    const GuestFunction05& form = Form(name);
    const size_t length = LengthOf(form);
    uint8_t* const pages = NewPages(2 * kPage);
    std::memset(pages, 0xcc, 2 * kPage);
    std::memcpy(pages + 16, form.begin, length + 1);
    LzcntShape shape{};
    shape.length = uint8_t(length);
    std::memcpy(shape.bytes, form.begin, length);
    const uint32_t offset = 16;
    bool same = length >= 5 && lzcnt_compat_apply(pages, kPage, &offset, &shape, 1, pages + kPage, kPage) == LZCNT_COMPAT_OK;
    for (const uint64_t value : {0ull, 1ull, 2ull, 0xffull, 0x7fffffffull, 0x80000000ull, 0x8000000000000000ull, ~0ull, 0x00f0000000000000ull}) {
        if (!same || (std::string(name) == "lzcnt32" ? !uint32_t(value) : !value) != zero) {
            continue;
        }
        GuestRegisters05 native{};
        native.gpr[6] = value;
        native.flags = 0x202;
        GuestRegisters05 rewritten = native;
        g05_run(&native, form.begin);
        g05_run(&rewritten, pages + 16);
        same = std::equal(native.gpr, native.gpr + 16, rewritten.gpr) && !((native.flags ^ rewritten.flags) & 0x41);
    }
    FreePages(pages, 2 * kPage);
    return same;
}
// Two patches that share bytes: none is applied.
inline bool RefusesOverlap() {
    const GuestFunction05& form = Form("lzcnt64");
    std::vector<uint8_t> bytes(kPage + 1024, 0xcc);
    LzcntShape shape{};
    shape.length = 5;
    std::memcpy(shape.bytes, form.begin, 5);
    std::memcpy(bytes.data() + 16, form.begin, 5);
    const std::vector<uint8_t> before = bytes;
    const uint32_t offsets[] = {16, 16};
    const LzcntShape shapes[] = {shape, shape};
    return lzcnt_compat_apply(bytes.data(), kPage, offsets, shapes, 2, bytes.data() + kPage, 1024) != LZCNT_COMPAT_OK && bytes == before;
}
inline bool LeavesUnknownImage() {
    Guest guest = TheMadeUp().guest;
    const std::vector<uint8_t> before = guest.bytes;
    const LzcntBuild* build = nullptr;
    return lzcnt_compat_install(guest.image(), guest.size, kCode, guest.stubs(), kStubRoom, &build) == LZCNT_COMPAT_UNKNOWN_IMAGE && !build && guest.bytes == before;
}

// ------------------------------------------------------------------ one image after another ---

inline bool ForgetsTheOtherImage() {
    uintptr_t old_place = 0;
    {
        const MadeUp two = MakeMadeUp(2);
        Machine first(two.guest, two.segments, kBothSets);
        old_place = first.Now(first.Emulated(two.functions.at("whole1").first, two.functions.at("whole1").second).at(0).offset);
    }
    const auto second = LabMachine();
    // Memory of the first image may be in use again, for the second.
    GuestPlace place;
    const uint64_t offset = EmulatedIn(*second, "whole").at(0).offset;
    const bool gone = !isa_fault_place(old_place, &place) || place.kind != GUEST_PLACE_MOVED || second->Now(place.offset) == old_place;
    return second->published() && gone && ResumesAt(*second, offset);
}

// --------------------------------------------------------------------- the real builds ---

inline constexpr char kNoImages[] = "the boot images of the player's own copies are not in cache/test-images";

struct Adapted {
    Guest guest;
    Segments segments;
    std::vector<RedzonePatch> patches;
    size_t used = 0; // stub bytes
};
// A build's image as the loader has it on a processor without LZCNT.
inline std::optional<Adapted> Adapt(const std::string& key) {
    const std::string& boot = RealBootOf(key);
    std::optional<Guest> guest = OpenGuest(boot);
    if (!guest) {
        fixture::Skip(key + ": " + kNoImages);
        return std::nullopt;
    }
    Adapted adapted{std::move(*guest), SegmentsOf(boot), std::vector<RedzonePatch>(LZCNT_SITE_MAX)};
    const LzcntBuild* build = nullptr;
    REQUIRE(lzcnt_compat_install(adapted.guest.image(), adapted.guest.size, adapted.guest.entry, adapted.guest.stubs(), lzcnt_compat_stub_bytes(), &build) == LZCNT_COMPAT_OK);
    adapted.patches.resize(lzcnt_compat_returns(build, adapted.patches.data(), adapted.patches.size()));
    adapted.used = lzcnt_compat_stub_bytes();
    return adapted;
}
inline const Adapted* Reported() {
    static const std::optional<Adapted> adapted = Adapt(kReported);
    if (!adapted) {
        fixture::Skip(kNoImages);
    }
    return adapted ? &*adapted : nullptr;
}
inline std::unique_ptr<Machine> Load(const Adapted& adapted, unsigned missing = kBothSets) {
    return std::make_unique<Machine>(adapted.guest, adapted.segments, missing, adapted.patches);
}
inline const Processor& Cpu(const char* name) {
    return *std::ranges::find_if(kProcessors, [name](const Processor& processor) { return !std::strcmp(processor.name, name); });
}
inline IsaHostFeatures Host(const Processor& processor) { return isa_features(processor.leaf1, processor.leaf7, processor.extended, processor.xcr0); }

// ------------------------------------------------------------------------- refusals ---

inline void NothingPublishedNothingEmulated() {
    const MadeUp& lab = TheMadeUp();
    Machine machine(lab.guest, lab.segments, kBothSets, {}, false);
    static const uint64_t outside[] = {0, 1ull << 40, 5};
    static const uint64_t many[3 * 65] = {};
    for (const GuestCode& code : {GuestCode{machine.image(), machine.size(), nullptr, 0, nullptr, 0}, GuestCode{machine.image(), machine.size(), outside, 1, nullptr, 0},
                                  GuestCode{nullptr, machine.size(), lab.segments.data(), 2, nullptr, 0}, GuestCode{machine.image(), machine.size(), many, 65, nullptr, 0}}) {
        CHECK(!isa_fault_publish(&code));
        CHECK(Refuses(machine.Now(EmulatedIn(machine, "whole").at(0).offset), Form("movbe32_load").begin, ISA_FAULT_FOREIGN));
    }
}

} // namespace cpu
