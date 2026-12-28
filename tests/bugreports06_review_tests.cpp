// Report 13S-MQVR5U, the review: who is blamed for a driver's error, what a session keeps and forgets, the 127 samples of the
// reported pass one by one, harder loops, and what the log says of all that.
#include "bugreports06_filter.h"
#include "bugreports06_link.h"
#include "bugreports06_report.h"

#include "shader_recompiler/ir/basic_block.h"

namespace {

using OpenGL::DrawWatch;
using OpenGL::render_stats;

const std::string kUnknown = "from an unknown earlier call", kRefused = "was refused although its program linked";

/// The same scene into a picture of half floats.
Scene HalfFloats(Scene scene) {
    scene.target = Target(64, 64, 12, 7);
    return scene;
}
bool RefusesHalfFloats(const std::string&, const std::vector<GLenum>& formats) { return formats.at(0) == GL_RGBA16F; }

// ------------------------------------------------------------- links ---

/// A pixel shader that reads the first and the last of the parameters its vertex shader writes.
Scene Linking(u64 id) {
    Scene scene(id);
    scene.pixel_shader = WriteShader(ReadsParameters({0, 2}), 0x10090000 + id);
    scene.adjust = [](AmdGpu::Regs& regs) {
        regs.num_interp = 3;
        for (u32 i = 0; i < 3; ++i) regs.ps_inputs[i].input_offset = i;
    };
    return scene;
}
using Spoil = std::string (*)(const std::string&);
Spoil spoil_vertex;
/// The renderer over a driver that links by the rules of the language, with `spoil` done to the vertex stage it is given.
template <typename Check> void LinkedByTheRules(bool gles, Spoil spoil, Check check) {
    AngleGame game("CUSA19610", "01.00", gles);
    spoil_vertex = spoil;
    gl::GetProgramiv = [](GLuint program, GLenum what, GLint* out) {
        *out = what == GL_INFO_LOG_LENGTH ? 0 : LinkProblems(spoil_vertex(gl_driver.vertex_sources[program]), angle.fragments[program]).empty();
    };
    const Scene scene = Linking(1), plain(2);
    const size_t drawn = game.Draw({&scene}, 5);
    const u64 failed = render_stats.failed_programs - game.before.failed;
    check(drawn, failed);
    spoil_vertex = [](const std::string& text) { return text; };
    CHECK(game.Draw({&plain}, 5) == 5); // one program that cannot link takes no other with it
}
std::string Untouched(const std::string& text) { return text; }
void TestValidLink() {
    for (const bool gles : {true, false}) {
        LinkedByTheRules(gles, Untouched, [](size_t drawn, u64 failed) {
            CHECK(drawn == 5 && failed == 0);
            REQUIRE(!angle.fragments.empty());
            const auto& [program, fragment] = *angle.fragments.begin();
            const std::string vertex = gl_driver.vertex_sources[program];
            CHECK(InterfaceOf(fragment).in.contains("tsr_p0") && InterfaceOf(fragment).in.contains("tsr_p2"));
            CHECK(GlslangLinks(vertex, fragment));
        });
    }
}
void RefusesTheLink(bool gles, Spoil spoil) {
    LinkedByTheRules(gles, spoil, [](size_t drawn, u64 failed) { CHECK(drawn == 0 && failed == 1 && angle.sent == 0); });
}
void TestOtherType() {
    for (const bool gles : {true, false}) RefusesTheLink(gles, [](const std::string& text) { return Replaced(text, "out vec4 tsr_p2", "out ivec4 tsr_p2"); });
}
void TestMissingVarying() {
    for (const bool gles : {true, false}) RefusesTheLink(gles, [](const std::string& text) { return Replaced(text, "out vec4 tsr_p2", "vec4 tsr_p2"); });
}
/// GLSL ES compares the precision of a uniform of both stages; desktop GLSL gives precision no meaning.
void TestOtherPrecision() {
    const auto lower = [](const std::string& text) { return Replaced(text, "uniform highp usampler2D tsr_ring", "uniform mediump usampler2D tsr_ring"); };
    const auto constants = [](Assembler a) { return a.Put(0xC2000000 | SUM << 15 | 6 << 9 | 1 << 8).Return(SUM).Code(); }; // s_buffer_load_dword
    const auto pixels = Recompile(constants({}), Descriptors());
    const std::string fragment = pixels.text;
    REQUIRE(InterfaceOf(fragment).uniforms.contains("tsr_ring"));
    const auto same = LinkProblems(fragment, fragment), other = LinkProblems(lower(fragment), fragment);
    CHECK(same.empty() && other.size() == 1 && other[0].find("two precisions") != std::string::npos);
    const auto desktop = Recompile(constants({}), Descriptors(), {.target = lab06::Target::Desktop330}).text;
    CHECK(desktop.find("highp") == std::string::npos && LinkProblems(desktop, desktop).empty());
    LinkedByTheRules(true, Untouched, [](size_t drawn, u64 failed) { CHECK(drawn == 5 && failed == 0); });
}

// ------------------------------------------------------------- what a session keeps ---

void TestProgramsCleared() {
    std::set<GLuint> made;
    {
        AngleGame game;
        auto play = Gameplay();
        play.Frame(game, 3);
        made = angle.alive["program"];
        CHECK(made.size() == 5 && render_stats.programs_found > game.before.found);
    }
    CHECK(angle.alive["program"].empty()); // every one of them
    AngleGame game;
    auto play = Gameplay();
    CHECK(play.Frame(game) == play.scenes.size());
    CHECK(render_stats.programs == game.before.programs + 5 && angle.compilations == 5);
}
void TestFailuresCleared() {
    const auto session = [](bool links) {
        AngleGame game;
        angle.links = links;
        const Scene scene = WithLoop(1), again = WithLoop(1);
        const size_t drawn = game.Draw({&scene, &again}, 10);
        return std::pair{drawn, u64(render_stats.failed_programs - game.before.failed)};
    };
    CHECK((session(false) == std::pair{size_t(0), u64(1)}));
    CHECK((session(true) == std::pair{size_t(20), u64(0)}));
    CHECK((session(false) == std::pair{size_t(0), u64(1)})); // nor is a success remembered
}
void TestContextsInARow() {
    for (int i = 0; i < 5; ++i) {
        {
            AngleGame game;
            auto play = Gameplay();
            CHECK(play.Frame(game, 4) == play.scenes.size() * 4 && angle.compilations == 5);
        }
        CHECK(Alive() == 0);
    }
}
/// The same program name in two sessions: another shader, and the first one's refusals are not the second's.
void TestProgramNameReused() {
    GLuint first = 0;
    {
        AngleGame game;
        angle.as_in_010 = true;
        const Scene bad = WithLoop(1);
        CHECK(game.Draw({&bad}, 10) == 0);
        first = gl_driver.program;
    }
    AngleGame game;
    const Scene good = WithLoop(2, SimpleLoop());
    const std::string log = LogOf([&] { CHECK(game.Draw({&good}, 10) == 10); });
    CHECK(gl_driver.program == first && render_stats.recovered == game.before.recovered && log.find("refus") == std::string::npos);
}

// ------------------------------------------------------------- textures and samplers ---

GlDraw Only(AngleGame& game, const Scene& scene) {
    const auto draws = game.Record(scene);
    REQUIRE(draws.size() == 1);
    return draws[0];
}
u32 Shown(const GlDraw& draw) { return angle.texels[draw.textures.at(kFirstPicture)]; }

/// The game writes another picture where the first one was.
void TestTextureRewritten() {
    AngleGame game;
    Painted picture(0xFF0000FF);
    const Scene scene = Textured(picture);
    CHECK(Shown(Only(game, scene)) == 0xFF0000FF);
    const u64 programs = render_stats.programs;
    for (const u32 colour : {0xFF00FF00u, 0xFFFF0000u}) {
        game.game.rasterizer->InvalidateMemory(picture.Address(), Painted::kBytes, false);
        picture.Paint(colour);
        game.Flip();
        CHECK(Shown(Only(game, scene)) == colour);
    }
    CHECK(render_stats.programs == programs && angle.compilations == 1);
}
void TestTextureFormat() {
    AngleGame game;
    const Painted bytes(0xFF0000FF, 10), tens(0xC00003FF, 9);
    const Scene one = Textured(bytes), two = Textured(tens);
    for (int i = 0; i < 10; ++i) {
        const auto first = Only(game, one), second = Only(game, two);
        CHECK(gl_driver.texture_formats[first.textures.at(kFirstPicture)] == GL_RGBA8 && gl_driver.texture_formats[second.textures.at(kFirstPicture)] == GL_RGB10_A2);
    }
    CHECK(angle.refused == 0);
    CHECK(render_stats.uploads == game.before.uploads + 4); // each scene's picture and target, once
}
void TestSamplerChange() {
    AngleGame game;
    const Painted picture(0xFF0000FF);
    Scene sharp = Textured(picture), smooth = Textured(picture);
    smooth.sampler.xy_mag_filter.Assign(AmdGpu::Filter::Bilinear);
    smooth.sampler.clamp_x.Assign(AmdGpu::ClampMode::ClampLastTexel);
    for (int i = 0; i < 10; ++i) {
        const auto first = Only(game, sharp), second = Only(game, smooth);
        const auto &one = gl_driver.sampler_ints[first.samplers.at(kFirstPicture)], &two = gl_driver.sampler_ints[second.samplers.at(kFirstPicture)];
        CHECK(one.at(GL_TEXTURE_MAG_FILTER) == GL_NEAREST && two.at(GL_TEXTURE_MAG_FILTER) == GL_LINEAR);
        CHECK(one.at(GL_TEXTURE_WRAP_S) == GL_REPEAT && two.at(GL_TEXTURE_WRAP_S) == GL_CLAMP_TO_EDGE);
        CHECK(first.textures.at(kFirstPicture) == second.textures.at(kFirstPicture));
    }
    CHECK(render_stats.programs == game.before.programs + 1 && angle.compilations == 1);
}
/// A deleted texture's name comes back for a new one, which must be bound again.
void TestTextureRecreated() {
    AngleGame game;
    angle.reuse_textures = true;
    Painted picture(0xFF0000FF);
    const Scene scene = Textured(picture);
    const GLuint name = Only(game, scene).textures.at(kFirstPicture);
    for (const u32 colour : {0xFF00FF00u, 0xFFFF0000u, 0xFF00FFFFu}) {
        game.game.rasterizer->UnmapMemory(picture.Address(), Painted::kBytes);
        game.Flip();
        CHECK(!angle.alive["texture"].contains(name));
        picture.Paint(colour);
        const auto draw = Only(game, scene);
        CHECK(draw.textures.at(kFirstPicture) == name && Shown(draw) == colour);
    }
    CHECK(render_stats.programs == game.before.programs + 1 && angle.compilations == 1);
}

// ------------------------------------------------------------- who is blamed ---

std::string LineOf(const std::string& log, const std::string& part) {
    const size_t at = log.find(part);
    if (at == std::string::npos) return {};
    const size_t start = log.rfind('\n', at) + 1;
    return log.substr(start, log.find('\n', at) - start);
}
/// What the log says of `work` over a good scene, with every draw of it in the picture.
template <typename Work> std::string Blameless(Work work) {
    AngleGame game;
    const std::string log = LogOf([&] { work(game); });
    CHECK(render_stats.refused == game.before.refused && log.find(kRefused) == std::string::npos);
    CHECK(render_stats.unexplained == game.before.unexplained + 1 && Count(log, kUnknown) == 1);
    CHECK(LineOf(log, kUnknown).find("ps 0x") == std::string::npos);
    return log;
}
void TestErrorBeforeDraw() {
    const auto log = Blameless([](AngleGame& game) {
        const Scene scene = WithLoop();
        Raise(GL_INVALID_OPERATION); // the very error a refused program gives
        CHECK(game.Draw({&scene}, 10) == 10);
    });
    CHECK(log.find("0x502 (invalid operation)") != std::string::npos);
}
/// What the log says of a draw that fails with an error no shader can cause; the next draws are in the picture.
std::string NotTheShader(GLenum error) {
    AngleGame game;
    static GLenum given;
    given = error;
    angle.fails = [] { return std::exchange(given, GLenum(GL_NO_ERROR)); };
    const Scene scene = WithLoop();
    const std::string log = LogOf([&] { CHECK(game.Draw({&scene}, 10) == 9); });
    CHECK(render_stats.refused == game.before.refused + 1 && render_stats.recovered == game.before.recovered + 1);
    CHECK(Count(log, "this error is not about its shaders") == 1 && log.find("whether its shaders") == std::string::npos);
    return log;
}
void TestFramebufferError() { CHECK(NotTheShader(GL_INVALID_FRAMEBUFFER_OPERATION).find("0x506 (incomplete framebuffer)") != std::string::npos); }
void TestTextureError() {
    const auto log = Blameless([](AngleGame& game) {
        const Painted picture(0xFF0000FF);
        const Scene scene = Textured(picture);
        angle.upload_error = GL_INVALID_VALUE;
        CHECK(game.Draw({&scene}, 10) == 10);
    });
    CHECK(log.find("0x501 (invalid value)") != std::string::npos);
}
void TestMemoryError() {
    CHECK(NotTheShader(GL_OUT_OF_MEMORY).find("0x505 (out of memory)") != std::string::npos);
    const auto log = Blameless([](AngleGame& game) { // from an upload, the draw itself is fine
        const Painted picture(0xFF0000FF);
        const Scene scene = Textured(picture);
        angle.upload_error = GL_OUT_OF_MEMORY;
        CHECK(game.Draw({&scene}, 10) == 10);
    });
    CHECK(log.find("0x505 (out of memory)") != std::string::npos);
}
void TestTwoShaders() {
    AngleGame game;
    static u64 turn;
    turn = 0;
    angle.fails = []() -> GLenum { return turn++ % 2 ? GL_OUT_OF_MEMORY : GL_INVALID_OPERATION; };
    const Scene one = WithLoop(1), two = WithLoop(2, SimpleLoop());
    const std::string log = LogOf([&] { game.Draw({&one, &two}); });
    CHECK(Count(log, kRefused) == 2);
    CHECK(LineOf(log, "ps 0x10090001 ").find("GL error 0x502") != std::string::npos);
    CHECK(LineOf(log, "ps 0x10090002 ").find("GL error 0x505") != std::string::npos);
}
void TestTenShaders() {
    AngleGame game;
    std::vector<Scene> scenes;
    for (u64 i = 0; i < 10; ++i) scenes.push_back(WithLoop(1 + i, i % 2 ? SimpleLoop() : ConstantBound()));
    angle.fails = []() -> GLenum {
        const u64 place = (angle.sent - 1) % 10;
        return place == 3 || place == 6 ? GL_INVALID_OPERATION : GL_NO_ERROR;
    };
    size_t drawn = 0;
    const std::string log = LogOf([&] {
        for (int frame = 0; frame < 5; ++frame) {
            for (const Scene& scene : scenes) drawn += game.Draw({&scene});
            game.Flip();
        }
    });
    CHECK(drawn == 40 && render_stats.refused == game.before.refused + 10 && Count(log, kRefused) == 2);
    CHECK(LineOf(log, "ps 0x10090004 ").find("variant 4,") != std::string::npos && LineOf(log, "ps 0x10090007 ").find("variant 7,") != std::string::npos);
}
void TestRefusedThenValid() {
    AngleGame game;
    angle.refuses = RefusesHalfFloats;
    const Scene good = WithLoop(1), bad = HalfFloats(WithLoop(1));
    CHECK(game.Draw({&bad}, 5) == 0);
    CHECK(game.Draw({&good}) == 1); // at once
    CHECK(game.Draw({&bad, &good}, 20) == 20 && render_stats.refused == game.before.refused + 25);
}
void TestTransient() {
    AngleGame game;
    angle.fails = []() -> GLenum { return angle.sent <= 3 ? GL_OUT_OF_MEMORY : GL_NO_ERROR; };
    const Scene scene = WithLoop();
    const std::string log = LogOf([&] { CHECK(game.Draw({&scene}, 10) == 7); });
    CHECK(render_stats.refused == game.before.refused + 3 && render_stats.recovered == game.before.recovered + 1);
    CHECK(Count(log, "variant 1 is drawn after 3 refusals") == 1);
}
/// The error comes after the last draw, and only the flip finds it.
void TestErrorWithoutOrigin() {
    Blameless([](AngleGame& game) {
        const Scene scene = WithLoop();
        CHECK(game.Draw({&scene}, 10) == 10);
        Raise(GL_INVALID_ENUM);
        game.Flip();
        CHECK(game.Draw({&scene}, 10) == 10);
        game.Flip();
    });
}
void TestErrorsForgotten() {
    const auto session = [](bool troubled) {
        AngleGame game;
        const Scene scene = WithLoop();
        for (int frame = 0; frame < 30; ++frame) {
            if (troubled) Raise(GL_INVALID_ENUM);
            CHECK(game.Draw({&scene}, 5) == 5);
            game.Flip();
        }
        return angle.errors_asked;
    };
    const u64 usual = session(false);
    CHECK(session(true) > usual);
    CHECK(session(false) == usual); // the next context asks as if nothing had happened
}
/// The game's own filter pass refused, and an error a pass of the window leaves after the flip.
void TestPostProcessing() {
    AngleGame game;
    angle.refuses = RefusesHalfFloats;
    auto play = Menu();
    play.scenes.push_back(HalfFloats(WithLoop(9)));
    const std::string log = LogOf([&] {
        CHECK(play.Frame(game, 3) == 9);
        Raise(GL_INVALID_OPERATION);
        CHECK(play.Frame(game, 3) == 9);
    });
    CHECK(Count(log, kRefused) == 1 && LineOf(log, kRefused).find("ps 0x10090009 ") != std::string::npos && Count(log, kUnknown) == 1);
}
/// How many draws of the menu and of the game were in the picture over ten frames.
std::pair<size_t, size_t> DrawnOfEach(AngleGame& game, const Shape& second = Nested()) {
    auto menu = Menu();
    const Passes play{{WithLoop(10), WithLoop(11, second), WithLoop(10)}}; // the game's passes alone
    size_t of_menu = 0, of_game = 0;
    for (int frame = 0; frame < 10; ++frame) {
        for (const Scene& scene : menu.scenes) of_menu += game.Draw({&scene});
        for (const Scene& scene : play.scenes) of_game += game.Draw({&scene});
        game.Flip();
    }
    return {of_menu, of_game};
}
void TestMenuFails() {
    AngleGame game;
    angle.refuses = [](const std::string& fragment, const std::vector<GLenum>&) { return fragment.find("do{") == std::string::npos; };
    CHECK((DrawnOfEach(game) == std::pair{size_t(0), size_t(30)}));
}
void TestGameFails() {
    AngleGame game;
    angle.as_in_010 = true; // a nested loop over zeroed inputs still ends in that text, so the second pass is a plain one
    CHECK((DrawnOfEach(game, ConstantBound()) == std::pair{size_t(30), size_t(0)}));
}
void TestNothingStaysAway() {
    AngleGame game;
    static u32 frame;
    angle.fails = []() -> GLenum { return frame < 40 ? GL_INVALID_OPERATION : GL_NO_ERROR; };
    const Scene scene = WithLoop();
    size_t missing = 0;
    for (frame = 0; frame < 80; ++frame) {
        const size_t drawn = game.Draw({&scene}, 3);
        game.Flip();
        if (frame >= 40) missing += 3 - drawn;
    }
    CHECK(missing == 0); // from the first frame the driver takes it, in every one
}
void TestHundredThousand() {
    DrawWatch watch;
    u64 checks = 0;
    for (u32 i = 0; i < 100'000; ++i) checks += Through(watch, 1, false, 1 + i % 2).checks;
    CHECK(checks == 2 && watch.Variants() == 2);
}
void TestWatchLimit() {
    DrawWatch watch;
    u64 sent = 0;
    for (u32 program = 1; program <= 2 * DrawWatch::MostVariants; ++program) sent += Through(watch, 2, program == 7, program).sent;
    CHECK(sent == 4 * DrawWatch::MostVariants && watch.Variants() == DrawWatch::MostVariants);
    CHECK(!watch.Before(DrawWatch::MostVariants + 5, 1)); // one too many is drawn and not asked about
    CHECK(watch.Before(7, 1) && watch.Current().refusals == 2 && !watch.Before(8, 1)); // the ones it knows stay known
}

// ------------------------------------------------------------- the 127 samples ---

template <typename Check> void OverFilter(Check check) {
    for (const auto target : kTargets) {
        const std::string text = FilterText(target);
        if (text.empty()) return;
        check(text);
    }
}
Texel White(float, float) { return {1, 1, 1}; }

void TestSamples() {
    OverFilter([](const std::string& text) {
        const auto taken = Take(text, ConstantsOf(DifferentSamples()), 0.5f, 0.5f, Smooth);
        CHECK(taken.Ends() && taken.at.size() == kSamples && taken.outcome.samples == kSamples);
    });
}
/// The loop turns 127 times wherever the pixel is, also where every sample falls outside the picture.
void TestIterations() {
    OverFilter([](const std::string& text) {
        const auto constants = ConstantsOf(DifferentSamples());
        CHECK(Take(text, constants, 0.5f, 0.5f, Smooth).outcome.iterations == kSamples);
        const auto outside = Take(text, constants, 5.0f, 5.0f, Smooth);
        CHECK(outside.outcome.iterations == kSamples && outside.at.empty() && !outside.outcome.endless);
    });
}
/// One sample with a weight among 127: the colour is that of its place.
bool OnlySample(const std::string& text, u32 index) {
    auto samples = DifferentSamples();
    for (u32 i = 0; i < samples.size(); ++i) samples[i].weight = i == index ? 0.75f : 0.0f;
    const auto taken = Take(text, ConstantsOf(samples), 0.5f, 0.5f, Varied);
    return taken.Ends() && Close(taken.Colour(), Varied(samples[index].x + 0.5f, samples[index].y + 0.5f), 1e-6f);
}
void TestFirstSample() {
    OverFilter([](const std::string& text) {
        const auto samples = DifferentSamples();
        CHECK(OnlySample(text, 0));
        CHECK((Take(text, ConstantsOf(samples), 0.5f, 0.5f, Smooth).at.at(0) == Place{samples[0].x + 0.5f, samples[0].y + 0.5f}));
    });
}
void TestLastSample() {
    OverFilter([](const std::string& text) {
        CHECK(OnlySample(text, 126));
        auto samples = DifferentSamples(128); // one more in memory, heavier than all the others
        samples[127].weight = 1e6f;
        const auto taken = Take(text, ConstantsOf(samples), 0.5f, 0.5f, Varied);
        samples.pop_back();
        CHECK((taken.at.back() == Place{samples[126].x + 0.5f, samples[126].y + 0.5f}));
        CHECK(Close(taken.Colour(), Average(samples, 0.5f, 0.5f, Varied)));
    });
}
void TestCoordinates() {
    OverFilter([](const std::string& text) {
        const auto samples = DifferentSamples();
        const auto taken = Take(text, ConstantsOf(samples), 0.45f, 0.55f, Smooth);
        REQUIRE(taken.at.size() == samples.size());
        bool right = true;
        for (size_t i = 0; i < samples.size(); ++i) right &= taken.at[i] == Place{samples[i].x + 0.45f, samples[i].y + 0.55f};
        CHECK(right && std::set<Place>(taken.at.begin(), taken.at.end()).size() == kSamples);
    });
}
void TestAccumulation() {
    OverFilter([](const std::string& text) {
        const auto samples = DifferentSamples();
        const auto constants = ConstantsOf(samples);
        CHECK(Close(Take(text, constants, 0.5f, 0.5f, White).Colour(), {1, 1, 1})); // the weights add up to their own sum
        // White up to one place and black after it: the share of the weights before it, for each of them.
        for (const u32 last : {0u, 1u, 63u, 125u, 126u}) {
            const float edge = samples[last].x + 0.5f;
            const auto half = [&](float u, float) { return u <= edge ? Texel{1, 0, 1} : Texel{0, 1, 0}; };
            double before = 0, all = 0;
            for (u32 i = 0; i < samples.size(); ++i) {
                all += samples[i].weight;
                before += i <= last ? samples[i].weight : 0;
            }
            const float share = float(before / all);
            CHECK(Close(Take(text, constants, 0.5f, 0.5f, half).Colour(), {share, 1 - share, share}));
        }
    });
}
void TestVariedTexture() {
    OverFilter([](const std::string& text) { CHECK(FiltersExactly(text, DifferentSamples(), Varied)); });
}
void TestPatternTexture() {
    OverFilter([](const std::string& text) {
        CHECK(FiltersExactly(text, DifferentSamples(), Checkerboard));
        const auto constants = ConstantsOf(DifferentSamples());
        const auto one = Take(text, constants, 0.5f, 0.5f, Checkerboard), two = Take(text, constants, 0.5f, 0.5f, Checkerboard);
        CHECK(one.at == two.at && one.Colour() == two.Colour()); // to the bit
    });
}
/// Pixels over the whole picture, with samples that fall outside at its edges.
void TestAgainstTheOracle() {
    OverFilter([](const std::string& text) {
        const auto samples = DifferentSamples();
        const auto constants = ConstantsOf(samples);
        size_t cut = 0;
        bool right = true;
        for (u32 pixel = 0; pixel < 25; ++pixel) {
            const float x = 0.02f + float(pixel % 5) * 0.24f, y = 0.02f + float(pixel / 5) * 0.24f;
            const auto taken = Take(text, constants, x, y, Varied);
            cut += taken.at.size() < kSamples && !taken.at.empty();
            right &= taken.Ends() && Close(taken.Colour(), Average(samples, x, y, Varied));
        }
        CHECK(right && cut > 0);
    });
}

// ------------------------------------------------------------- harder loops ---

/// The loop of the renderer's own syntax tree test, made by hand: it is left at the top or at the bottom.
std::string TwoExitsByHand(lab06::Target target) {
    namespace IR = Shader::IR;
    using IR::Opcode;
    Shader::Profile profile{};
    profile.max_viewport_width = profile.max_viewport_height = 16384;
    profile.subgroup_size = 64;
    const std::vector<u32> code;
    const UserData user{};
    const auto runtime = FragmentRuntime(code, {.target = target});
    Shader::Pools pools;
    Shader::Info info{Shader::HwStage::Fragment, Shader::SwStage::Fragment, Shader::ShaderParams{.user_data = user, .code = code, .hash = 0xB06}};
    info.ud_mask.Set(IR::ScalarReg::S0);
    IR::Program program{info};
    const auto op = [](IR::Block* block, Opcode opcode, std::initializer_list<IR::Value> args) { return IR::Value{&*block->PrependNewInst(block->end(), opcode, args)}; };
    const auto node = [&](IR::AbstractSyntaxNode::Type type) -> auto& {
        auto& added = program.syntax_list.emplace_back();
        added.type = type;
        return added.data;
    };
    const auto place = [&](IR::Block* block) {
        node(IR::AbstractSyntaxNode::Type::Block).block = block;
        program.blocks.push_back(block);
    };
    std::array<IR::Block*, 4> blocks;
    for (auto& block : blocks) block = pools.block_pool.Create(pools.inst_pool);
    const auto [entry, header, latch, after] = blocks;
    const IR::Value limit = op(entry, Opcode::GetUserData, {IR::Value{IR::ScalarReg::S0}});
    place(entry);
    const auto counter = header->PrependNewInst(header->end(), Opcode::Phi);
    counter->SetFlags(IR::Type::U32);
    const IR::Value done = op(header, Opcode::UGreaterThanEqual32, {IR::Value{&*counter}, limit});
    place(header);
    node(IR::AbstractSyntaxNode::Type::Loop).loop = {header, latch, after};
    node(IR::AbstractSyntaxNode::Type::Break).break_node = {IR::U1{done}, after, latch};
    const IR::Value next = op(latch, Opcode::IAdd32, {IR::Value{&*counter}, IR::Value{1u}});
    const IR::Value again = op(latch, Opcode::ULessThan32, {next, IR::Value{8u}});
    counter->AddPhiOperand(entry, IR::Value{0u});
    counter->AddPhiOperand(latch, next);
    place(latch);
    node(IR::AbstractSyntaxNode::Type::Repeat).repeat = {IR::U1{again}, header, after};
    const IR::Value colour = op(after, Opcode::BitCastF32U32, {IR::Value{&*counter}});
    for (u32 i = 0; i < 4; ++i) op(after, Opcode::SetAttribute, {IR::Value{IR::Attribute::RenderTarget0}, colour, IR::Value{i}});
    op(after, Opcode::Epilogue, {});
    place(after);
    node(IR::AbstractSyntaxNode::Type::Return);
    const auto stage = Shader::Backend::GLSL::EmitGLSL(profile, runtime, program, target);
    if (!stage.error.empty()) throw std::runtime_error("the emitter refused a loop made by hand: " + stage.error);
    return Linked(stage);
}
void TestTwoExits() {
    for (const auto target : kTargets) {
        const std::string text = TwoExitsByHand(target);
        CHECK(ReturnsAll(text, {{{0}, 0}, {{4}, 4}, {{7}, 7}, {{8}, 7}, {{100}, 7}})); // the top until 7, the bottom after it
        CHECK(Run(text, Words({4})).iterations == 5 && Run(text, Words({100})).iterations == 8);
        CHECK(GlslangAccepts(text) && !ReturnsAll(AsIn010(text), {{{4}, 4}}));
    }
}
bool HoldsEverywhere(const Shape& shape) {
    return Holds(shape) && std::ranges::all_of(kTargets, [&](auto target) { return GlslangAccepts(Recompile(shape.code, {}, {.target = target}).text); });
}
/// The second loop starts from what the first one left, counter and all.
void TestLoopsInARow() {
    auto a = Counted([](Assembler& b) { b.Op(ADD, SUM, SUM, K(2)); });
    a.Label(3).Cmp(LE_I, I, K(0)).Jump(IF_TRUE, 4).Op(ADD, SUM, SUM, I).Op(SUB, I, I, K(1)).Jump(ALWAYS, 3).Label(4).Return(SUM);
    CHECK(HoldsEverywhere({"", a.Code(), For({{0}, {1}, {2}, {9}, {60}}, [](const auto& in) { return 2 * in[0] + in[0] * (in[0] + 1) / 2; })}));
}
void TestThreeLevels() {
    constexpr u32 J = 24, N = 25;
    const auto code = Counted([](Assembler& a) {
        a.Mov(J, K(0)).Label(4).Cmp(GE_I, J, I).Jump(IF_TRUE, 5);
        a.Mov(N, K(0)).Label(6).Cmp(GE_I, N, J).Jump(IF_TRUE, 7).Op(ADD, SUM, SUM, N).Op(ADD, SUM, SUM, K(1)).Op(ADD, N, N, K(1)).Jump(ALWAYS, 6).Label(7);
        a.Op(XOR, SUM, SUM, J).Op(ADD, J, J, K(1)).Jump(ALWAYS, 4).Label(5);
    }).Return(SUM).Code();
    CHECK(HoldsEverywhere({"", code, For({{0}, {1}, {2}, {3}, {9}}, [](const auto& in) {
        u32 sum = 0;
        for (u32 i = 0; i < in[0]; ++i) {
            for (u32 j = 0; j < i; ++j) {
                for (u32 n = 0; n < j; ++n) sum += n + 1;
                sum ^= j;
            }
        }
        return sum;
    })}));
}
void TestThreeInputs() {
    const auto code = Counted([](Assembler& a) {
        a.Op(AND, A, I, K(3)).Cmp(EQ_I, A, K(1)).Jump(IF_TRUE, 3).Cmp(EQ_I, A, K(2)).Jump(IF_TRUE, 4);
        a.Mov(T, K(5)).Jump(ALWAYS, 5).Label(3).Mov(T, K(17)).Jump(ALWAYS, 5).Label(4).Mov(T, SUM).Label(5).Op(ADD, SUM, SUM, T);
    }).Return(SUM).Code();
    CHECK(HoldsEverywhere({"", code, For({{0}, {1}, {2}, {3}, {4}, {13}}, [](const auto& in) {
        u32 sum = 0;
        for (u32 i = 0; i < in[0]; ++i) sum += i % 4 == 1 ? 17 : i % 4 == 2 ? sum : 5;
        return sum;
    })}));
}
/// a takes b, b takes c and c takes a: no order of three plain assignments does that.
void TestCircle() {
    constexpr u32 B = 24, C = 25;
    Assembler a;
    a.Mov(I, K(0)).Mov(A, S(1)).Mov(B, S(2)).Mov(C, S(3)).Label(1).Cmp(GE_I, I, S(0)).Jump(IF_TRUE, 2);
    a.Mov(T, A).Mov(A, B).Mov(B, C).Mov(C, T).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2);
    a.Op(SHL, A, A, K(8)).Op(ADD, A, A, B).Op(SHL, A, A, K(8)).Op(ADD, A, A, C).Return(A);
    CHECK(HoldsEverywhere({"", a.Code(), {{{0, 1, 2, 3}, 0x10203}, {{1, 1, 2, 3}, 0x20301}, {{2, 1, 2, 3}, 0x30102}, {{3, 1, 2, 3}, 0x10203}, {{31, 1, 2, 3}, 0x20301}}}));
}
/// Two values trade places in some iterations only, and both change in every one.
void TestSwapInBranch() {
    constexpr u32 B = 24;
    Assembler a;
    a.Mov(I, K(0)).Mov(A, S(1)).Mov(B, S(2)).Label(1).Cmp(GE_I, I, S(0)).Jump(IF_TRUE, 2);
    a.Op(AND, T, I, K(1)).Cmp(EQ_I, T, K(1)).Jump(IF_FALSE, 3).Mov(T, A).Mov(A, B).Mov(B, T).Label(3);
    a.Op(ADD, A, A, K(1)).Op(SHL, B, B, K(1)).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Op(SHL, A, A, K(16)).Op(OR, A, A, B).Return(A);
    CHECK(HoldsEverywhere({"", a.Code(), For({{0, 3, 5}, {1, 3, 5}, {2, 3, 5}, {5, 3, 5}, {8, 1, 2}}, [](const auto& in) {
        u32 x = in[1], y = in[2];
        for (u32 i = 0; i < in[0]; ++i) {
            if (i & 1) std::swap(x, y);
            ++x;
            y *= 2;
        }
        return x << 16 | y;
    })}));
}
/// Back to the head before the sum and the second counter change: they keep their values.
void TestContinue() {
    constexpr u32 STEPS = 24;
    Assembler a;
    a.Mov(I, K(0)).Mov(SUM, K(0)).Mov(STEPS, K(0)).Label(1).Op(ADD, STEPS, STEPS, K(1)).Cmp(GT_I, STEPS, S(0)).Jump(IF_TRUE, 2);
    a.Op(AND, T, STEPS, K(2)).Cmp(EQ_I, T, K(2)).Jump(IF_TRUE, 1).Op(ADD, SUM, SUM, I).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2);
    a.Op(SHL, SUM, SUM, K(8)).Op(OR, SUM, SUM, I).Return(SUM);
    CHECK(HoldsEverywhere({"", a.Code(), For({{0}, {1}, {2}, {4}, {5}, {23}}, [](const auto& in) {
        u32 sum = 0, i = 0;
        for (u32 steps = 1; steps <= in[0]; ++steps) {
            if (steps & 2) continue;
            sum += i++;
        }
        return sum << 8 | i;
    })}));
}
/// The outer loop is left right after an inner one, by what that one computed.
void TestBreakAfterLoop() {
    const auto code = Counted([](Assembler& a) {
        a.Mov(T, K(0)).Label(4).Cmp(GE_I, T, I).Jump(IF_TRUE, 5).Op(ADD, SUM, SUM, T).Op(ADD, T, T, K(1)).Jump(ALWAYS, 4).Label(5);
        a.Cmp(GT_I, SUM, S(1)).Jump(IF_TRUE, 2).Op(ADD, SUM, SUM, K(1));
    }).Op(SHL, SUM, SUM, K(8)).Op(OR, SUM, SUM, I).Return(SUM).Code();
    CHECK(HoldsEverywhere({"", code, For({{0, 5}, {6, 1000}, {9, 12}, {9, 0}, {20, 200}}, [](const auto& in) {
        u32 sum = 0, i = 0;
        for (; i < in[0]; ++i) {
            for (u32 j = 0; j < i; ++j) sum += j;
            if (sum > in[1]) break;
            ++sum;
        }
        return sum << 8 | i;
    })}));
}
/// Counts from s1 to s2 by ones, at most 20 times; a comparison with something that is no number leaves at once, or never.
std::vector<u32> FloatLoop(u32 comparison) {
    constexpr u32 kAdd = 3u << 25;
    Assembler a;
    a.Mov(I, K(0)).VMov(4, S(1)).VMov(5, K(0)).VMov(6, S(2)).Label(1).VAdd(5, K(1), 5);
    a.Put(0x7C000000 | comparison << 17 | 6u << 9 | V(4)).Jump(Branch(7), 2); // s_cbranch_vccnz
    a.Put(kAdd | 4u << 17 | 4u << 9 | kOne).Op(ADD, I, I, K(1)).Cmp(LT_I, I, K(20)).Jump(IF_TRUE, 1).Label(2);
    return a.Out(5, 5, 5, 5).Code();
}
void TestNotANumber() {
    constexpr float kNan = std::numeric_limits<float>::quiet_NaN(), kInf = std::numeric_limits<float>::infinity();
    const auto from_to = [](float from, float to) { return std::vector<u32>{0, std::bit_cast<u32>(from), std::bit_cast<u32>(to)}; };
    // The recompiler reads "not less" as "greater or equal", as 0.1.0 does: here a NaN does not leave the loop, on the console it would.
    constexpr u32 kNotLess = 14, kGreaterEqual = 6;
    CHECK(HoldsEverywhere({"", FloatLoop(kNotLess), {{from_to(1, 4.5f), 5}, {from_to(kNan, 4.5f), 20}, {from_to(1, kNan), 20}, {from_to(kInf, 4), 1}, {from_to(-kInf, 4), 20}}}));
    CHECK(HoldsEverywhere({"", FloatLoop(kGreaterEqual), {{from_to(1, 4.5f), 5}, {from_to(kNan, 4.5f), 20}, {from_to(1, kNan), 20}, {from_to(kInf, 4), 1}, {from_to(-kInf, 4), 20}}}));
}
/// Each sample is taken where the one before it says.
void TestTextureFeedsLoop() {
    Assembler a;
    a.Mov(I, K(0)).VMov(8, kHalf).VMov(9, kHalf).VMov(3, kOne).Label(1).Sample(4, 8).VMov(8, V(4)).VMov(9, V(6));
    a.Op(ADD, I, I, K(1)).Cmp(LT_I, I, K(6)).Jump(IF_TRUE, 1).Out(8, 9, 8, 3);
    std::array<float, 2> at{0.5f, 0.5f};
    for (int i = 0; i < 6; ++i) {
        const auto texel = Picture("", glsl::Floats({at[0], at[1]}));
        at = {texel.F(0), texel.F(2)};
    }
    for (const auto target : kTargets) {
        const auto shader = Recompile(a.Code(), Descriptors(), {.target = target});
        const auto outcome = Run(shader, Descriptors());
        CHECK(!outcome.endless && !outcome.unwritten && outcome.samples == 6 && Near(outcome.outputs.at("frag0"), {at[0], at[1], at[0]}, 1e-6f));
        CHECK(GlslangAccepts(shader.text));
    }
    CHECK(CompilesOnDirect3D(Recompile(a.Code(), Descriptors()).text));
}
/// Colours written inside a loop, after it, and a pixel given up in the middle.
void TestSideEffects() {
    auto a = Counted([](Assembler& b) {
        b.Op(ADD, SUM, SUM, K(3)).VMov(5, SUM).Out(5, 5, 5, 5, 0, false);
        b.VMov(4, I).VCmp(5, S(1), 4).Put(2u << 30 | 15u << 23 | kExec << 16 | kVcc << 8 | kExec).Put(0xF8001090).Put(0);
    });
    const auto code = a.VMov(6, I).Out(6, 6, 6, 6, 1).Code();
    for (const auto target : kTargets) {
        const auto shader = Recompile(code, {}, {.target = target, .targets = 2});
        CHECK(GlslangAccepts(shader.text));
        for (const u32 count : {1u, 4u, 9u}) {
            const auto kept = Run(shader, Words({count, 50}));
            CHECK(!kept.discarded && !kept.endless && Red(kept) == 3 * count && kept.outputs.at("frag1").bits[0] == count);
        }
        CHECK(Run(shader, Words({9, 4})).discarded && !Run(shader, Words({4, 4})).discarded);
    }
}

// ------------------------------------------------------------- the log and the report ---

/// The log of a session in which `work` happened, with its totals.
template <typename Work> std::string Session(Work work) {
    AngleGame game;
    return LogOf([&] {
        work(game);
        for (int i = 0; i < 2; ++i) game.Flip();
        OpenGL::LogRenderTotals();
    });
}
void TestUnknownOrigin() {
    const auto report = ReportOf(kReportedStart + Session([](AngleGame& game) {
        const Scene scene = WithLoop();
        game.Draw({&scene});
        Raise(GL_INVALID_ENUM);
    }));
    CHECK(report.log_text.find("0x500 (invalid enum) " + kUnknown) != std::string::npos && LineOf(report.log_text, kUnknown).find("ps 0x") == std::string::npos);
    CHECK(report.log_text.find(kRefused) == std::string::npos);
}
void TestSeveralPrograms() {
    const auto report = ReportOf(kReportedStart + Session([](AngleGame& game) {
        angle.as_in_010 = true;
        const Scene one = WithLoop(1), two = WithLoop(2), good(3);
        game.Draw({&one, &two, &good}, 5);
    }));
    CHECK(Count(report.log_text, kRefused) == 2 && report.log_text.find("ps 0x9ce0003") == std::string::npos);
    CHECK(!LineOf(report.log_text, "ps 0x10090001 ").empty() && !LineOf(report.log_text, "ps 0x10090002 ").empty());
}
void TestRightVariant() {
    const auto log = Session([](AngleGame& game) {
        angle.refuses = RefusesHalfFloats;
        const Scene good = WithLoop(1), bad = HalfFloats(WithLoop(1));
        game.Draw({&good, &bad}, 5);
    });
    const std::string line = LineOf(log, kRefused);
    CHECK(Count(log, kRefused) == 1 && line.find("variant 2,") != std::string::npos);
    CHECK(line.find("targets 881a,") != std::string::npos && line.find("8058") == std::string::npos); // GL_RGBA16F, not GL_RGBA8
}
void TestEarlierErrorKept() {
    const auto log = Session([](AngleGame& game) {
        angle.as_in_010 = true;
        Raise(GL_INVALID_ENUM);
        const Scene scene = WithLoop();
        game.Draw({&scene}, 3);
    });
    const size_t earlier = log.find("0x500 (invalid enum) " + kUnknown), refused = log.find(kRefused);
    CHECK(earlier != std::string::npos && refused != std::string::npos && earlier < refused);
    CHECK(LineOf(log, kRefused).find("GL error 0x502") != std::string::npos);
}
void TestOneLineEach() {
    const u64 refused = render_stats.refused;
    const auto log = Session([](AngleGame& game) {
        angle.fails = []() -> GLenum { return GL_INVALID_OPERATION; };
        const Scene one = WithLoop(1), two = WithLoop(2, SimpleLoop());
        game.Draw({&one, &two}, 900);
    });
    CHECK(render_stats.refused == refused + 1800 && Count(log, kRefused) == 2);
    for (const char* shader : {"ps 0x10090001 ", "ps 0x10090002 "}) {
        const std::string line = LineOf(log, shader);
        for (const char* part : {"variant ", "vs 0x", "targets ", "64x64", "GL error 0x502", "CPU time"}) CHECK(line.find(part) != std::string::npos);
    }
    CHECK(log.find(std::to_string(render_stats.refused) + " known refused by the driver") != std::string::npos); // the count is in the totals
}
void TestReportLimit() {
    const std::string refusal = Session([](AngleGame& game) {
        angle.as_in_010 = true;
        const Scene scene = WithLoop();
        game.Draw({&scene}, 2);
    });
    const std::string start = kReportedStart + refusal;
    for (const size_t size : {tsr::kMostLogBytes, tsr::kMostLogBytes + 1, 4 * tsr::kMostLogBytes}) {
        std::string log = start + LongLog(size - start.size());
        log.resize(size - 9);
        log += "\nthe end\n";
        const auto text = ReportOf(log).log_text;
        CHECK(text.size() <= 512 * 1024 && tsr::FitsReport(text.size()));
        CHECK(text.find(kRefused) != std::string::npos && text.find("RTX 4070 Ti SUPER") != std::string::npos && text.find("the end") != std::string::npos);
    }
}
/// The names ANGLE gives a card, now and before it named the maker and the driver.
void TestCardAndDriver() {
    struct Named {
        const char *renderer, *gpu, *driver;
    };
    for (const auto& [renderer, gpu, driver] : {
             Named{"ANGLE (NVIDIA, NVIDIA GeForce RTX 4070 Ti SUPER (0x00002689) Direct3D11 vs_5_0 ps_5_0, D3D11-32.0.16.2124)", "NVIDIA GeForce RTX 4070 Ti SUPER", "32.0.16.2124 (ANGLE 2.1.25748)"},
             Named{"ANGLE (NVIDIA GeForce GTX 1060 Direct3D11 vs_5_0 ps_5_0)", "NVIDIA GeForce GTX 1060", "ANGLE 2.1.25748"},
             Named{"ANGLE (Microsoft, Microsoft Basic Render Driver (0x0000008C) Direct3D11 vs_5_0 ps_5_0, D3D11-10.0.26100.1)", "Microsoft Basic Render Driver", "10.0.26100.1 (ANGLE 2.1.25748)"},
         }) {
        const auto report = ReportOf(Device(renderer) + LongLog(4096));
        CHECK(report.fields.at("gpu") == gpu && report.fields.at("driver") == driver);
    }
}
/// Desktop OpenGL and Vulkan draw the same loop; the driver's errors are only ever asked about with Direct3D 11.
void TestOtherRenderers() {
    {
        AngleGame game("CUSA19610", "01.00", false);
        angle.refuses = [](const std::string&, const std::vector<GLenum>&) { return false; };
        const Scene scene = WithLoop();
        CHECK(game.Draw({&scene}, 50) == 50);
        for (int i = 0; i < 5; ++i) game.Flip();
        CHECK(angle.errors_asked == 0 && render_stats.refused == game.before.refused);
        CHECK(angle.fragments.begin()->second.starts_with("#version 330"));
    }
    GuestMemory::Clear();
    VulkanGame game;
    const Scene scene = WithLoop();
    for (int i = 0; i < 3; ++i) CHECK(game.Draw(scene).size() == 1);
}
void TestObjectsStayFew() {
    AngleGame game;
    angle.refuses = RefusesHalfFloats;
    const Painted picture(0xFF0000FF);
    auto play = Gameplay();
    play.scenes.push_back(HalfFloats(WithLoop(1)));
    play.scenes.push_back(Textured(picture, 7));
    const auto frames = [&](int count) {
        for (int i = 0; i < count; ++i) {
            game.game.rasterizer->UnmapMemory(picture.Address(), Painted::kBytes); // made again in each frame
            play.Frame(game);
        }
        return angle.alive;
    };
    const auto few = frames(3);
    CHECK(few.at("texture").size() > 1 && few.at("program").size() == 7);
    const auto later = frames(20);
    for (const auto& [kind, names] : few) CHECK(later.at(kind).size() == names.size());
}
void TestHealthyPath() {
    AngleGame game;
    auto play = Gameplay();
    play.Frame(game, 2);
    const Totals warm;
    const u64 compiled = angle.compilations, sources = angle.source_uploads, asked = angle.errors_asked;
    CHECK(play.Frame(game, 100) == play.scenes.size() * 100);
    CHECK(angle.compilations == compiled && angle.source_uploads == sources && angle.errors_asked - asked == 100); // one question a flip
    CHECK(render_stats.programs == warm.programs && render_stats.stages == warm.stages && render_stats.uploads == warm.uploads && render_stats.fence_waits == warm.waits);
}

constexpr fixture::Scenario kScenarios[] = {
    {203, "a valid link of both stages", TestValidLink},
    {204, "a link with two types", TestOtherType},
    {205, "a link without a varying", TestMissingVarying},
    {206, "a link with two precisions", TestOtherPrecision},
    {207, "the programs of a session end with it", TestProgramsCleared},
    {208, "the failures of a session end with it", TestFailuresCleared},
    {209, "five contexts in a row", TestContextsInARow},
    {210, "a program's name in another session", TestProgramNameReused},
    {211, "another picture in the same texture", TestTextureRewritten},
    {212, "another texture format", TestTextureFormat},
    {213, "another sampler", TestSamplerChange},
    {214, "a texture destroyed and made again", TestTextureRecreated},
    {215, "an error before a valid draw", TestErrorBeforeDraw},
    {216, "a framebuffer error is not a shader's", TestFramebufferError},
    {217, "a texture error is not a shader's", TestTextureError},
    {218, "a memory error is not a shader's", TestMemoryError},
    {219, "two shaders in a frame", TestTwoShaders},
    {220, "ten shaders in a frame", TestTenShaders},
    {221, "a valid variant after a refused one", TestRefusedThenValid},
    {222, "a failure that passes, in the renderer", TestTransient},
    {223, "an error without an origin", TestErrorWithoutOrigin},
    {224, "a new context has no old errors", TestErrorsForgotten},
    {225, "a post-processing program refused", TestPostProcessing},
    {226, "the menu fails and the game does not", TestMenuFails},
    {227, "the game fails and the menu does not", TestGameFails},
    {228, "nothing stays away after a recovery", TestNothingStaysAway},
    {229, "100000 healthy draws", TestHundredThousand},
    {230, "the watch has a limit", TestWatchLimit},
    {231, "the 127 samples of the real loop", TestSamples},
    {232, "exactly 127 iterations", TestIterations},
    {233, "the first sample", TestFirstSample},
    {234, "the last sample", TestLastSample},
    {235, "coordinates of every iteration", TestCoordinates},
    {236, "the accumulated weights", TestAccumulation},
    {237, "a varied texture", TestVariedTexture},
    {238, "a pattern, twice the same", TestPatternTexture},
    {239, "pixels against an independent filter", TestAgainstTheOracle},
    {240, "a loop with two exits, made by hand", TestTwoExits},
    {241, "a loop that goes on from another", TestLoopsInARow},
    {242, "three loops, one in another", TestThreeLevels},
    {243, "a phi with three inputs", TestThreeInputs},
    {244, "phis in a circle", TestCircle},
    {245, "a swap in some iterations", TestSwapInBranch},
    {246, "a continue before the updates", TestContinue},
    {247, "a break right after an inner loop", TestBreakAfterLoop},
    {248, "comparisons with NaN", TestNotANumber},
    {249, "an update that depends on a texture", TestTextureFeedsLoop},
    {250, "side effects inside a loop", TestSideEffects},
    {266, "an error of unknown origin in the report", TestUnknownOrigin},
    {267, "several refused programs in the report", TestSeveralPrograms},
    {268, "the refused variant, not its sister", TestRightVariant},
    {269, "an earlier error is kept", TestEarlierErrorKept},
    {270, "one line for each variant, complete", TestOneLineEach},
    {271, "the limit of 512 KiB", TestReportLimit},
    {272, "card and driver, by any name of ANGLE", TestCardAndDriver},
    {273, "desktop OpenGL and Vulkan", TestOtherRenderers},
    {274, "no more objects with the frames", TestObjectsStayFew},
    {275, "nothing compiled in healthy frames", TestHealthyPath},
};

} // namespace

int main(int argc, char** argv) { return fixture::RunAnnounced<kScenarios>("review of report 13S-MQVR5U", argc, argv); }
