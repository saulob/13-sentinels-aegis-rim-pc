// Game code run as on a processor without MOVBE and BMI1. Every instruction of the two sets is given an encoding this
// processor refuses, so each raises a real #UD with a real exception frame; the handler then hands the port's code
// (src/isa_fault.c) the bytes the game has there. No window, no game process.
#pragma once

#include "feature_lab.h"

#include <Zydis/Zydis.h>
#include <atomic>
#include <thread>

#include "bugreports05_guest.h"
#include "cheat_sites.h"
#include "crash_report.h"
#include "isa_emulate.h"
#include "isa_fault.h"
#include "lzcnt_compat.h"
#include "runtime_redzone.h"

#ifndef _WIN32
#include <csignal>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <ucontext.h>
#endif

namespace cpu {

using namespace lab;

#ifdef _WIN32
inline constexpr bool kStubs = true; // instructions leave the image (runtime_redzone.c)
#else
inline constexpr bool kStubs = false;
#endif
inline constexpr unsigned kBothSets = ISA_EMULATE_MOVBE | ISA_EMULATE_BMI1;
inline constexpr size_t kLongest = 15;

// ---------------------------------------------------------------------- memory ---

inline uint8_t* NewPages(size_t bytes) {
#ifdef _WIN32
    void* const pages = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#else
    void* pages = mmap(nullptr, bytes, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    pages = pages == MAP_FAILED ? nullptr : pages;
#endif
    if (!pages) {
        throw std::runtime_error("no memory for the guest image");
    }
    return static_cast<uint8_t*>(pages);
}
inline void FreePages(uint8_t* pages, size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, bytes);
#endif
}
enum class Access { kNone, kRead, kAll };
inline bool Protect(void* at, size_t bytes, Access access) {
#ifdef _WIN32
    DWORD old;
    return VirtualProtect(at, bytes, access == Access::kNone ? PAGE_NOACCESS : access == Access::kRead ? PAGE_READONLY : PAGE_EXECUTE_READWRITE, &old);
#else
    return !mprotect(at, bytes, access == Access::kNone ? PROT_NONE : access == Access::kRead ? PROT_READ : PROT_READ | PROT_WRITE | PROT_EXEC);
#endif
}
inline constexpr size_t kPage = 0x1000;
inline uint8_t* PageOf(const void* at) { return reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(at) & ~(kPage - 1)); }

// ----------------------------------------------------------- the refused instructions ---

struct Trap {
    uintptr_t at;
    uint8_t length;
    uint8_t code[kLongest];
};
inline std::vector<Trap> traps; // sorted, unchanged while guest code runs
inline std::atomic<uint64_t> resumed, resumed_moved, unprotected;
inline std::atomic<uint8_t*> tracked_page; // write protected, as the renderer's tracked pages
inline bool old_handler = false;           // 0.1.0: only instructions inside the image, at old_image
inline std::atomic<uintptr_t> old_image;

inline const uint8_t* CodeAt(uintptr_t rip) {
    const auto trap = std::lower_bound(traps.begin(), traps.end(), rip, [](const Trap& a, uintptr_t b) { return a.at < b; });
    return trap != traps.end() && trap->at == rip ? trap->code : reinterpret_cast<const uint8_t*>(rip);
}
inline bool Resume(void* context, uintptr_t rip) {
    if (old_handler && rip - old_image >= 0x20000000) {
        return false;
    }
    IsaFault fault;
    if (!isa_fault_resume(context, CodeAt(rip), &fault)) {
        return false;
    }
    ++resumed;
    resumed_moved += fault.place.kind == GUEST_PLACE_MOVED;
    return true;
}
inline bool Untrack(void* address) {
    uint8_t* const page = tracked_page;
    if (!page || PageOf(address) != page) {
        return false;
    }
    ++unprotected;
    return Protect(page, kPage, Access::kAll);
}
#ifdef _WIN32
inline LONG CALLBACK OnFault(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && Untrack(reinterpret_cast<void*>(record.ExceptionInformation[1]))) {
        runtime_redzone_after_fault(info->ContextRecord);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return record.ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION && Resume(info->ContextRecord, uintptr_t(info->ContextRecord->Rip))
               ? EXCEPTION_CONTINUE_EXECUTION
               : EXCEPTION_CONTINUE_SEARCH;
}
inline void InstallHandler() {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    AddVectoredExceptionHandler(1, OnFault);
}
#else
inline void OnFault(int number, siginfo_t* info, void* context) {
    const uintptr_t rip = uintptr_t(static_cast<ucontext_t*>(context)->uc_mcontext.gregs[REG_RIP]);
    if (number == SIGSEGV ? Untrack(info->si_addr) : Resume(context, rip)) {
        return;
    }
    if (fixture::crash::watching) {
        fixture::crash::Seen(number, info, context);
    } else {
        std::signal(number, SIG_DFL); // it happens again, and ends the process
    }
}
inline void InstallHandler() {
    const rlimit none{0, 0};
    setrlimit(RLIMIT_CORE, &none);
    struct sigaction action {};
    action.sa_sigaction = OnFault;
    action.sa_flags = SA_SIGINFO;
    sigaction(SIGILL, &action, nullptr);
    sigaction(SIGSEGV, &action, nullptr);
}
#endif

// A thread stopped at an instruction, for the port's code alone: no exception is raised.
struct Stopped {
#ifdef _WIN32
    alignas(16) CONTEXT context;
#else
    ucontext_t context;
#endif
    explicit Stopped(uintptr_t rip) {
        std::memset(&context, 0, sizeof(context));
        for (int i = 0; i < 16; ++i) {
            Set(i, reinterpret_cast<uint64_t>(stack.data() + 512 + 8 * i)); // each can be a base
        }
        Set(4, reinterpret_cast<uint64_t>(stack.data() + 512));
        SetRip(rip);
        SetFlags(0x2d7);
    }
#ifdef _WIN32
    uint64_t Get(int i) const { return (&context.Rax)[i]; }
    void Set(int i, uint64_t value) { (&context.Rax)[i] = value; }
    uint64_t Rip() const { return context.Rip; }
    void SetRip(uint64_t rip) { context.Rip = rip; }
    uint64_t Flags() const { return context.EFlags; }
    void SetFlags(uint64_t flags) { context.EFlags = DWORD(flags); }
#else
    static constexpr int kOrder[16] = {REG_RAX, REG_RCX, REG_RDX, REG_RBX, REG_RSP, REG_RBP, REG_RSI, REG_RDI,
                                       REG_R8,  REG_R9,  REG_R10, REG_R11, REG_R12, REG_R13, REG_R14, REG_R15};
    uint64_t Get(int i) const { return uint64_t(context.uc_mcontext.gregs[kOrder[i]]); }
    void Set(int i, uint64_t value) { context.uc_mcontext.gregs[kOrder[i]] = greg_t(value); }
    uint64_t Rip() const { return uint64_t(context.uc_mcontext.gregs[REG_RIP]); }
    void SetRip(uint64_t rip) { context.uc_mcontext.gregs[REG_RIP] = greg_t(rip); }
    uint64_t Flags() const { return uint64_t(context.uc_mcontext.gregs[REG_EFL]); }
    void SetFlags(uint64_t flags) { context.uc_mcontext.gregs[REG_EFL] = greg_t(flags); }
#endif
    std::vector<uint8_t> stack = std::vector<uint8_t>(1024, 0x5a);
};
// The port leaves a thread it cannot help as it was.
inline bool Refuses(uintptr_t rip, const uint8_t* code, IsaFaultResult why) {
    Stopped thread(rip);
    const auto before = thread.context;
    IsaFault fault{};
    const int done = isa_fault_resume(&thread.context, code, &fault);
    return !done && fault.result == why && !std::memcmp(&before, &thread.context, sizeof(before));
}

// -------------------------------------------------------------------- a loaded image ---

using Segments = std::vector<uint64_t>; // {address, size, flags}
struct Instruction {
    uint64_t offset;
    uint8_t length;
    unsigned set; // ISA_EMULATE_*
};

inline Segments SegmentsOf(const std::string& boot) {
    size_t at = 8 + 6 * 8;
    const uint64_t count = ValueAt<uint64_t>(boot, 24);
    at += 8 + 32;
    at += 8 + ValueAt<uint64_t>(boot, at) * 56;
    at += 8 + ValueAt<uint64_t>(boot, at) * 24;
    Segments segments(count * 3);
    std::memcpy(segments.data(), boot.data() + at, segments.size() * 8);
    return segments;
}

class Machine {
public:
    // `guest` has every other change of the port already, as in the loader; `patches` are the ones that come back.
    Machine(const Guest& guest, Segments segments, unsigned missing, const std::vector<RedzonePatch>& patches = {}, bool publish = true)
        : size_(guest.size), bytes_((guest.bytes.size() + kPage - 1) & ~(kPage - 1)), missing_(missing), segments_(std::move(segments)), original_(guest.bytes) {
        pages_ = NewPages(bytes_);
        std::memcpy(pages_, original_.data(), original_.size());
        moved_ = runtime_redzone_install(pages_, size_, segments_.data(), segments_.size() / 3, missing_, patches.data(), patches.size());
        const GuestCode code{pages_, size_, segments_.data(), segments_.size() / 3, pages_ + size_, original_.size() - size_};
        published_ = publish && isa_fault_publish(&code);
        old_image = reinterpret_cast<uintptr_t>(pages_);
    }
    ~Machine() {
        Untrap();
        static const uint64_t nothing[3] = {};
        const GuestCode none{pages_, 0, nothing, 0, nullptr, 0};
        isa_fault_publish(&none);
        FreePages(pages_, bytes_);
    }
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;

    uint8_t* image() const { return pages_; }
    uint64_t size() const { return size_; }
    const std::vector<uint8_t>& original() const { return original_; }
    const Segments& segments() const { return segments_; }
    uint64_t moved() const { return moved_; }
    bool published() const { return published_; }

    // The instructions of the two sets in a stretch of the original code.
    std::vector<Instruction> Emulated(uint64_t begin, uint64_t end, unsigned sets = kBothSets) const {
        ZydisDecoder decoder;
        ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
        std::vector<Instruction> found;
        ZydisDecodedInstruction in;
        for (uint64_t at = begin; at < end; at += in.length) {
            if (!ZYAN_SUCCESS(ZydisDecoderDecodeInstruction(&decoder, nullptr, original_.data() + at, end - at, &in))) {
                in.length = 1;
                continue;
            }
            const bool bmi = in.mnemonic == ZYDIS_MNEMONIC_ANDN || in.mnemonic == ZYDIS_MNEMONIC_BEXTR || in.mnemonic == ZYDIS_MNEMONIC_BLSI ||
                             in.mnemonic == ZYDIS_MNEMONIC_BLSMSK || in.mnemonic == ZYDIS_MNEMONIC_BLSR;
            const unsigned set = in.mnemonic == ZYDIS_MNEMONIC_MOVBE ? unsigned(ISA_EMULATE_MOVBE) : bmi ? unsigned(ISA_EMULATE_BMI1) : 0u;
            if (set & sets) {
                found.push_back({at, in.length, set});
            }
        }
        return found;
    }
    // The stub a site jumps to, 0 for code still in place.
    uintptr_t StubOf(uint64_t site) const {
        if (!kStubs || pages_[site] != 0xe9 || original_[site] == 0xe9) {
            return 0;
        }
        int32_t distance;
        std::memcpy(&distance, pages_ + site + 1, 4);
        const uintptr_t stub = reinterpret_cast<uintptr_t>(pages_) + site + 5 + int64_t(distance);
        return stub - reinterpret_cast<uintptr_t>(pages_) < size_ ? 0 : stub;
    }
    // Where an instruction of the original code runs now.
    uintptr_t Now(uint64_t offset) const {
        for (uint64_t back = 0; back < 64 && back <= offset; ++back) {
            const uintptr_t stub = StubOf(offset - back);
            if (!stub) {
                continue;
            }
            RedzonePlace place;
            for (uintptr_t at = stub; runtime_redzone_locate(at, &place) && place.site == offset - back; ++at) {
                if (place.length && place.instruction == offset) {
                    return at;
                }
            }
            break;
        }
        return reinterpret_cast<uintptr_t>(pages_) + offset;
    }
    bool Moved(uint64_t offset) const { return Now(offset) - reinterpret_cast<uintptr_t>(pages_) >= size_; }

    void Trap(uint64_t begin, uint64_t end, unsigned sets) {
        for (const Instruction& one : Emulated(begin, end, sets)) {
            cpu::Trap trap{Now(one.offset), one.length, {}};
            uint8_t* const code = reinterpret_cast<uint8_t*>(trap.at);
            RedzonePlace place;
            if (Moved(one.offset) && runtime_redzone_locate(trap.at, &place)) {
                trap.length = place.length;
            }
            std::memcpy(trap.code, code, trap.length);
            Protect(PageOf(code), PageOf(code + trap.length) - PageOf(code) + kPage, Access::kAll);
            if (one.set == ISA_EMULATE_BMI1) {
                code[2] |= 4; // VEX.L
            } else {
                size_t opcode = 0;
                while (code[opcode] != 0x0f) {
                    ++opcode;
                }
                code[opcode + 2] = 0xff;
            }
            traps.insert(std::upper_bound(traps.begin(), traps.end(), trap, [](const cpu::Trap& a, const cpu::Trap& b) { return a.at < b.at; }), trap);
        }
    }
    void Untrap() {
        for (const cpu::Trap& trap : traps) {
            std::memcpy(reinterpret_cast<void*>(trap.at), trap.code, trap.length);
        }
        traps.clear();
    }

private:
    const uint64_t size_;
    const size_t bytes_;
    const unsigned missing_;
    const Segments segments_;
    const std::vector<uint8_t> original_;
    uint8_t* pages_ = nullptr;
    uint64_t moved_ = 0;
    bool published_ = false;
};

// ------------------------------------------------------------------- made-up functions ---

struct MadeUp {
    Guest guest = BlankGuest(1u << 20);
    Segments segments;
    std::map<std::string, std::pair<uint64_t, uint64_t>> functions;
};
inline constexpr uint64_t kCode = 0x1000, kFrames = 0x40000, kTable = 0x50000;

// The functions `copies` times over, with the .eh_frame_hdr the red-zone protection finds functions by.
inline MadeUp MakeMadeUp(int copies = 1) {
    MadeUp lab;
    std::vector<uint8_t>& bytes = lab.guest.bytes;
    std::vector<std::pair<uint64_t, uint64_t>> ranges;
    uint64_t at = kCode;
    for (int copy = 0; copy < copies; ++copy) {
        for (size_t i = 0; i < g05_function_count; ++i) {
            const GuestFunction05& function = g05_functions[i];
            const uint64_t length = uint64_t(function.end - function.begin);
            std::memcpy(bytes.data() + at, function.begin, length);
            ranges.emplace_back(at, at + length);
            lab.functions.emplace(copy ? std::string(function.name) + std::to_string(copy) : function.name, ranges.back());
            at = (at + length + 31) & ~uint64_t(15);
        }
    }
    const auto put = [&bytes](uint64_t where, uint64_t value) {
        const uint32_t word = uint32_t(value);
        std::memcpy(bytes.data() + where, &word, 4);
    };
    put(kTable, 0x3b031b01);
    put(kTable + 4, kFrames - (kTable + 4));
    put(kTable + 8, ranges.size());
    for (size_t i = 0; i < ranges.size(); ++i) {
        const uint64_t frame = kFrames + 0x20 + 16 * i;
        put(frame, 12);
        put(frame + 4, frame + 4 - kFrames);
        put(frame + 8, ranges[i].first - (frame + 8));
        put(frame + 12, ranges[i].second - ranges[i].first);
        put(kTable + 12 + 8 * i, ranges[i].first - kTable);
        put(kTable + 16 + 8 * i, frame - kTable);
    }
    lab.segments = {kCode, at - kCode, 5, kFrames, kTable + 12 + 8 * ranges.size() + 16 - kFrames, 4};
    return lab;
}
inline const MadeUp& TheMadeUp() {
    static const MadeUp lab = MakeMadeUp();
    return lab;
}

using Words = std::vector<uint64_t>;
inline Words Input(uint64_t seed = 1) {
    Words words(48);
    for (uint64_t& word : words) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        word = seed ^ seed >> 29;
    }
    return words;
}
inline Words Call(const Machine& machine, uint64_t function, const Words& input) {
    using Function = __attribute__((sysv_abi)) uint64_t (*)(const uint64_t*, uint64_t*);
    alignas(16) static thread_local uint64_t in[48];
    alignas(16) static thread_local uint64_t out[48];
    std::copy(input.begin(), input.end(), in);
    std::fill(std::begin(out), std::end(out), 0xeeeeeeeeeeeeeeeeull);
    reinterpret_cast<Function>(machine.image() + function)(in, out);
    return Words(std::begin(out), std::end(out));
}

struct Comparison {
    bool same = false;
    uint64_t emulated = 0, moved = 0; // instructions emulated
};
// A function on this processor, and then as on one without `missing`.
inline Comparison Compare(Machine& machine, std::pair<uint64_t, uint64_t> function, const std::vector<Words>& inputs, unsigned missing = kBothSets) {
    std::vector<Words> expected;
    for (const Words& input : inputs) {
        expected.push_back(Call(machine, function.first, input));
    }
    machine.Trap(function.first, function.second, missing);
    const uint64_t before = resumed, before_moved = resumed_moved;
    Comparison result{true};
    for (size_t i = 0; i < inputs.size(); ++i) {
        result.same &= Call(machine, function.first, inputs[i]) == expected[i];
    }
    result.emulated = resumed - before;
    result.moved = resumed_moved - before_moved;
    machine.Untrap();
    return result;
}
inline std::vector<Words> Inputs() {
    std::vector<Words> inputs{Input(1), Input(2), Input(3)};
    inputs[1][1] = 0; // both ways of the branches
    return inputs;
}
// `moved`: whether the function's emulated instructions run from stubs, where there are stubs.
inline bool RunsAlike(const char* name, bool moved = true, unsigned missing = kBothSets) {
    const MadeUp& lab = TheMadeUp();
    Machine machine(lab.guest, lab.segments, missing);
    const Comparison result = Compare(machine, lab.functions.at(name), Inputs(), missing);
    if (!result.same || !result.emulated || (kStubs && result.moved != (moved ? result.emulated : 0)) || (!kStubs && result.moved)) {
        std::printf("  %s: %s, %d emulated, %d of them moved\n", name, result.same ? "same" : "different", int(result.emulated), int(result.moved));
        return false;
    }
    return true;
}

// --------------------------------------------------------------------- the real images ---

inline const std::string& RealBootOf(const std::string& key) {
    static std::map<std::string, std::string> boots;
    const auto [boot, fresh] = boots.try_emplace(key);
    if (fresh) {
        boot->second = ReadWhole(RealImages() / key / "boot.bin");
    }
    return boot->second;
}

// The HCA header reader of the report: header, its size, two unused, the format found, its kind.
inline constexpr uint64_t kReaderInstruction = 0x1f, kReaderBytes = 0x2c0;
inline std::vector<uint64_t> Readers(const std::vector<uint8_t>& image, uint64_t size) {
    static constexpr uint8_t kPattern[] = {0x0f, 0x38, 0xf0, 0x0f, 0x81, 0xe1, 0x7f, 0x7f, 0x7f, 0x7f, 0x81, 0xf9, 0x00, 0x41, 0x43, 0x48};
    std::vector<uint64_t> found;
    for (auto at = image.begin(); (at = std::search(at, image.begin() + std::ptrdiff_t(size), std::begin(kPattern), std::end(kPattern))) != image.begin() + std::ptrdiff_t(size); ++at) {
        found.push_back(uint64_t(at - image.begin()) - kReaderInstruction);
    }
    return found;
}
using Header = std::array<uint8_t, 0x80>;
inline Header HcaHeader(unsigned chunks, uint64_t seed) {
    Header header{};
    size_t at = 0;
    const auto put = [&](std::initializer_list<unsigned> bytes) {
        for (const unsigned byte : bytes) {
            header[at++] = uint8_t(byte);
        }
    };
    const auto any = [&seed] { return unsigned((seed = seed * 6364136223846793005ull + 1442695040888963407ull) >> 40); };
    put({'H', 'C', 'A', 0, 2, 0, 0, 0x60, 'f', 'm', 't', 0, 2, 0, 0xbb, 0x80, 0, 0, any(), any(), 0, 0x80, 0, any()});
    if (chunks & 1) {
        put({'c', 'o', 'm', 'p', 1, 0x55, 1, 15, 1, 0, 0x80, 0, 0, 0, 0, 0});
    } else {
        put({'d', 'e', 'c', 0, 1, 0x55, 1, 15, 0x7f, 0x7f, 0x12, 1});
    }
    if (chunks & 2) put({'v', 'b', 'r', 0, 0, any(), 0, any()});
    if (chunks & 4) put({'a', 't', 'h', 0, 0, 1});
    if (chunks & 8) put({'l', 'o', 'o', 'p', 0, 0, any(), any(), 0, 1, any(), any(), 0, any(), 0, any()});
    if (chunks & 16) put({'c', 'i', 'p', 'h', 0, 56});
    if (chunks & 32) put({'r', 'v', 'a', 0, 0x3f, 0x80, any(), any()});
    if (chunks & 64) header[any() % 40] ^= uint8_t(1 + any() % 255);
    return header;
}
struct Format {
    int answer = 0;
    std::array<uint32_t, 40> found{};
    bool operator==(const Format&) const = default;
};
inline Format ReadHeader(const Machine& machine, uint64_t reader, const Header& header) {
    using Reader = __attribute__((sysv_abi)) int (*)(const uint8_t*, uint32_t, uint64_t, uint64_t, uint32_t*, uint32_t*);
    Format format;
    format.found.fill(0xeeeeeeee);
    format.answer = reinterpret_cast<Reader>(machine.image() + reader)(header.data(), uint32_t(header.size()), 0, 0, format.found.data(), format.found.data() + 32);
    return format;
}
inline std::vector<Header> Headers() {
    std::vector<Header> headers;
    for (unsigned chunks = 0; chunks < 128; ++chunks) {
        headers.push_back(HcaHeader(chunks, chunks + 1));
    }
    return headers;
}
struct ReaderResult {
    bool same = true, understood = false;
    uint64_t emulated = 0, moved = 0;
};
inline ReaderResult CompareReader(Machine& machine, uint64_t reader, unsigned missing = kBothSets) {
    const std::vector<Header> headers = Headers();
    std::vector<Format> expected;
    for (const Header& header : headers) {
        expected.push_back(ReadHeader(machine, reader, header));
    }
    machine.Trap(reader, reader + kReaderBytes, missing);
    const uint64_t before = resumed, before_moved = resumed_moved;
    ReaderResult result;
    for (size_t i = 0; i < headers.size(); ++i) {
        const Format format = ReadHeader(machine, reader, headers[i]);
        result.same &= format == expected[i];
        result.understood |= !format.answer && std::count(format.found.begin(), format.found.end(), 48000u);
    }
    result.emulated = resumed - before;
    result.moved = resumed_moved - before_moved;
    machine.Untrap();
    return result;
}

// Whether every emulated instruction of the functions that need it was taken out of the way of the exception frame.
struct Census {
    size_t moved = 0, wrong = 0;
};
inline Census MovedInstructions(const Machine& machine) {
    Census census;
    if (!kStubs) {
        return census;
    }
    for (uint64_t s = 0; s < machine.segments().size(); s += 3) {
        if (!(machine.segments()[s + 2] & 1)) {
            continue;
        }
        const uint64_t end = machine.segments()[s] + machine.segments()[s + 1];
        for (uint64_t site = machine.segments()[s]; site + 5 <= end; ++site) {
            const uintptr_t stub = machine.image()[site] == 0xe9 ? machine.StubOf(site) : 0;
            RedzonePlace place;
            if (!stub || !runtime_redzone_locate(stub, &place) || place.site != site) {
                continue;
            }
            for (uintptr_t at = stub; runtime_redzone_locate(at, &place) && place.site == site; ++at) {
                const unsigned set = place.length ? isa_emulated_set(reinterpret_cast<const uint8_t*>(at), place.length) : 0;
                if (!set) {
                    continue;
                }
                ++census.moved;
                GuestPlace guest;
                census.wrong += isa_emulated_set(machine.original().data() + place.instruction, kLongest) != set || !place.lowered ||
                                !isa_fault_place(at, &guest) || guest.kind != GUEST_PLACE_MOVED || guest.offset != place.instruction || guest.available != place.length;
            }
        }
    }
    return census;
}

// ------------------------------------------------------------------------ processors ---

struct Processor {
    const char* name;
    uint32_t leaf1, leaf7, extended;
    uint64_t xcr0;
    unsigned emulated;
    bool rewrites_lzcnt, runs;
    IsaAvxState avx;
};
inline constexpr uint32_t kSse = 1u << 0 | 1u << 9 | 1u << 19 | 1u << 20 | 1u << 23, kSaved = 1u << 26 | 1u << 27, kAvx = 1u << 28, kF16c = 1u << 29,
                          kFma = 1u << 12, kMovbe = 1u << 22, kBmi1 = 1u << 3, kAvx2 = 1u << 5, kBmi2 = 1u << 8, kLzcnt = 1u << 5, kSse4a = 1u << 6;
inline constexpr uint32_t kSandy = kSse | kSaved | kAvx, kIvy = kSandy | kF16c, kModern = kIvy | kFma | kMovbe;
inline constexpr Processor kProcessors[] = {
    {"Sandy Bridge", kSandy, 0, 0, 7, kBothSets, true, true, ISA_AVX_READY},
    {"Ivy Bridge", kIvy, 0, 0, 7, kBothSets, true, true, ISA_AVX_READY},
    {"Core i5-3470", kIvy, 0, 0, 7, kBothSets, true, true, ISA_AVX_READY},
    {"Core i7-3770", kIvy, 0, 0, 7, kBothSets, true, true, ISA_AVX_READY},
    {"Haswell", kModern, kBmi1 | kAvx2 | kBmi2, kLzcnt, 7, 0, false, true, ISA_AVX_READY},
    {"Skylake", kModern, kBmi1 | kAvx2 | kBmi2, kLzcnt, 7, 0, false, true, ISA_AVX_READY},
    {"current Intel", kModern, kBmi1 | kAvx2 | kBmi2, kLzcnt, 0x207, 0, false, true, ISA_AVX_READY},
    {"Bulldozer", kSandy, 0, kLzcnt | kSse4a, 7, kBothSets, false, true, ISA_AVX_READY},
    {"Piledriver", kIvy | kFma, kBmi1, kLzcnt | kSse4a, 7, ISA_EMULATE_MOVBE, false, true, ISA_AVX_READY},
    {"Ryzen", kModern, kBmi1 | kAvx2 | kBmi2, kLzcnt | kSse4a, 7, 0, false, true, ISA_AVX_READY},
    {"Zen 2", kModern, kBmi1 | kAvx2 | kBmi2, kLzcnt | kSse4a, 7, 0, false, true, ISA_AVX_READY},
    {"Steam Deck", kModern, kBmi1 | kAvx2 | kBmi2, kLzcnt | kSse4a, 7, 0, false, true, ISA_AVX_READY},
    {"AVX without AVX2", kModern, kBmi1, kLzcnt, 7, 0, false, true, ISA_AVX_READY},
    {"AVX without OSXSAVE", kModern & ~(1u << 27), kBmi1, kLzcnt, 0, 0, false, false, ISA_AVX_OFF_IN_SYSTEM},
    {"AVX state not in XCR0", kModern, kBmi1, kLzcnt, 3, 0, false, false, ISA_AVX_OFF_IN_SYSTEM},
    {"without BMI1", kModern, 0, kLzcnt, 7, ISA_EMULATE_BMI1, false, true, ISA_AVX_READY},
    {"without MOVBE", kModern & ~kMovbe, kBmi1, kLzcnt, 7, ISA_EMULATE_MOVBE, false, true, ISA_AVX_READY},
    {"without LZCNT", kModern, kBmi1, 0, 7, 0, true, true, ISA_AVX_READY},
    {"every extension", ~0u, ~0u, ~0u, 0x2e7, 0, false, true, ISA_AVX_READY},
    {"Nehalem, no AVX", kSse | kSaved, 0, 0, 3, kBothSets, true, false, ISA_AVX_NOT_IN_PROCESSOR},
};
inline bool Decides(const Processor& processor) {
    const IsaHostFeatures host = isa_features(processor.leaf1, processor.leaf7, processor.extended, processor.xcr0);
    char missing[96];
    return isa_emulation_needed(host) == processor.emulated && !!lzcnt_compat_needed(host) == processor.rewrites_lzcnt &&
           !isa_missing_sets(host, 0, missing, sizeof(missing)) == processor.runs && isa_avx_state(processor.leaf1, processor.xcr0) == processor.avx;
}

// ----------------------------------------------------------- a process that may end badly ---

inline constexpr int kFineExit = 0, kBadExit = 7;
#ifdef _WIN32
inline constexpr int kIllegalInstruction = int(0xC000001Du), kBadAddress = int(0xC0000005u);
inline constexpr char kNowhere[] = "NUL";
#else
inline constexpr int kIllegalInstruction = 1000 + SIGILL, kBadAddress = 1000 + SIGSEGV;
inline constexpr char kNowhere[] = "/dev/null";
#endif
// The program again with "--child name"; 1000 + the signal on Linux.
inline std::string program;
inline int Child(const std::string& name) {
#ifdef _WIN32
    const std::string quoted = "\"" + program + "\"";
    return int(_spawnl(_P_WAIT, program.c_str(), quoted.c_str(), "--child", name.c_str(), nullptr));
#else
    std::fflush(stdout);
    const pid_t child = fork();
    if (!child) {
        execl("/proc/self/exe", program.c_str(), "--child", name.c_str(), nullptr);
        _exit(kBadExit);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFSIGNALED(status) ? 1000 + WTERMSIG(status) : WEXITSTATUS(status);
#endif
}
inline int RunChild(const std::string& name) {
    if (name == "watched" || name == "displaced") {
        fixture::crash::Watch();
    }
    if (name == "displaced") {
        std::fflush(stdout);
        CHECK(std::freopen(kNowhere, "w", stdout)); // the crash it reports is the expected one
    }
    if (name == "watched") {
        InstallHandler();
        fixture::crash::Watch(); // as every announced program does when it starts
    }
    const MadeUp& lab = TheMadeUp();
    Machine machine(lab.guest, lab.segments, kBothSets);
    const auto function = lab.functions.at(name == "old" || name == "recovered" || name == "watched" || name == "displaced" ? "whole" : name == "unknown" ? "undefined" : "store");
    machine.Trap(function.first, function.second, kBothSets);
    if (name == "old") {
        old_handler = true;
        old_image = kStubs ? reinterpret_cast<uintptr_t>(machine.image()) : 0; // everywhere outside the image
    }
    if (name == "foreign") {
        using Function = __attribute__((sysv_abi)) uint64_t (*)(const uint64_t*, uint64_t*);
        uint64_t words[48] = {};
        for (size_t i = 0; i < g05_function_count; ++i) {
            if (!std::strcmp(g05_functions[i].name, "undefined")) {
                reinterpret_cast<Function>(reinterpret_cast<uintptr_t>(g05_functions[i].begin))(words, words);
            }
        }
        return kBadExit;
    }
    if (name == "pointer") {
        using Function = __attribute__((sysv_abi)) uint64_t (*)(const uint64_t*, uint64_t*);
        uint64_t words[48] = {};
        reinterpret_cast<Function>(machine.image() + function.first)(words, reinterpret_cast<uint64_t*>(8));
        return kBadExit;
    }
    Call(machine, function.first, Input());
    return kFineExit;
}
inline void Start(int argc, char** argv) {
    program = argv[0];
#ifdef _WIN32
    char path[MAX_PATH];
    if (GetModuleFileNameA(nullptr, path, MAX_PATH)) {
        program = path;
    }
    _putenv_s("TSR_RED_ZONE_SCRIBBLE", "1"); // as a system whose exception frame leaves nothing of the red zone
#endif
    const bool child = argc == 3 && std::string(argv[1]) == "--child";
    if (!child) {
        fixture::crash::Watch();
    }
    InstallHandler();
    if (child) {
        std::exit(RunChild(argv[2]));
    }
}

} // namespace cpu
