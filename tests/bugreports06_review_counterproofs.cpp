// Report 13S-MQVR5U, the counterproofs of the review: each check first passes over the port's own work, then must fail with
// one defect put into the driver, the text or the watch.
#include "bugreports06_filter.h"
#include "bugreports06_link.h"
#include "bugreports06_report.h"

#include "video_core/renderer_opengl/gl_state.h"

namespace {

using OpenGL::DrawWatch;
using OpenGL::render_stats;

const std::string kRefused = "was refused although its program linked";

/// Draws the renderer sent and a defect then drops, as if it had never sent them. For the AngleGame made last.
bool (*drops)();
void Drop(bool (*when)()) {
    static void (*usual)(GLenum, GLint, GLsizei, GLsizei);
    usual = +gl::DrawArraysInstanced;
    drops = when;
    gl::DrawArraysInstanced = [](GLenum mode, GLint first, GLsizei count, GLsizei instances) {
        if (!drops()) usual(mode, first, count, instances);
    };
}
bool Never() { return false; }
bool RefusesHalfFloats(const std::string&, const std::vector<GLenum>& formats) { return formats.at(0) == GL_RGBA16F; }
Scene HalfFloats(Scene scene) {
    scene.target = Target(64, 64, 12, 7);
    return scene;
}

// ------------------------------------------------------------- who is blamed ---

/// Nobody is blamed for an error that was there before the draw. `blind`: the renderer does not look before drawing.
bool BlamesNobody(bool blind) {
    AngleGame game;
    if (blind) {
        gl::GetError = []() -> GLenum {
            if (angle.sent == 0 || angle.errors.empty()) return GL_NO_ERROR;
            const GLenum error = angle.errors.front();
            angle.errors.erase(angle.errors.begin());
            return error;
        };
    }
    const Scene scene = WithLoop();
    Raise(GL_INVALID_OPERATION);
    const std::string log = LogOf([&] { game.Draw({&scene}, 5); });
    return render_stats.refused == game.before.refused && log.find(kRefused) == std::string::npos;
}
void TestEarlierErrorBlamed() { CHECK(BlamesNobody(false)); CHECK(!BlamesNobody(true)); }

/// Every draw of the good program is in the picture beside a refused one.
bool GoodProgramDrawn(bool (*when)()) {
    AngleGame game;
    angle.as_in_010 = true;
    Drop(when);
    const Scene good(1), bad = WithLoop(2);
    return game.Draw({&bad, &good}, 30) == 30;
}
void TestBlockedForAnother() {
    CHECK(GoodProgramDrawn(Never));
    CHECK(!GoodProgramDrawn([] { return angle.refused > 0; }));
}
/// Every draw of the variant the driver takes is in the picture beside its refused sister.
bool GoodVariantDrawn(bool (*when)()) {
    AngleGame game;
    angle.refuses = RefusesHalfFloats;
    Drop(when);
    const Scene good = WithLoop(1), bad = HalfFloats(WithLoop(1));
    return game.Draw({&bad, &good}, 30) == 30;
}
void TestAllVariantsBlocked() {
    CHECK(GoodVariantDrawn(Never));
    CHECK(!GoodVariantDrawn([] { return angle.refused > 0 && angle.fragments[gl_driver.program].find("do{") != std::string::npos; }));
}
std::set<GLuint> blocked;
/// What one session refused is drawn in the next, where the driver takes it.
bool DrawnInTheNextSession(bool (*when)()) {
    blocked.clear();
    {
        AngleGame game;
        angle.as_in_010 = true;
        const Scene scene = WithLoop();
        game.Draw({&scene}, 5);
        if (angle.refused) blocked.insert(gl_driver.program);
    }
    AngleGame game;
    Drop(when);
    const Scene scene = WithLoop();
    return game.Draw({&scene}, 5) == 5;
}
void TestBlockAcrossContexts() {
    CHECK(DrawnInTheNextSession(Never) && blocked.size() == 1);
    CHECK(!DrawnInTheNextSession([] { return blocked.contains(gl_driver.program); }));
}
/// A program with the name of one that is gone starts without its refusals.
bool StartsClean(DrawWatch& watch) {
    return watch.Before(1, 1) && watch.After(false) == DrawWatch::Outcome::Accepted;
}
void TestErrorOfDestroyedProgram() {
    DrawWatch old, fresh;
    Through(old, 5, true);
    CHECK(StartsClean(fresh));
    CHECK(!StartsClean(old));
}
/// What the renderer says it sent is what the driver got.
bool NothingDropped(bool (*when)()) {
    AngleGame game;
    Drop(when);
    const Scene scene = WithLoop();
    game.Draw({&scene}, 40);
    return render_stats.submitted - game.before.submitted == angle.sent;
}
void TestValidDrawDropped() {
    static u32 turn;
    turn = 0;
    CHECK(NothingDropped(Never));
    CHECK(!NothingDropped([] { return ++turn % 10 == 0; }));
}

// ------------------------------------------------------------- the 127 samples ---

/// Where the values of the loop's phis are set for the next turn, in the order of the phis: the counter, then the sums.
std::string WithoutUpdate(const std::string& text, size_t index) {
    size_t at = text.find("\nphi", text.find("break;", text.find("do{")));
    for (; index > 0 && at != std::string::npos; --index) at = text.find("\nphi", at + 1);
    REQUIRE(at != std::string::npos && at < text.find("}while("));
    return std::string(text).erase(at, text.find('\n', at + 1) - at);
}
template <typename Spoil> void DetectsInFilter(Spoil spoil) {
    const std::string text = FilterText();
    if (text.empty()) return;
    const auto samples = DifferentSamples();
    CHECK(FiltersExactly(text, samples, Varied));
    const std::string spoilt = spoil(text);
    CHECK(spoilt != text && !FiltersExactly(spoilt, samples, Varied));
}
void TestOneSampleLess() { DetectsInFilter([](const std::string& text) { return Replaced(text, "int(0x7eu)", "int(0x7du)"); }); }
void TestOneSampleMore() { DetectsInFilter([](const std::string& text) { return Replaced(text, "int(0x7eu)", "int(0x7fu)"); }); }
void TestFrozenCoordinates() { DetectsInFilter([](const std::string& text) { return Replaced(text, "*0x10u", "*0x0u"); }); }
void TestFrozenSum() {
    for (const size_t sum : {1, 2, 3, 4}) DetectsInFilter([&](const std::string& text) { return WithoutUpdate(text, sum); });
}
void TestFrozenCounter() {
    DetectsInFilter([](const std::string& text) {
        const std::string spoilt = WithoutUpdate(text, 0);
        CHECK(Take(spoilt, ConstantsOf(DifferentSamples()), 0.5f, 0.5f, Varied).outcome.endless);
        return spoilt;
    });
}
void TestInvertedBreak() {
    DetectsInFilter([](const std::string& text) {
        const size_t at = text.rfind("if(", text.find(")break;"));
        REQUIRE(at != std::string::npos);
        return std::string(text).insert(at + 3, "!");
    });
}
void TestOriginalDefect() {
    DetectsInFilter([](const std::string& text) {
        CHECK(Take(AsIn010(text), ConstantsOf(DifferentSamples()), 0.5f, 0.5f, Varied).outcome.endless);
        return AsIn010(text);
    });
}

// ------------------------------------------------------------- caches and textures ---

/// Nothing of a session is left in the driver after it.
bool LeavesNothing(bool keeps_programs) {
    {
        AngleGame game;
        if (keeps_programs) gl::DeleteProgram = [](GLuint) {};
        const Scene one = WithLoop(1), two = WithLoop(2, SimpleLoop());
        game.Draw({&one, &two}, 3);
        REQUIRE(angle.alive["program"].size() == 2);
    }
    return Alive() == 0;
}
void TestCacheNotCleared() { CHECK(LeavesNothing(false)); CHECK(!LeavesNothing(true)); }

/// The port's watch without its limit.
struct EndlessWatch {
    std::map<std::pair<u32, u64>, u32> seen;
    bool Before(u32 program, u64 targets) { return seen.try_emplace({program, targets}).second; }
    DrawWatch::Outcome After(bool) { return DrawWatch::Outcome::Accepted; }
    size_t Variants() const { return seen.size(); }
};
template <typename Watch> bool HasLimit() {
    Watch watch;
    u64 drawn = 0;
    for (u32 program = 1; program <= 10'000; ++program) drawn += Through(watch, 1, false, program).drawn;
    REQUIRE(drawn == 10'000);
    return watch.Variants() <= DrawWatch::MostVariants;
}
void TestGrowthWithoutLimit() { CHECK(HasLimit<DrawWatch>()); CHECK(!HasLimit<EndlessWatch>()); }

/// Only a refused operation may be about a shader, and even then the log does not say that it is.
bool NeedsEvidence(bool (*classify)(u32)) {
    for (const u32 error : {0x500u, 0x501u, 0x505u, 0x506u, 0x507u}) {
        if (classify(error)) return false;
    }
    return classify(0x502);
}
void TestBlameWithoutEvidence() {
    CHECK(NeedsEvidence([](u32 error) { return OpenGL::CanBeTheProgram(error); }));
    CHECK(!NeedsEvidence([](u32) { return true; }));
    AngleGame game;
    angle.as_in_010 = true;
    const Scene scene = WithLoop();
    const std::string log = LogOf([&] { game.Draw({&scene}); });
    CHECK(Count(log, "the driver does not say whether its shaders or its state caused it") == 1);
}
bool NamesCardAndDriver(const std::string& log) {
    const auto report = ReportOf(log);
    const auto gpu = report.fields.find("gpu"), driver = report.fields.find("driver");
    return gpu != report.fields.end() && gpu->second.find("RTX 4070 Ti SUPER") != std::string::npos && driver != report.fields.end() &&
           driver->second.find("32.0.16.2124") != std::string::npos;
}
void TestNoIdentity() {
    const size_t at = kReportedStart.find("Direct3D 11: vendor");
    REQUIRE(at != std::string::npos);
    CHECK(NamesCardAndDriver(kReportedStart + kX4029));
    CHECK(!NamesCardAndDriver(std::string(kReportedStart).erase(at, kReportedStart.find('\n', at) + 1 - at) + kX4029));
}
/// A shader is right when the compiler takes it and its picture is the expected one.
bool Approved(const std::string& text) {
    const auto outcome = Run(text, Descriptors());
    return GlslangAccepts(text) && !outcome.endless && Near(outcome.outputs.at("frag0"), TextureLoopByHand(126));
}
void TestWrongPicture() {
    const std::string text = Recompile(TextureLoop(126, true), Descriptors()).text;
    const std::string wrong = Replaced(text, "frag0[0]=", "frag0[1]=");
    CHECK(Approved(text));
    CHECK(GlslangAccepts(wrong) && !Approved(wrong)); // it compiles, and that is not enough
}
/// A program whose stages do not fit is never drawn with.
bool RefusesBadLink(bool ignored) {
    AngleGame game;
    static bool ignore;
    ignore = ignored;
    gl::GetProgramiv = [](GLuint program, GLenum what, GLint* out) {
        const std::string other = Replaced(gl_driver.vertex_sources[program], "out vec4 tsr_p0", "out ivec4 tsr_p0");
        *out = what == GL_INFO_LOG_LENGTH ? 0 : ignore || LinkProblems(other, angle.fragments[program]).empty();
    };
    Scene scene(1);
    scene.pixel_shader = WriteShader(ReadsParameters({0}), 0x10090001);
    scene.adjust = [](AmdGpu::Regs& regs) { regs.num_interp = 1; };
    game.Draw({&scene}, 5);
    return angle.sent == 0 && render_stats.failed_programs == game.before.failed + 1;
}
void TestIgnoredLink() { CHECK(RefusesBadLink(false)); CHECK(!RefusesBadLink(true)); }

/// A texture with the name of a deleted one is bound again.
bool BindsTheNewTexture(bool trusts_names) {
    AngleGame game; // for its driver
    angle.reuse_textures = true;
    OpenGL::GlState state(true);
    GLuint name = 0, again = 0;
    gl::GenTextures(1, &name);
    state.BindTexture(kFirstPicture, GL_TEXTURE_2D, name);
    REQUIRE(gl_driver.bound_textures.at(kFirstPicture) == name);
    if (!trusts_names) state.ForgetTextures();
    gl::DeleteTextures(1, &name);
    gl::GenTextures(1, &again);
    REQUIRE(again == name);
    state.BindTexture(kFirstPicture, GL_TEXTURE_2D, again);
    return gl_driver.bound_textures.contains(kFirstPicture);
}
void TestOldBinding() { CHECK(BindsTheNewTexture(false)); CHECK(!BindsTheNewTexture(true)); }

/// A healthy program is compiled once. `lost`: the driver's cache loses it after each draw.
bool CompiledOnce(bool lost) {
    AngleGame game;
    if (lost) {
        Drop([] {
            angle.compiled.clear();
            return false;
        });
    }
    const Scene scene = WithLoop();
    return game.Draw({&scene}, 50) == 50 && angle.compilations == 1;
}
void TestCompiledInEveryDraw() { CHECK(CompiledOnce(false)); CHECK(!CompiledOnce(true)); }

/// With desktop OpenGL an error stays for whoever asks for it; the renderer does not take it away.
bool LeavesTheError(bool takes) {
    AngleGame game("CUSA19610", "01.00", false);
    if (takes) {
        Drop([] {
            gl::GetError();
            return false;
        });
    }
    const Scene scene = WithLoop();
    Raise(GL_INVALID_ENUM);
    game.Draw({&scene}, 5);
    game.Flip();
    return angle.errors == std::vector<GLenum>{GL_INVALID_ENUM};
}
void TestErrorOfAnother() { CHECK(LeavesTheError(false)); CHECK(!LeavesTheError(true)); }

/// Frames are counted where the game shows them, never from simulated draws.
bool DrawsAreNoFrames(bool confuses) {
    AngleGame game;
    if (confuses) {
        Drop([] {
            OpenGL::CountFrame(render_stats, 10);
            return false;
        });
    }
    const Scene scene = WithLoop();
    const u64 frames = render_stats.frames;
    game.Draw({&scene}, 100);
    return render_stats.frames == frames;
}
void TestSimulatedFrames() {
    CHECK(DrawsAreNoFrames(false));
    CHECK(!DrawsAreNoFrames(true));
    const std::string totals = OpenGL::TotalsText(render_stats, "Direct3D 11", 3840, 2160, 1920, 1080);
    CHECK(totals.find("CPU time, not GPU time") != std::string::npos && totals.find("FPS") == std::string::npos);
}

constexpr fixture::Scenario kScenarios[] = {
    {276, "an earlier error blamed on the last draw", TestEarlierErrorBlamed},
    {277, "a valid program blocked for another's error", TestBlockedForAnother},
    {278, "every variant blocked for one", TestAllVariantsBlocked},
    {279, "a block that outlives its context", TestBlockAcrossContexts},
    {280, "the refusals of a destroyed program", TestErrorOfDestroyedProgram},
    {281, "a valid draw dropped", TestValidDrawDropped},
    {282, "126 samples", TestOneSampleLess},
    {283, "128 samples", TestOneSampleMore},
    {284, "coordinates that do not move", TestFrozenCoordinates},
    {285, "a sum that does not grow", TestFrozenSum},
    {286, "a counter that does not count", TestFrozenCounter},
    {287, "an inverted break in the real loop", TestInvertedBreak},
    {288, "the emitter's original defect in the real shader", TestOriginalDefect},
    {291, "a cache that is not cleared", TestCacheNotCleared},
    {292, "growth without a limit", TestGrowthWithoutLimit},
    {293, "a shader blamed without evidence", TestBlameWithoutEvidence},
    {294, "no card and no driver in the report", TestNoIdentity},
    {295, "a shader accepted with a wrong picture", TestWrongPicture},
    {296, "a link failure ignored", TestIgnoredLink},
    {297, "the binding of a destroyed texture", TestOldBinding},
    {298, "a compilation in every healthy draw", TestCompiledInEveryDraw},
    {299, "an error taken from another mechanism", TestErrorOfAnother},
    {300, "simulated draws counted as frames", TestSimulatedFrames},
};

} // namespace

int main(int argc, char** argv) { return fixture::RunAnnounced<kScenarios>("counterproofs of the review of report 13S-MQVR5U", argc, argv); }
