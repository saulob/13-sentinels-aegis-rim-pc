// Counterproofs of the scenes in other shapes: each rule first finds nothing wrong, then the defect it is there for. In an
// earlier and a later executable's code, on made-up images.
#include "ultrawide_scene_rules.h"

#include "announced.h"
#include "cheats_window_ultrawide_defects/wide_defects.h"

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>
#endif

using namespace scene;

extern "C" {
uint64_t scene_seen_stack;
void GUEST_HOOK_ABI scene_look_at_stack(GuestRegs* regs);
}
__asm__(".text\n.globl scene_look_at_stack\nscene_look_at_stack:\nmovq %rsp, scene_seen_stack(%rip)\nretq\n");

namespace {

constexpr TsrSize kWide{3416, 1440}, kWidest{5120, 1440};

struct Defective {
    explicit Defective(WideDefect defect) { wide_defect = defect; }
    ~Defective() { wide_defect = WIDE_SOUND; }
};

template <typename Ask> void Detects(WideDefect defect, const char* problem, Ask&& ask) {
    for (const char* build : {"CUSA19610-1.00", "CUSA19610-1.02"}) {
        const About about(build);
        WideGame sound(WideFormOf(build)), defective(WideFormOf(build)); // a defect may leave its image damaged
        const Problems before = ask(sound), after = [&] {
            const Defective with(defect);
            return ask(defective);
        }();
        const About found("without the defect: " + Shown(before) + "; with it: " + Shown(after));
        CHECK(before.empty() && after.contains(problem));
    }
}
void Detects(WideDefect defect, Problems (*rule)(WideGame&, const Shot&, TsrSize), const char* problem, TsrSize target = kWide) {
    Detects(defect, problem, [&](WideGame& game) {
        const Shot original = OriginalShot(game);
        REQUIRE(game.Install(target));
        const Problems problems = rule(game, original, target);
        game.Remove();
        return problems;
    });
}

// -------------------------------------------------- crashes, each in a process of its own ---

constexpr int kSurvived = 0, kOther = 40, kNotAPointer = 41, kSmallAddress = 42, kNotRun = 43, kOtherPointer = 44, kProtected = 45;
uintptr_t expected_address = 0; // inside a page without access
const char* expected_hook = "";
uint64_t expected_pointer = 0; // what session 083 took for the parts of a sprite file

// Ends the process with what the fault was, by the handler of the expected hook: a read through that very pointer, through
// another the processor gives no address for, or of the list of passes that is not there. The way back to the stub is on the stack.
[[noreturn]] void Judge(bool read, bool no_address, uintptr_t address, const uint64_t* registers, const uint64_t* stack) {
    constexpr size_t kFrame = 128, kRegisters = 16, kNear = 0x20;
    bool held = false;
    for (size_t i = 0; i < kRegisters; ++i) held = held || (expected_pointer && registers[i] - expected_pointer < kNear);
    int judged = kOther;
    for (size_t i = 0; i < kFrame; ++i) {
        GuestHookPlace place;
        if (!guest_hook_place(uintptr_t(stack[i]), &place) || place.part != std::string_view("back from the port's handler")) {
            continue;
        }
        if (read && place.name == std::string_view(expected_hook)) {
            if (no_address) judged = held ? kNotAPointer : kOtherPointer;
            else if (address == 8 || address == 16) judged = kSmallAddress; // the first and the last pass of a list
            else if (expected_address && address - expected_address < 0x108) judged = kProtected; // the file's header
        }
        break;
    }
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), UINT(judged));
#endif
    _exit(judged);
}
#ifdef _WIN32
LONG CALLBACK OnFault(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    if (record.ExceptionCode != EXCEPTION_ACCESS_VIOLATION) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    Judge(record.ExceptionInformation[0] == 0, record.ExceptionInformation[1] == UINTPTR_MAX, record.ExceptionInformation[1],
          reinterpret_cast<const uint64_t*>(&info->ContextRecord->Rax), reinterpret_cast<const uint64_t*>(info->ContextRecord->Rsp));
}
#else
void OnFault(int, siginfo_t* info, void* context) {
    const auto* const registers = static_cast<const ucontext_t*>(context)->uc_mcontext.gregs;
    Judge(true, info->si_code == SI_KERNEL, reinterpret_cast<uintptr_t>(info->si_addr), reinterpret_cast<const uint64_t*>(&registers[0]),
          reinterpret_cast<const uint64_t*>(registers[REG_RSP]));
}
#endif
void CatchFaults() {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    AddVectoredExceptionHandler(1, OnFault);
#else
    static std::array<uint8_t, 64 * 1024> stack;
    const stack_t other{.ss_sp = stack.data(), .ss_flags = 0, .ss_size = stack.size()};
    sigaltstack(&other, nullptr);
    struct sigaction action{};
    action.sa_sigaction = OnFault;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &action, nullptr);
#endif
}

struct Crash {
    const char *name, *hook;
    WideDefect defect;
    int ends;
    void (*act)(WideGame& game);
};
void QueueTitle(WideGame& game) {
    game.Take({3414, 1440});
    const SpriteLayer art{.sprites = {{0}, {2}}, .part = "title_01"};
    const auto [file, elements] = game.MakeFile(art);
    // Where the last neighbour, read as a file, has its parts: two fields of the elements behind it, no address.
    std::memcpy(&expected_pointer, elements[3] + 0xf8, sizeof(expected_pointer));
    fixture::Require((expected_pointer >> 47) != 0 && (expected_pointer >> 47) != 0x1ffff, __LINE__, "no pointer stands there");
    game.Queue(file, elements, art.matrix);
}
void FillFirst(WideGame& game) { game.Fill(WIDE_SITE_FILL, {{{{-960, 540}, {960, -540}}}}, 2); }
// A file pointer into a page without access: the hook leaves it, unless every pointer is taken for one that can be read.
void QueueReleased(WideGame& game) {
    static const Walled wall(0, false);
    if (wide_defect == WIDE_UNCHECKED_READS) wide_view_set_memory_map([](uintptr_t, uint64_t) -> int { return 1; });
    expected_address = uintptr_t(wall.address());
    game.Take({3414, 1440});
    const SpriteLayer veil{.sprites = {{.plain = true}}};
    const auto [file, elements] = game.MakeFile(veil);
    game.Queue(wall.data(), elements, veil.matrix);
}
constexpr Crash kCrashes[] = {{"keyframe", "sprite layer", WIDE_KEYFRAME_AS_FILE, kNotAPointer, QueueTitle},
                              {"no-passes", "fill", WIDE_NO_PASSES_YET, kSmallAddress, FillFirst},
                              {"other-pointer", "sprite layer", WIDE_OTHER_BAD_POINTER, kOtherPointer, QueueTitle},
                              {"unchecked", "sprite layer", WIDE_UNCHECKED_READS, kProtected, QueueReleased}};

std::string program;
int Child(const std::string& name, const std::string& build, const char* how) {
#ifdef _WIN32
    const std::string quoted = "\"" + program + "\"";
    return int(_spawnl(_P_WAIT, program.c_str(), quoted.c_str(), "--child", name.c_str(), build.c_str(), how, nullptr));
#else
    std::fflush(stdout);
    const pid_t child = fork();
    if (!child) {
        execl("/proc/self/exe", program.c_str(), "--child", name.c_str(), build.c_str(), how, nullptr);
        _exit(kNotRun);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : kNotRun;
#endif
}
int RunChild(const std::string& name, const std::string& build, std::string_view how) {
    const auto* const crash = std::ranges::find_if(kCrashes, [&](const Crash& each) { return name == each.name; });
    const std::string boot = how.ends_with("-real") ? BootOf(build) : "";
    if (crash == std::end(kCrashes) || (how.ends_with("-real") && boot.empty())) {
        return kNotRun;
    }
    CatchFaults();
    expected_hook = crash->hook;
    if (how.starts_with("defect")) {
        wide_defect = crash->defect;
    }
    try {
        WideGame game(WideFormOf(build), boot.empty() ? nullptr : &boot);
        if (!game.Install({3414, 1440})) {
            return kNotRun;
        }
        crash->act(game);
    } catch (...) {
        return kNotRun;
    }
    return kSurvived;
}
void Crashes(const Crash& crash) {
    size_t missing = 0;
    for (const WideForm& form : kWideForms) {
        for (const bool real : {false, true}) {
            if (real && BootOf(form.build).empty()) {
                ++missing;
                continue;
            }
            const int sound = Child(crash.name, form.build, real ? "sound-real" : "sound"), defective = Child(crash.name, form.build, real ? "defect-real" : "defect");
            const About about(Text("%s, %s: ends with %d, with the defect with %d", form.build, real ? "real image" : "made-up image", sound, defective));
            CHECK(sound == kSurvived && defective == crash.ends);
        }
    }
    MissingImages(missing, std::size(kWideForms));
}

// ------------------------------------------------------------------- damaged stubs ---

bool ReplaceIn(uint8_t* stub, const std::vector<uint8_t>& from, const std::vector<uint8_t>& to) {
    uint8_t* const end = stub + guest_hook_stub_size();
    uint8_t* const at = std::search(stub, end, from.begin(), from.end());
    if (at == end) {
        return false;
    }
    std::copy(to.begin(), to.end(), at);
    return true;
}
uint8_t* StubOf(WideGame& game, WideSite site) {
    int32_t distance;
    std::memcpy(&distance, game.image() + game.At(site) + 1, 4);
    return game.image() + game.At(site) + 5 + distance;
}
void DetectsDamage(const char* problem, bool (*damage)(WideGame& game)) {
    for (const char* build : {"CUSA19610-1.00", "CUSA19610-1.02"}) {
        const About about(build);
        WideGame game(WideFormOf(build));
        REQUIRE(game.Install(kWide));
        const Problems before = StubRule(game);
        REQUIRE(damage(game));
        const Problems after = StubRule(game);
        const About found("whole: " + Shown(before) + "; damaged: " + Shown(after));
        CHECK(before.empty() && after.contains(problem));
        REQUIRE(game.Install(kWide));
        CHECK(StubRule(game).empty());
    }
}
bool OtherJump(WideGame& game, int32_t by) {
    int32_t distance;
    uint8_t* const at = game.image() + game.At(WIDE_SITE_LAYER) + 1;
    std::memcpy(&distance, at, 4);
    distance += by;
    std::memcpy(at, &distance, 4);
    return true;
}
bool OtherWayBack(WideGame& game) {
    const uint64_t back = reinterpret_cast<uint64_t>(game.image()) + game.At(WIDE_SITE_LAYER) + game.Site(WIDE_SITE_LAYER).length;
    std::vector<uint8_t> from(8), to(8);
    const uint64_t other = back - 1;
    std::memcpy(from.data(), &back, 8);
    std::memcpy(to.data(), &other, 8);
    return ReplaceIn(StubOf(game, WIDE_SITE_LAYER), from, to);
}
bool OtherInstructions(WideGame& game) {
    const uint8_t* const code = &game.original()[game.At(WIDE_SITE_LAYER)];
    const std::vector<uint8_t> from(code, code + game.Site(WIDE_SITE_LAYER).length);
    std::vector<uint8_t> to = from;
    to.back() ^= 8;
    return ReplaceIn(StubOf(game, WIDE_SITE_LAYER), from, to);
}

// ------------------------------------------------------ what a stub keeps for the game ---

struct Kept {
    GuestState state;
    uint64_t entered = 0; // rsp of the handler
};
// Runs a piece of code of the test with a hook at `site` bytes into it, or without one.
Kept RunHooked(const std::vector<uint8_t>& code, uint32_t site, uint8_t length, bool hooked, const std::function<void(uint8_t* stub)>& damage = {}) {
    constexpr size_t kCode = 4096;
    uint8_t* const pages = test_pages(2 * kCode, 1);
    REQUIRE(pages != nullptr);
    std::memset(pages, 0xcc, 2 * kCode);
    std::copy(code.begin(), code.end(), pages);
    if (hooked) {
        GuestHook hook{"test", site, length, {}, scene_look_at_stack};
        std::copy_n(code.begin() + site, length, hook.original);
        size_t bad;
        REQUIRE(guest_hooks_install(pages, kCode, 0, nullptr, &hook, 1, pages + kCode, kCode, &bad) == GUEST_HOOK_OK);
        if (damage) damage(pages + kCode);
    }
    Kept kept{};
    kept.state.rflags = 0x202;
    kept.state.rbx = 0x1111;
    kept.state.rbp = 0x2222;
    kept.state.rax = 0x3333;
    scene_seen_stack = 0;
    guest_code_run(&kept.state, pages, 0);
    kept.entered = scene_seen_stack;
    test_pages_free(pages, 2 * kCode);
    return kept;
}
// nop x5, then back to the test through the address guest_code_run left on the stack.
const std::vector<uint8_t> kPlain{0x90, 0x90, 0x90, 0x90, 0x90, 0xc3};
void LostRegister() {
    const Kept without = RunHooked(kPlain, 0, 5, false), with = RunHooked(kPlain, 0, 5, true);
    CHECK(!std::memcmp(&without.state, &with.state, offsetof(GuestState, xmm)) && with.entered);
    const Kept damaged = RunHooked(kPlain, 0, 5, true, [](uint8_t* stub) { REQUIRE(ReplaceIn(stub, {0x5d, 0x5b, 0x41, 0x5b}, {0x5b, 0x5d})); });
    CHECK(damaged.state.rbx == without.state.rbp && damaged.state.rbp == without.state.rbx && damaged.state.rax == without.state.rax);
}
void CrookedStack() {
    // Entered with the stack of a function just called and with one 8 bytes lower: push rax; nop x5; pop rax; ret.
    const std::vector<uint8_t> lower{0x50, 0x90, 0x90, 0x90, 0x90, 0x90, 0x58, 0xc3};
    const auto right = [](const Kept& kept) { return kept.entered % 16 == 8; }; // what a System V function finds
    CHECK(right(RunHooked(kPlain, 0, 5, true)) && right(RunHooked(lower, 1, 5, true)));
    const auto damage = [](uint8_t* stub) { REQUIRE(ReplaceIn(stub, {0x48, 0x83, 0xe4, 0xf0}, {0x90, 0x90, 0x90, 0x90})); };
    CHECK(right(RunHooked(kPlain, 0, 5, true, damage)) != right(RunHooked(lower, 1, 5, true, damage)));
}
// A stub writes below the stack, so a place whose code keeps something there cannot be hooked.
void RedZone() {
    // mov [rsp-8], rax; nop x5; mov rbx, [rsp-8]; ret
    const std::vector<uint8_t> keeps{0x48, 0x89, 0x44, 0x24, 0xf8, 0x90, 0x90, 0x90, 0x90, 0x90, 0x48, 0x8b, 0x5c, 0x24, 0xf8, 0xc3};
    CHECK(RunHooked(keeps, 5, 5, false).state.rbx == 0x3333);
    CHECK(RunHooked(keeps, 5, 5, true).state.rbx != 0x3333);
}
void DeadPlace() {
    const std::string boot = BootOf("CUSA19610-1.00");
    if (boot.empty()) {
        MissingImages(1, 1);
        return;
    }
    WideGame game(WideFormOf("CUSA19610-1.00"), &boot);
    constexpr uint32_t kFormer = 0x61da60; // a copy of the render thread's work the game never runs
    const CallGraph graph = GraphOf(game);
    CHECK(LiveRule(graph, game.At(WIDE_SITE_PASSES)).empty() && LiveRule(graph, kFormer).contains("nothing in the game calls it"));
}
// A function that is called, but only by one that nothing leads to.
void DeadCaller() {
    std::vector<uint8_t> code(0x100, 0xcc);
    const auto function = [&](uint32_t at, uint32_t calls) {
        const std::array<uint8_t, 4> frame{0x55, 0x48, 0x89, 0xe5};
        std::copy(frame.begin(), frame.end(), code.begin() + at);
        at += 4;
        if (calls) {
            const int32_t distance = int32_t(calls) - int32_t(at + 5);
            code[at] = 0xe8;
            std::memcpy(&code[at + 1], &distance, 4);
            at += 5;
        }
        code[at] = 0xc3;
    };
    constexpr uint64_t kBase = 0x10000000;
    function(0x00, 0x20); // the entry
    function(0x20, 0);
    function(0x40, 0x60); // nothing leads here
    function(0x60, 0);
    const CallGraph graph(code, kBase, {{0, 0xc0}}, 0);
    CHECK(LiveRule(graph, 0x24).empty() && LiveRule(graph, 0x64).contains("nothing in the game calls it"));
    const uint64_t kept = kBase + 0x40; // and with its address in the game's data it can run
    std::memcpy(&code[0xc8], &kept, 8);
    CHECK(LiveRule(CallGraph(code, kBase, {{0, 0xc0}}, 0), 0x64).empty());
}
// The sides stay covered from the start on, whatever is on the screen.
void NeverRecorded() {
    Detects(WIDE_NEVER_RECORDED, "nothing is told of the frame", [](WideGame& game) {
        REQUIRE(game.Install(kWide));
        return game.Record(true) < 0 ? Problems{"nothing is told of the frame"} : Problems{};
    });
}

// A cover worked out for the window instead of the picture in it, and one that reaches into the middle.
void MisplacedCover() {
    constexpr TsrSize target{3416, 1440}, window{5120, 1440};
    const float shape = float(target.width) / float(target.height);
    const TsrPicture::Area shown = TsrPicture::Fit(target.width, target.height, window.width, window.height);
    const auto cover = [&](float kept) { return TsrPicture::Cover(target.width, target.height, window.width, window.height, false, kept); };
    CHECK(PlacementRule(shape, shown, cover(TsrPicture::kOriginalShape)).empty());
    CHECK(PlacementRule(shape, shown, TsrPicture::OutsideOriginal({0, 0, window.width, window.height}, shape)).contains("the old picture shows"));
    CHECK(PlacementRule(shape, shown, cover(1.0f)).contains("the middle is covered"));
}
void Uncounted() {
    Detects(WIDE_NEVER_RECORDED, "the render passes are told as not run", [](WideGame& game) {
        REQUIRE(game.Install(kWide));
        game.Record(true);
        char text[WIDE_HOOK_TEXT];
        wide_view_hook_text(text, sizeof(text));
        return std::string_view(text).find("render passes not run") == std::string_view::npos ? Problems{}
                                                                                              : Problems{"the render passes are told as not run"};
    });
}

// Made-up images only: a real image's own code reads the file it queues.
void UncheckedReads() {
    for (const WideForm& form : kWideForms) {
        const int sound = Child("unchecked", form.build, "sound"), defective = Child("unchecked", form.build, "defect");
        const About about(Text("%s: ends with %d, unchecked with %d", form.build, sound, defective));
        CHECK(sound == kSurvived && defective == kProtected);
    }
}

constexpr Scenario kScenarios[] = {
    {861, "the queue of a pass read at the wrong place: the world is covered", [] { Detects(WIDE_WRONG_QUEUE, WorldRule, "covered"); }},
    {862, "a 16:9 viewport", [] { Detects(WIDE_VIEWPORT_169, WorldRule, "width of things"); }},
    {863, "a 16:9 scissor", [] { Detects(WIDE_SCISSOR_169, WorldRule, "black sides"); }},
    {864, "the camera goes on past the end of the scenery", [] { Detects(WIDE_CAMERA_LIMIT_169, WorldRule, "empty edges"); }},
    {865, "a picture stretched across", [] { Detects(WIDE_STRETCHED, BackdropRule, "stretched"); }},
    {866, "the interface bent with the picture", [] { Detects(WIDE_HUD_STRETCHED, InterfaceRule, "gauge changed"); }},
    {867, "everything zoomed", [] { Detects(WIDE_ZOOM_ALL, TitleRule, "logo changed"); }},
    {868, "a subtitle cut off", [] { Detects(WIDE_HUD_ZOOMED, InterfaceRule, "cut off"); }},
    {869, "a marker beside its unit", [] { Detects(WIDE_HUD_ZOOMED, MarkerRule, "marker beside its unit"); }},
    {870, "markers hidden at the sides", [] { Detects(WIDE_MARKERS_169, MarkerRule, "marker hidden"); }},
    {871, "a fade that ends at 16:9", [] { Detects(WIDE_FADE_169, FadeRule, "fade ends early"); }},
    {872, "the city's dark frame at 16:9", [] { Detects(WIDE_FRAME_169, VignetteRule, "a dark line in the picture"); }},
    {873, "session 084: the title enlarged until it fills the width", [] { Detects(WIDE_PICTURE_ZOOM_084, TitleRule, "cut at the top and bottom"); }},
    {874, "a picture enlarged by 1.36", [] { Detects(WIDE_PICTURE_ZOOM_136, TitleRule, "cut at the top and bottom", kWidest); }},
    {875, "an earlier picture left beside a page", [] { Detects(WIDE_NEVER_COVERED, BackdropRule, "old picture beside it"); }},
    {876, "a hook one byte too far", [] { Detects(WIDE_WRONG_PLACE, "other code changed", [](WideGame& game) { return PlacesRule(game, kWide); }); }},
    {877, "16:9 Original changed", [] { Detects(WIDE_CHANGES_169, "a layer is changed", [](WideGame& game) { return OriginalRule(game); }); }},
    {880, "another bad pointer in the same hook is not session 083", [] { Crashes(kCrashes[2]); }},
    {884, "the opacity of a layer read from the next field", [] { Detects(WIDE_OPACITY_OF_NEIGHBOUR, BackdropRule, "covered"); }},
    {885, "a cover beside the picture, and one into its middle", MisplacedCover},
    {886, "hooks left at the first size after a change of resolution",
     [] { Detects(WIDE_OLD_SHAPE, "the first fade ends early", [](WideGame& game) { return SessionRule(game); }); }},
    {887, "a hook that never runs shows in what the hooks tell", Uncounted},
    {888, "a hook in a function only a dead one calls", DeadCaller},
    {891, "session 083: an element of a neighbouring keyframe taken for the sprite file", [] { Crashes(kCrashes[0]); }},
    {892, "the first fade before the game has passes", [] { Crashes(kCrashes[1]); }},
    {914, "without the checks a released file faults the hook where it was read", UncheckedReads},
    {915, "a picture cropped through its texture coordinates", [] { Detects(WIDE_UV_CROP, BackdropRule, "the picture's source changed"); }},
    {916, "a screen copy that cuts the top and bottom of the scene", [] { Detects(WIDE_COPY_CROP, FadeRule, "copy of the scene is cut"); }},
    {893, "a scene after an empty frame that is still covered", [] { Detects(WIDE_KEEPS_FIRST_FRAME, FirstFrameRule, "covered"); }},
    {894, "a hook in a function nothing calls", DeadPlace},
    {895, "frames that are never taken up", NeverRecorded},
    {896, "two stubs in one place: too little room for each", [] { DetectsDamage("two stubs overlap", [](WideGame& game) { return OtherJump(game, -0x40); }); }},
    {897, "a stub outside its room", [] { DetectsDamage("a jump out of the stubs", [](WideGame& game) { return OtherJump(game, 0x10000); }); }},
    {898, "a way back into the replaced code", [] { DetectsDamage("it does not go back behind the replaced code", OtherWayBack); }},
    {899, "replaced instructions that are not the game's", [] { DetectsDamage("the replaced instructions are not the game's", OtherInstructions); }},
    {900, "registers restored in the wrong order", LostRegister},
    {901, "a handler entered with a crooked stack", CrookedStack},
    {902, "a hook where the code keeps something below its stack", RedZone},
    {903, "a picture moved up: its top is cut off", [] { Detects(WIDE_PICTURE_CUT_TOP, FramingRule, "not at its place: top line"); }},
    {904, "a picture moved down: its bottom is cut off", [] { Detects(WIDE_PICTURE_CUT_BOTTOM, FramingRule, "not at its place: bottom line"); }},
    {905, "the characters made smaller to fit", [] { Detects(WIDE_PICTURE_SHRUNK, FramingRule, "shrunk"); }},
    {906, "a flat layer widened twice", [] { Detects(WIDE_FLAT_TWICE, TitleRule, "veil not at the edges"); }},
    {941, "a black panel over the 16:9 part with the scene still beside it", [] { Detects(WIDE_PANEL_OPEN, SceneChangeRule, "the scene is seen beside the panel"); }},
    {942, "lights and bands over a scene that end where 16:9 does", [] { Detects(WIDE_LIGHT_169, SceneChangeRule, "dark band: a hard edge in the scene"); }},
    {943, "a light from the side resized around the middle", [] { Detects(WIDE_LIGHT_FROM_MIDDLE, SceneChangeRule, "light from the left: a hard edge in the scene"); }},
    {907, "session 084 against the reference picture", [] { Detects(WIDE_PICTURE_ZOOM_084, FramingRule, "not at its place: top line"); }},
    {908, "another vertical field of view", [] { Detects(WIDE_VERTICAL_FOV, WorldRule, "height of things"); }},
    {909, "the camera moved closer", [] { Detects(WIDE_CAMERA_MOVED, WorldRule, "height of things"); }},
    {910, "a wider picture that only stretches the 16:9 view", [] { Detects(WIDE_PRESENTER_STRETCH, WorldRule, "nothing more at the sides"); }},
    {911, "something beside an unknown title's picture instead of black", [] { Detects(WIDE_NEVER_COVERED, TitleRule, "no black beside the picture"); }},
};

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    char path[MAX_PATH];
    program = GetModuleFileNameA(nullptr, path, MAX_PATH) ? path : argv[0];
#else
    program = argv[0];
#endif
    if (argc == 5 && std::string_view(argv[1]) == "--child") {
        return RunChild(argv[2], argv[3], argv[4]);
    }
    return RunAnnounced<kScenarios>("ultrawide scenes, counterproofs", argc, argv);
}
