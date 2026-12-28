// Report 13S-MQVR5U, the draws: what the renderer does with a program the driver refuses inside a draw, what a frame costs
// with and without the defect, in counts, and what the log and the bug report say about it.
#include "bugreports06_report.h"

#include "video_core/renderer_opengl/gl_post_plan.h"

namespace {

using OpenGL::DrawWatch;
using OpenGL::render_stats;

// ------------------------------------------------------------- the report ---

void TestIdentity() {
    const auto report = ReportOf(kReportedStart + kReportedPicture + kX4029);
    CHECK(report.fields.at("gpu") == "NVIDIA GeForce RTX 4070 Ti SUPER");
    CHECK(report.log_text.find("X4029") != std::string::npos);
}
void TestReportedBuild() {
    CHECK(ReportOf(kReportedStart).log_text.find("game build CUSA19610 1.00 USA") != std::string::npos);
    CHECK(ImageFile(kBuilds[0].key).parent_path().filename() == "CUSA19610-1.00");
    if (const auto* shader = lab06::Reported()) CHECK(shader->hash == kReported && shader->jumps_back);
}
void TestReportedRenderer() { CHECK(Reported().renderer == "Direct3D 11 via ANGLE"); }
void TestReportedCard() { CHECK(Reported().gpu == "NVIDIA GeForce RTX 4070 Ti SUPER"); }
void TestReportedDriver() { CHECK(Reported().driver.starts_with("32.0.16.2124")); }
void TestReportedAngle() { CHECK(Reported().driver == "32.0.16.2124 (ANGLE 2.1.25748)"); }
void TestReportedModel() {
    // ps_5_0, as the log says: the profile the offline compiler of these tests is asked for.
    CHECK(kReportedStart.find("vs_5_0 ps_5_0") != std::string::npos);
    if (!kDirect3D) return NoDirect3D();
    CHECK(CompileHlsl("float4 main() : SV_Target { return 1; }").compiled);
}
void TestReportedPicture() { CHECK(Reported().render_resolution.starts_with("3840x2160")); }
void TestReportedWindow() {
    OpenGL::RenderStats stats;
    OpenGL::CountFrame(stats, 16'000);
    CHECK(OpenGL::TotalsText(stats, "Direct3D 11", 3840, 2160, 1920, 1080).find("picture 3840x2160, window 1920x1080") != std::string::npos);
}
/// The renderer as 0.1.0 was: its text, and every draw sent whatever the driver answered.
struct OldFrame {
    u64 compilations = 0, refused = 0, drawn = 0;
};
OldFrame DrawAs010(u32 draws) {
    AngleGame game;
    angle.as_in_010 = true;
    const Scene scene = WithLoop();
    game.Draw({&scene}); // makes the program and asks for the first draw
    OldFrame out{.compilations = angle.compilations, .refused = angle.refused};
    for (u32 i = 1; i < draws; ++i) out.drawn += AngleCompiles();
    out.compilations = angle.compilations;
    out.refused = angle.refused;
    return out;
}
void TestSequence() {
    AngleGame game;
    angle.as_in_010 = true;
    const Scene scene = WithLoop();
    CHECK(game.Draw({&scene}) == 0);
    CHECK(angle.compilations == 3 && render_stats.refused == game.before.refused + 1 && render_stats.failed_programs == game.before.failed);
    if (!kDirect3D) return NoDirect3D();
    for (const Flags flags : {Flags::Default, Flags::SkipValidation, Flags::SkipOptimization}) {
        CHECK(Direct3DCompiles(AsIn010(Recompile(ConstantBound().code).text), flags).message.find("X4029") != std::string::npos);
    }
}
void TestThirtySixFailures() { CHECK(DrawAs010(36).refused == 36); }
void TestHundredAndEight() { CHECK(DrawAs010(36).compilations == 108); }
void TestInitialOrDynamic() {
    AngleGame game;
    angle.as_in_010 = true;
    const Scene scene = WithLoop();
    game.Draw({&scene});
    CHECK(render_stats.failed_programs == game.before.failed && render_stats.refused == game.before.refused + 1); // linked, then refused
}
void TestExitIsNoCrash() {
    const std::string ending = "Exit Game: host exit scheduled\nExit Game: closing the window\n";
    const auto report = ReportOf(kReportedStart + kX4029 + ending);
    CHECK(report.log_text.find("closing the window") != std::string::npos);
    CHECK(report.log_text.find("CRASH") == std::string::npos);
}
void TestBlamesTheRightShader() {
    AngleGame game;
    angle.as_in_010 = true;
    const Scene good(1), bad = WithLoop(2);
    const std::string log = LogOf([&] { game.Draw({&good, &bad}, 2); });
    CHECK(Count(log, "was refused although its program linked") == 1);
    CHECK(log.find("ps 0x10090002 ") != std::string::npos && log.find("ps 0x9ce0001 permutation") == std::string::npos);
}

// ------------------------------------------------------------- compilation, seen by the renderer ---

void TestLinkFailure() {
    AngleGame game;
    angle.links = false;
    const Scene scene(1);
    CHECK(game.Draw({&scene}, 20) == 0);
    CHECK(render_stats.failed_programs == game.before.failed + 1); // asked once, never again
    CHECK(angle.compilations == 0 && angle.source_uploads <= 2);
}
void TestDynamicFailure() {
    AngleGame game;
    // Accepted for the first target, refused for the format of the second.
    static GLenum accepted;
    accepted = 0;
    angle.refuses = [](const std::string&, const std::vector<GLenum>& formats) {
        if (!accepted) accepted = formats.at(0);
        return formats.at(0) != accepted;
    };
    const Scene first(1);
    Scene second(1);
    second.target = Target(64, 64, 12, 7); // half floats
    CHECK(game.Draw({&first}) == 1);
    CHECK(game.Draw({&second}) == 0);
    CHECK(game.Draw({&first}, 5) == 5);
}

// ------------------------------------------------------------- cache ---

void TestFirstUse() {
    AngleGame game;
    const Scene scene = WithLoop();
    CHECK(game.Draw({&scene}) == 1);
    CHECK(render_stats.programs == game.before.programs + 1 && angle.compilations == 1);
}
void TestSecondUse() {
    AngleGame game;
    const Scene scene = WithLoop();
    CHECK(game.Draw({&scene}) + game.Draw({&scene}) == 2);
    CHECK(render_stats.programs == game.before.programs + 1 && angle.compilations == 1);
}
template <u32 draws> void TestSameProgram() {
    AngleGame game;
    const Scene scene = WithLoop();
    CHECK(game.Draw({&scene}, draws) == draws);
    CHECK(angle.compilations == 1 && render_stats.programs == game.before.programs + 1 && angle.source_uploads == 2);
    CHECK(render_stats.refused == game.before.refused && angle.sent == draws);
}
void TestAlternatingPrograms() {
    AngleGame game;
    const Scene one = WithLoop(1), two = WithLoop(2, SimpleLoop());
    CHECK(game.Draw({&one, &two}, 100) == 200);
    CHECK(angle.compilations == 2 && render_stats.programs == game.before.programs + 2);
}
void TestAlternatingVariants() {
    AngleGame game;
    const Scene one = WithLoop();
    Scene two = WithLoop();
    two.target = Target(64, 64, 12, 7);
    CHECK(game.Draw({&one, &two}, 100) == 200);
    CHECK(angle.compilations == 2);
}
void TestOtherTargets() {
    AngleGame game;
    const Scene one = WithLoop();
    Scene two = WithLoop();
    two.target = Target(64, 64);
    CHECK(game.Draw({&one, &two}, 50) == 100);
    CHECK(angle.compilations == 1); // another picture of the same format is no other variant
}
struct Format {
    GLenum internal_format;
};
struct Attached {
    const Format* format;
};
const Format kColour{GL_RGBA8}, kHalfFloat{GL_RGBA16F}, kDepth{GL_DEPTH_COMPONENT32F};
u64 KeyOf(std::vector<const Attached*> colors, const Attached* depth = nullptr) { return OpenGL::TargetsKey(colors, depth); }
void TestAttachments() {
    const Attached colour{&kColour}, depth{&kDepth};
    std::set<u64> keys{KeyOf({&colour, nullptr}), KeyOf({nullptr, &colour}), KeyOf({&colour, &colour}), KeyOf({&colour, nullptr}, &depth), KeyOf({nullptr, nullptr}, &depth)};
    CHECK(keys.size() == 5);
    CHECK(KeyOf({&colour, nullptr}) == KeyOf({&colour, nullptr}));
}
void TestFormats() {
    const Attached colour{&kColour}, half{&kHalfFloat};
    CHECK(KeyOf({&colour}) != KeyOf({&half}));
    DrawWatch watch;
    CHECK(Through(watch, 10, true, 1, KeyOf({&half})).refused == 10);
    CHECK(Through(watch, 10, false, 1, KeyOf({&colour})).checks == 1 && watch.Variants() == 2);
}
void TestBlend() {
    AngleGame game;
    static u32 enabled;
    enabled = 0;
    gl::Enablei = [](GLenum what, GLuint) { enabled += what == GL_BLEND; };
    const Scene plain = WithLoop();
    Scene blended = WithLoop();
    blended.adjust = [](AmdGpu::Regs& regs) { regs.blend_control[0].enable = 1; };
    CHECK(game.Draw({&plain, &blended}, 10) == 20);
    CHECK(enabled > 0 && angle.compilations == 1); // blending is state of the draw, not another variant
}
void TestFramebufferChange() {
    AngleGame game;
    std::vector<Scene> scenes;
    for (int i = 0; i < 6; ++i) {
        scenes.push_back(WithLoop());
        scenes.back().target = Target(64, 64);
    }
    size_t drawn = 0;
    for (const Scene& scene : scenes) drawn += game.Draw({&scene}, 10);
    CHECK(drawn == 60 && angle.compilations == 1);
}
void TestResolutionChange() {
    AngleGame game;
    size_t drawn = 0;
    for (const auto& [width, height] : {std::pair{64u, 64u}, {128u, 64u}, {256u, 144u}, {512u, 288u}}) {
        Scene scene = WithLoop();
        scene.target = Target(width, height);
        drawn += game.Draw({&scene}, 5);
    }
    CHECK(drawn == 20 && angle.compilations == 1);
}
/// A refusal is reported once and counted always; the draw is sent all the same, for the driver may take it next time.
void TestRepeatedFailure() {
    AngleGame game;
    angle.refuses = [](const std::string&, const std::vector<GLenum>&) { return true; };
    const Scene scene = WithLoop();
    const std::string log = LogOf([&] { CHECK(game.Draw({&scene}, 60) == 0); });
    CHECK(angle.sent == 60 && render_stats.refused == game.before.refused + 60 && render_stats.submitted == game.before.submitted + 60);
    CHECK(Count(log, "was refused although its program linked") == 1);
}
void TestOneVariantFails() {
    DrawWatch watch;
    CHECK(Through(watch, 50, true, 1, 1).refused == 50);
    CHECK(Through(watch, 50, false, 1, 2).checks == 1 && Through(watch, 50, false, 2, 1).checks == 1);
    CHECK(watch.Before(1, 1) && watch.Current().refusals == 50); // the refused one is still that, and only that one
}
void TestTransientFailure() {
    DrawWatch watch;
    CHECK(Through(watch, 1, true).refused == 1);
    const auto after = Through(watch, 10, false);
    CHECK(after.sent == 10 && after.drawn == 10 && after.checks == 1);
}
void TestPermanentFailure() {
    DrawWatch watch;
    const auto run = Through(watch, 40'000, true);
    CHECK(run.sent == 40'000 && run.checks == 40'000 && watch.Current().refusals == 40'000); // it is never given up
    CHECK(watch.Variants() == 1);
}
void TestLimitedRecovery() {
    DrawWatch watch;
    Through(watch, 500, true);
    const auto after = Through(watch, 1000, false);
    CHECK(after.drawn == 1000 && after.checks == 1 && watch.Current().refusals == 0); // from the very first draw the driver takes
}
void TestRecoveryEnds() {
    AngleGame game;
    static bool refuse;
    refuse = true;
    angle.refuses = [](const std::string&, const std::vector<GLenum>&) { return refuse; };
    const Scene scene = WithLoop();
    const std::string log = LogOf([&] {
        CHECK(game.Draw({&scene}) == 0);
        refuse = false;
        CHECK(game.Draw({&scene}, 200) == 200);
    });
    CHECK(render_stats.recovered == game.before.recovered + 1 && angle.compilations == 4);
    CHECK(Count(log, "is drawn after 1 refusals") == 1);
}
void TestNoContamination() {
    AngleGame game;
    angle.as_in_010 = true;
    const Scene good = Scene(5), bad = WithLoop(6);
    CHECK(game.Draw({&good, &bad}, 60) == 60);
    CHECK(render_stats.refused > game.before.refused);
}
/// The renderer's caches end with it, and the next one starts from nothing, though the driver hands out the same names.
void TestClearedCaches() {
    {
        AngleGame game;
        angle.links = false;
        const Scene unlinked = WithLoop(3);
        CHECK(game.Draw({&unlinked}, 5) == 0 && render_stats.failed_programs == game.before.failed + 1); // kept as failed
        angle.links = true;
        angle.refuses = [](const std::string&, const std::vector<GLenum>& formats) { return formats.at(0) != GL_RGBA8; };
        const Painted picture(0xFF102030);
        const Scene good = WithLoop(1), textured = Textured(picture, 2);
        Scene refused = WithLoop(1);
        refused.target = Target(64, 64, 12, 7);
        CHECK(game.Draw({&good, &textured, &refused}, 4) == 8);
        CHECK(render_stats.refused == game.before.refused + 4 && angle.alive["program"].size() == 3 && angle.alive["shader"].empty());
        CHECK(!angle.alive["texture"].empty() && !angle.alive["framebuffer"].empty() && !angle.alive["sampler"].empty());
    }
    CHECK(Alive() == 0); // programs, textures, samplers and framebuffers
    AngleGame game;
    const Scene unlinked = WithLoop(3), good = WithLoop(1);
    Scene refused = WithLoop(1);
    refused.target = Target(64, 64, 12, 7);
    const std::string log = LogOf([&] { CHECK(game.Draw({&unlinked, &good, &refused}, 4) == 12); }); // no failure and no refusal is remembered
    CHECK(render_stats.programs == game.before.programs + 3 && render_stats.failed_programs == game.before.failed);
    CHECK(render_stats.refused == game.before.refused && render_stats.recovered == game.before.recovered && log.find("refus") == std::string::npos);
}
void TestNewContext() {
    for (int i = 0; i < 2; ++i) {
        AngleGame game;
        const Scene scene = WithLoop();
        CHECK(game.Draw({&scene}, 3) == 3 && angle.compilations == 1);
        CHECK(render_stats.programs == game.before.programs + 1);
    }
}
void TestInvalidation() {
    DrawWatch watch;
    Through(watch, 5, false);
    watch.Recheck();
    CHECK(Through(watch, 5, false).checks == 1);
    u64 checks = 0;
    for (int i = 0; i < 100; ++i) {
        watch.Recheck();
        checks += Through(watch, 5, false).checks;
    }
    CHECK(checks < DrawWatch::MostRechecks); // errors that never stop cost a limited number of questions
}
void TestRelease() {
    static u32 deleted;
    deleted = 0;
    {
        AngleGame game;
        gl::DeleteProgram = [](GLuint) { ++deleted; };
        const Scene one = WithLoop(1), two = WithLoop(2, SimpleLoop());
        game.Draw({&one, &two});
    }
    CHECK(deleted == 2);
}
void TestConcurrentTotals() {
    // The render thread writes the totals while the window's thread may read them.
    OpenGL::RenderStats stats;
    std::thread writer([&] { for (int i = 0; i < 200'000; ++i) stats.draws.Add(); });
    u64 last = 0;
    bool grows = true;
    while (last < 200'000) {
        const u64 now = stats.draws;
        grows &= now >= last;
        last = now;
    }
    writer.join();
    CHECK(grows && stats.draws == 200'000);
}
void TestBoundedGrowth() {
    AngleGame game;
    const Scene one = WithLoop(1), two = WithLoop(2, SimpleLoop());
    game.Draw({&one, &two}, 300);
    CHECK(angle.compiled.size() == 2 && render_stats.programs == game.before.programs + 2);
    DrawWatch watch;
    Through(watch, 5000, true, 1);
    Through(watch, 5000, false, 2);
    CHECK(watch.Variants() == 2);
}

// ------------------------------------------------------------- frames, in counts ---

template <Passes (*passes)()> void TestFrames() {
    AngleGame game;
    auto all = passes();
    CHECK(all.Frame(game, 20) == all.scenes.size() * 20);
    CHECK(angle.refused == 0 && angle.compilations <= all.scenes.size());
}
Passes GameplayPasses() { return Gameplay(); }
Passes RemembrancePasses() { return Gameplay(20); }
Passes DestructionPasses() {
    auto out = Gameplay(30);
    for (u64 i = 0; i < 6; ++i) out.scenes.push_back(WithLoop(40 + i, SimpleLoop()));
    return out;
}
Passes AnalysisPasses() {
    auto out = Menu();
    out.scenes.push_back(WithLoop(50, NoProvableEnd()));
    return out;
}
void TestMenuToGameplay() {
    AngleGame game;
    auto menu = Menu(), play = Gameplay();
    menu.Frame(game, 5);
    const u64 compiled = angle.compilations;
    play.Frame(game, 1);
    const u64 entering = angle.compilations - compiled;
    play.Frame(game, 10);
    CHECK(entering == 2 && angle.compilations == compiled + entering); // compiled on arrival, never again
}
void TestBackToMenu() {
    AngleGame game;
    auto menu = Menu(), play = Gameplay();
    menu.Frame(game);
    play.Frame(game);
    const u64 compiled = angle.compilations, programs = render_stats.programs;
    CHECK(menu.Frame(game, 5) == 15 && play.Frame(game, 5) == 30);
    CHECK(angle.compilations == compiled && render_stats.programs == programs);
}
void TestManyDraws() {
    AngleGame game;
    const Scene scene = WithLoop();
    CHECK(game.Draw({&scene}, 2000) == 2000);
    CHECK(angle.errors_asked < 40); // the driver is asked about errors when a variant is new, not at every draw
}
/// Each draw samples its own picture, through the texture cache, and no program is built for it.
void TestTextureChanges() {
    AngleGame game;
    const Painted red(0xFF0000FF), green(0xFF00FF00);
    const Scene one = Textured(red), two = Textured(green);
    for (int i = 0; i < 25; ++i) {
        for (const auto& [scene, colour] : {std::pair{&one, 0xFF0000FFu}, {&two, 0xFF00FF00u}}) {
            const auto draws = game.Record(*scene);
            REQUIRE(draws.size() == 1);
            CHECK(angle.texels[draws[0].textures.at(kFirstPicture)] == colour);
        }
    }
    CHECK(render_stats.programs == game.before.programs + 1 && angle.compilations == 1);
    CHECK(render_stats.uploads == game.before.uploads + 4); // each scene's picture and target, once

    // Two textures in one program, the second through a pointer, and then the other way round.
    const auto both = [&](const Painted& first, const Painted& second) {
        Scene scene = Textured(first, 9);
        Assembler a;
        a.Put(0xC0000000 | 3 << 22 | 16 << 15 | 6 << 9 | 1 << 8).Put(0xBF8C0000); // s_load_dwordx8 s[16:23], s[12:13]
        a.VMov(8, kHalf).VMov(9, kHalf).Sample(0, 8).Put(0xF0800F00).Put(2u << 21 | 4u << 16 | 4u << 8 | 8);
        scene.pixel_shader = WriteShader(a.Put(3u << 25 | 4u << 9 | V(0)).Out(0, 1, 2, 3).Code(), 0x10090009);
        static const AmdGpu::Image* other;
        auto* image = GuestMemory::Take<AmdGpu::Image>(1);
        *image = second.sharp;
        other = image;
        scene.adjust = [](AmdGpu::Regs& regs) { std::memcpy(regs.ps_program.user_data.data() + 12, &other, sizeof(other)); };
        const auto draws = game.Record(scene);
        REQUIRE(draws.size() == 1);
        return std::pair{angle.texels[draws[0].textures.at(kFirstPicture)], angle.texels[draws[0].textures.at(kFirstPicture + 1)]};
    };
    CHECK((both(red, green) == std::pair{0xFF0000FFu, 0xFF00FF00u}));
    const u64 programs = render_stats.programs;
    CHECK((both(green, red) == std::pair{0xFF00FF00u, 0xFF0000FFu}));
    CHECK(render_stats.programs == programs && angle.compilations == 2);

    // Two programs in turn.
    const Scene three(1), four(2);
    game.Draw({&three, &four});
    const u64 switches = render_stats.program_switches, compiled = angle.compilations;
    game.Draw({&three, &four}, 50);
    CHECK(render_stats.program_switches - switches <= 100 && angle.compilations == compiled);
}
void TestTargetChanges() {
    AngleGame game;
    const Scene one = WithLoop();
    Scene two = WithLoop(), three = WithLoop();
    two.target = Target(64, 64);
    three.target = Target(64, 64, 12, 7);
    CHECK(game.Draw({&one, &two, &three}, 40) == 120 && angle.compilations == 2);
}
void TestWarm() {
    AngleGame game;
    auto play = Gameplay();
    play.Frame(game, 2);
    const u64 programs = render_stats.programs, stages = render_stats.stages, compiled = angle.compilations, sources = angle.source_uploads;
    play.Frame(game, 20);
    CHECK(render_stats.programs == programs && render_stats.stages == stages && angle.compilations == compiled && angle.source_uploads == sources);
}
void TestCold() {
    AngleGame game;
    auto play = Gameplay();
    play.Frame(game);
    CHECK(render_stats.programs == game.before.programs + 5 && angle.compilations == 5); // five different shaders, once each
}
void TestClock() {
    // 460 ms is what a refused draw of the reported shader cost, three compilations, measured with the real compiler.
    constexpr double kCompilation = 0.46 / 3;
    const auto before = DrawAs010(120);
    AngleGame game;
    const Scene scene = WithLoop();
    CHECK(game.Draw({&scene}, 120) == 120);
    const double then = double(before.compilations) * kCompilation, now = double(angle.compilations) * kCompilation;
    std::printf("note: a filter pass in 120 frames, simulated: %.0f s of compilation as in 0.1.0, %.2f s now; no frame rate was measured\n", then, now);
    CHECK(now * 100 < then);
}
void TestCompilationsBeforeAfter() {
    const auto before = DrawAs010(120);
    AngleGame game;
    const Scene scene = WithLoop();
    CHECK(game.Draw({&scene}, 120) == 120);
    std::printf("note: 120 draws of a filter pass: %llu compilations and %llu drawn as in 0.1.0, %llu and 120 now\n",
                static_cast<unsigned long long>(before.compilations), static_cast<unsigned long long>(before.drawn), static_cast<unsigned long long>(angle.compilations));
    CHECK(before.compilations == 360 && before.drawn == 0 && angle.compilations == 1);
}
void TestRedundantWork() {
    AngleGame game;
    const Scene scene = WithLoop();
    game.Draw({&scene}, 2);
    const u64 switches = render_stats.program_switches;
    game.Draw({&scene}, 100);
    CHECK(render_stats.program_switches - switches <= 1);
}
void TestUploads() {
    AngleGame game;
    auto play = Gameplay();
    play.Frame(game, 2);
    const u64 uploads = render_stats.uploads;
    play.Frame(game, 10);
    CHECK(render_stats.uploads == uploads);
}
void TestReadbacks() {
    AngleGame game;
    auto play = Gameplay();
    play.Frame(game, 10);
    CHECK(render_stats.readbacks == game.before.readbacks);
}
void TestWaits() {
    AngleGame game;
    static u32 finishes;
    finishes = 0;
    auto play = Gameplay();
    play.Frame(game, 2);
    gl::Finish = [] { ++finishes; };
    const u64 waits = render_stats.fence_waits;
    for (const Scene& scene : play.scenes) game.Draw({&scene}, 20);
    CHECK(render_stats.fence_waits == waits && finishes == 0);
}
void TestStableMemory() {
    AngleGame game;
    auto play = Gameplay();
    play.Frame(game, 3);
    const auto objects = gl_driver.next;
    play.Frame(game, 30);
    CHECK(gl_driver.next == objects); // no texture, program, buffer or framebuffer more
}
void TestSamePicture() {
    // The watch and the counters change no draw: the same calls with the same data, as desktop OpenGL without them.
    const auto record = [](bool gles) {
        AngleGame game("CUSA19610", "01.00", gles);
        const Scene scene = WithLoop();
        return game.game.Draw(scene);
    };
    const auto es = record(true), desktop = record(false);
    REQUIRE(es.size() == 1 && desktop.size() == 1);
    CHECK(es[0].count == desktop[0].count && es[0].instances == desktop[0].instances && es[0].mode == desktop[0].mode);
}

void TestAnisotropy() {
    AngleGame game;
    Scene scene(1, std::vector<FetchInput>(4), true);
    const auto words = Descriptors();
    std::memcpy(&scene.image, words.data(), sizeof(scene.image));
    scene.image.width = scene.image.height = 63;
    scene.image.pitch = 63;
    scene.image.tiling_index = u32(AmdGpu::TileMode::DisplayLinearAligned);
    scene.image.base_address = GuestMemory::Address(GuestMemory::Take<u8>(64 * 64 * 4, 64 * 1024)) >> 8;
    scene.sampler.max_aniso.Assign(AmdGpu::AnisoRatio::Sixteen);
    scene.sampler.xy_min_filter.Assign(AmdGpu::Filter::AnisoLinear);
    CHECK(game.Draw({&scene}, 10) == 10 && angle.compilations == 1);
    float most = 0;
    for (const auto& [sampler, values] : gl_driver.sampler_floats) {
        for (const auto& [what, value] : values) most = what == GL_TEXTURE_MAX_ANISOTROPY ? std::max(most, value) : most;
    }
    CHECK(most == 16.0f);
}
void TestPresentation() {
    // A flip asks the driver for one error; the window's size and its rate reach no variant.
    AngleGame game;
    const Scene scene = WithLoop();
    game.Draw({&scene});
    const u64 asked = angle.errors_asked;
    for (int i = 0; i < 30; ++i) game.Flip();
    CHECK(angle.errors_asked - asked == 30);
    CHECK(game.Draw({&scene}, 10) == 10 && angle.compilations == 1);
    const auto smaller = OpenGL::PlanPicture(true, true, true, 3840, 2160, 1920, 1080), larger = OpenGL::PlanPicture(true, true, true, 1920, 1080, 3840, 2160);
    CHECK(smaller.width == 3840 && !smaller.fsr && larger.fsr && larger.width == 3840);
}

// ------------------------------------------------------------- diagnosis ---

void TestNvidia() {
    const auto found = tsr::ReadLogDiagnostics(Device("ANGLE (NVIDIA, NVIDIA GeForce GTX 1060 (0x00001C03) Direct3D11 vs_5_0 ps_5_0, D3D11-31.0.15.4601)"));
    CHECK(found.gpu == "NVIDIA GeForce GTX 1060" && found.driver == "31.0.15.4601 (ANGLE 2.1.25748)");
}
void TestAmd() {
    const auto found = tsr::ReadLogDiagnostics(Device("ANGLE (AMD, AMD Radeon(TM) RX 7900 XTX (0x0000744C) Direct3D11 vs_5_0 ps_5_0, D3D11-32.0.11037.4004)"));
    CHECK(found.gpu == "AMD Radeon(TM) RX 7900 XTX" && found.driver.starts_with("32.0.11037.4004"));
}
void TestIntel() {
    const auto found = tsr::ReadLogDiagnostics(Device("ANGLE (Intel, Intel(R) Iris(R) Xe Graphics (0x00009A49) Direct3D11 vs_5_0 ps_5_0, D3D11-31.0.101.5186)"));
    CHECK(found.gpu == "Intel(R) Iris(R) Xe Graphics" && found.driver.starts_with("31.0.101.5186"));
}
void TestNoDriver() {
    const auto found = tsr::ReadLogDiagnostics(Device("ANGLE (NVIDIA, NVIDIA GeForce GTX 1060 (0x00001C03) Direct3D11 vs_5_0 ps_5_0)"));
    CHECK(found.gpu == "NVIDIA GeForce GTX 1060" && found.driver == "ANGLE 2.1.25748");
}
void TestVulkanLine() {
    const auto found = tsr::ReadLogDiagnostics("Renderer: selected vulkan, active Vulkan\nGPU: Vulkan device NVIDIA GeForce RTX 4070 (NVIDIA 566.36)\n");
    CHECK(found.gpu == "NVIDIA GeForce RTX 4070" && found.driver == "NVIDIA 566.36" && found.renderer == "Vulkan");
}
void TestOpenGlLine() {
    const auto found = tsr::ReadLogDiagnostics("Renderer: selected opengl, active OpenGL\nOpenGL: vendor AMD, renderer AMD Radeon 780M, version 4.6 (Core Profile) Mesa 24.2, GLSL 4.60\n");
    CHECK(found.gpu == "AMD Radeon 780M" && found.driver == "4.6 (Core Profile) Mesa 24.2");
}
std::string RefusalLog(u32 draws) {
    AngleGame game;
    angle.as_in_010 = true;
    const Scene scene = WithLoop();
    return LogOf([&] {
        game.Draw({&scene}, draws);
        for (u32 i = 0; i < 2; ++i) game.Flip();
        OpenGL::LogRenderTotals();
    });
}
void TestX4029InReport() {
    const auto report = ReportOf(kReportedStart + kX4029 + RefusalLog(3));
    CHECK(report.log_text.find("error X4029") != std::string::npos && report.log_text.find("was refused although its program linked") != std::string::npos);
}
void TestAnotherError() {
    const auto report = ReportOf(kReportedStart + "error X4000: use of potentially uninitialized variable\n" + RefusalLog(3));
    CHECK(report.log_text.find("X4000") != std::string::npos && report.log_text.find("X4029") == std::string::npos);
    CHECK(report.log_text.find("GL error 0x502") != std::string::npos);
}
void TestDedupe() {
    const auto few = RefusalLog(3), many = RefusalLog(900);
    CHECK(Count(few, "was refused although") == 1 && Count(many, "was refused although") == 1);
    CHECK(Count(many, "\n") <= Count(few, "\n") + 1);
}
void TestVariantIdentity() {
    const auto log = RefusalLog(1);
    CHECK(log.find("variant 1, ") != std::string::npos && log.find("targets ") != std::string::npos && log.find("64x64") != std::string::npos);
}
void TestStageIdentity() {
    const auto log = RefusalLog(1);
    CHECK(log.find("vs 0x5ce0001 permutation 0") != std::string::npos && log.find("ps 0x10090001 permutation 0") != std::string::npos);
}
void TestAttempts() {
    const auto log = RefusalLog(50);
    CHECK(log.find("refused by the driver in") != std::string::npos && log.find(" errors of unknown origin") != std::string::npos);
    CHECK(log.find("CPU time, not GPU time") != std::string::npos);
    CHECK(OpenGL::TotalsAreDue(600) && OpenGL::TotalsAreDue(2400) && !OpenGL::TotalsAreDue(601) && !OpenGL::TotalsAreDue(1200));
}
void TestLargeLog() {
    const auto report = ReportOf(kReportedStart + LongLog(2 * 1024 * 1024) + RefusalLog(3));
    CHECK(report.log_text.size() <= tsr::kMostLogBytes && report.log_text.size() > 256 * 1024);
}
void TestPrivacy() {
    tsr::PrivateFacts secrets;
    secrets.user_names = {"somebody"};
    secrets.profile_folders = {"C:\\Users\\somebody"};
    const auto report = ReportOf(kReportedStart + "C:\\Users\\somebody\\AppData\\fakepath(255,1-16): " + kX4029 + RefusalLog(2), secrets);
    CHECK(report.log_text.find("somebody") == std::string::npos && report.log_text.find("X4029") != std::string::npos);
    const auto log = RefusalLog(2);
    CHECK(log.find("do{") == std::string::npos && log.find("#version") == std::string::npos); // no shader text
}
void TestEssentials() {
    const auto report = ReportOf(kReportedStart + kReportedPicture + LongLog(3 * 1024 * 1024) + RefusalLog(3));
    CHECK(report.log_text.find("RTX 4070 Ti SUPER") != std::string::npos);
    CHECK(report.log_text.find("totals after") != std::string::npos && report.log_text.find("ps 0x10090001") != std::string::npos);
    CHECK(report.fields.at("gpu") == "NVIDIA GeForce RTX 4070 Ti SUPER" && report.fields.at("driver") == "32.0.16.2124 (ANGLE 2.1.25748)");
}

constexpr fixture::Scenario kScenarios[] = {
    {1, "the report's identity", TestIdentity},
    {2, "CUSA19610 1.00", TestReportedBuild},
    {3, "Direct3D 11 via ANGLE", TestReportedRenderer},
    {4, "RTX 4070 Ti SUPER", TestReportedCard},
    {5, "its driver", TestReportedDriver},
    {6, "ANGLE's version", TestReportedAngle},
    {7, "the shader model", TestReportedModel},
    {8, "a 4K picture", TestReportedPicture},
    {9, "a window of another size", TestReportedWindow},
    {10, "X4029, three times in one draw", TestSequence},
    {11, "36 failures inside draws", TestThirtySixFailures},
    {12, "108 messages", TestHundredAndEight},
    {13, "a link that succeeds and a draw that fails", TestInitialOrDynamic},
    {14, "a session the player closed", TestExitIsNoCrash},
    {15, "the shader at fault, not the first one", TestBlamesTheRightShader},
    {83, "a program that does not link", TestLinkFailure},
    {84, "a program refused later, for other targets", TestDynamicFailure},
    {91, "first use", TestFirstUse},
    {92, "second use", TestSecondUse},
    {93, "one program, 100 draws", TestSameProgram<100>},
    {94, "one program, 10000 draws", TestSameProgram<10000>},
    {95, "two programs in turn", TestAlternatingPrograms},
    {96, "two variants in turn", TestAlternatingVariants},
    {97, "other render targets", TestOtherTargets},
    {98, "other attachments", TestAttachments},
    {99, "other formats", TestFormats},
    {100, "state that is no part of a variant", TestBlend},
    {101, "other framebuffers", TestFramebufferChange},
    {102, "other resolutions", TestResolutionChange},
    {103, "a variant refused again and again", TestRepeatedFailure},
    {104, "one refused variant among good ones", TestOneVariantFails},
    {105, "a failure that passes", TestTransientFailure},
    {106, "a failure that stays", TestPermanentFailure},
    {107, "recovery after a long wait", TestLimitedRecovery},
    {108, "recovery happens once", TestRecoveryEnds},
    {109, "a refused program leaves others alone", TestNoContamination},
    {110, "the caches are cleared with the renderer", TestClearedCaches},
    {111, "a new context", TestNewContext},
    {112, "invalidation", TestInvalidation},
    {113, "programs are released", TestRelease},
    {114, "totals read from another thread", TestConcurrentTotals},
    {115, "no growth without end", TestBoundedGrowth},
    {116, "menu frames", TestFrames<Menu>},
    {117, "gameplay frames", TestFrames<GameplayPasses>},
    {118, "from the menu into the game", TestMenuToGameplay},
    {119, "back to the menu", TestBackToMenu},
    {120, "Remembrance, simulated", TestFrames<RemembrancePasses>},
    {121, "Destruction, simulated", TestFrames<DestructionPasses>},
    {122, "Analysis, simulated", TestFrames<AnalysisPasses>},
    {123, "many draws", TestManyDraws},
    {124, "frequent changes of texture and of program", TestTextureChanges},
    {125, "frequent changes of target", TestTargetChanges},
    {126, "a warm cache", TestWarm},
    {127, "a cold cache", TestCold},
    {128, "the cost of recompiling on a simulated clock", TestClock},
    {129, "compilations before and after", TestCompilationsBeforeAfter},
    {130, "redundant program changes", TestRedundantWork},
    {131, "avoidable uploads", TestUploads},
    {132, "readbacks", TestReadbacks},
    {133, "waits", TestWaits},
    {134, "stable memory", TestStableMemory},
    {135, "the same draws as desktop OpenGL", TestSamePicture},
    {159, "texture filtering", TestAnisotropy},
    {160, "flips, window sizes and scaling", TestPresentation},
    {161, "NVIDIA via ANGLE", TestNvidia},
    {162, "AMD via ANGLE", TestAmd},
    {163, "Intel via ANGLE", TestIntel},
    {164, "no driver version", TestNoDriver},
    {165, "Vulkan", TestVulkanLine},
    {166, "OpenGL", TestOpenGlLine},
    {167, "X4029 in the report", TestX4029InReport},
    {168, "another compiler error", TestAnotherError},
    {169, "one line for each variant", TestDedupe},
    {170, "the variant's identity", TestVariantIdentity},
    {171, "the stages' identity", TestStageIdentity},
    {172, "totals of the attempts", TestAttempts},
    {173, "a log larger than a report", TestLargeLog},
    {174, "privacy", TestPrivacy},
    {175, "the essentials of a long log", TestEssentials},
};

} // namespace

int main(int argc, char** argv) { return fixture::RunAnnounced<kScenarios>("draws of report 13S-MQVR5U", argc, argv); }
