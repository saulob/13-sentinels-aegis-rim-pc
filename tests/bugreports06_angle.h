// ANGLE as the renderer meets it, simulated: a program links, and is compiled again inside a draw for each set of target
// formats; a success is kept, a failure is not and costs three compilations every time. No ANGLE, OpenGL or Direct3D runs.
#pragma once

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include <functional>
#include <set>
#include <thread>

#include "bugreports02_gl.h"
#include "bugreports06_shapes.h"
#include "video_core/renderer_opengl/gl_draw_watch.h"
#include "video_core/renderer_opengl/gl_stats.h"

namespace {

using namespace lab06;

struct Angle {
    using Judge = std::function<bool(const std::string& fragment, const std::vector<GLenum>& formats)>;
    Judge refuses;                 // whether the compiler rejects a program for these targets
    bool as_in_010 = false;        // the text 0.1.0 wrote reaches the driver
    bool links = true;
    std::function<GLenum()> fails;       // an error of the driver's own for the draw being made, of the bound program
    GLenum upload_error = GL_NO_ERROR;   // for every upload to a texture
    bool reuse_textures = false;         // a deleted texture's name comes back, as drivers do
    u64 compilations = 0, refused = 0, errors_asked = 0, source_uploads = 0, sent = 0;
    std::vector<GLenum> errors;          // one of each kind until asked, as OpenGL keeps them
    std::map<std::string, std::set<GLuint>> alive; // objects by kind; those of the renderer's constructor are not here
    std::vector<GLuint> free_textures;
    std::map<GLuint, u32> texels;        // the first texel each texture was given
    std::set<std::pair<GLuint, std::vector<GLenum>>> compiled;
    std::map<GLuint, std::string> fragments;
};
Angle angle;
void Raise(GLenum error) {
    if (error != GL_NO_ERROR && !std::ranges::count(angle.errors, error)) angle.errors.push_back(error);
}

/// What the compiler proved about the reported shader: with every constant known, the loop has no end.
bool NeverEnds(const std::string& fragment, const std::vector<GLenum>&) {
    static std::map<std::string, bool> known;
    const auto [at, added] = known.try_emplace(fragment);
    if (added && fragment.find("do{") != std::string::npos) at->second = Run(fragment).endless;
    return at->second;
}
void Track(const char* kind, GLsizei count, const GLuint* names) {
    angle.alive[kind].insert(names, names + count);
}
void Untrack(const char* kind, GLsizei count, const GLuint* names) {
    for (GLsizei i = 0; i < count; ++i) angle.alive[kind].erase(names[i]);
}
/// What is left of `kinds` after a renderer is gone.
[[maybe_unused]] size_t Alive() {
    size_t count = 0;
    for (const auto& [kind, names] : angle.alive) count += names.size();
    return count;
}
void TrackObjects() {
    gl::GenTextures = [](GLsizei n, GLuint* out) {
        for (GLsizei i = 0; i < n; ++i) {
            const bool again = angle.reuse_textures && !angle.free_textures.empty();
            out[i] = again ? angle.free_textures.back() : gl_driver.next++;
            if (again) angle.free_textures.pop_back();
        }
        Track("texture", n, out);
    };
    gl::DeleteTextures = [](GLsizei n, const GLuint* names) {
        Untrack("texture", n, names);
        for (GLsizei i = 0; i < n; ++i) {
            angle.free_textures.push_back(names[i]);
            angle.texels.erase(names[i]);
            std::erase_if(gl_driver.bound_textures, [&](const auto& unit) { return unit.second == names[i]; }); // the driver unbinds it
        }
    };
    gl::GenSamplers = [](GLsizei n, GLuint* out) { GlNames(n, out); Track("sampler", n, out); };
    gl::DeleteSamplers = [](GLsizei n, const GLuint* names) { Untrack("sampler", n, names); };
    gl::GenFramebuffers = [](GLsizei n, GLuint* out) { GlNames(n, out); Track("framebuffer", n, out); };
    gl::DeleteFramebuffers = [](GLsizei n, const GLuint* names) { Untrack("framebuffer", n, names); };
    static const auto shader = gl::CreateShader;
    static const auto program = gl::CreateProgram;
    gl::CreateShader = [](GLenum type) -> GLuint { const GLuint name = shader(type); Track("shader", 1, &name); return name; };
    gl::DeleteShader = [](GLuint name) { Untrack("shader", 1, &name); };
    gl::CreateProgram = []() -> GLuint { const GLuint name = program(); Track("program", 1, &name); return name; };
    gl::DeleteProgram = [](GLuint name) { Untrack("program", 1, &name); };
    gl::TexSubImage2D = [](GLenum, GLint level, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void* data) {
        if (level == 0 && data) std::memcpy(&angle.texels[gl_driver.bound_textures[gl_driver.unit]], data, sizeof(u32));
        Raise(angle.upload_error);
    };
}
/// Whether this draw reaches the picture.
bool AngleCompiles();
bool AngleDraws() {
    ++angle.sent;
    if (const GLenum error = angle.fails ? angle.fails() : GL_NO_ERROR; error != GL_NO_ERROR) {
        Raise(error);
        return false;
    }
    return AngleCompiles();
}
/// Compiles for the bound targets when it must; false when the draw is refused.
bool AngleCompiles() {
    std::vector<GLenum> formats;
    for (const auto& [attachment, texture] : gl_driver.framebuffers[gl_driver.framebuffer]) formats.push_back(gl_driver.texture_formats[texture]);
    const std::pair key{gl_driver.program, formats};
    if (angle.compiled.contains(key)) return true;
    if (angle.refuses(angle.fragments[gl_driver.program], formats)) {
        angle.compilations += 3;
        ++angle.refused;
        Raise(GL_INVALID_OPERATION);
        std::this_thread::sleep_for(std::chrono::milliseconds(6));
        return false;
    }
    ++angle.compilations;
    angle.compiled.insert(key);
    return true;
}
void InstallAngle() {
    angle = {};
    angle.refuses = NeverEnds;
    TrackObjects();
    static const auto attach = gl::AttachShader;
    static const auto source = gl::ShaderSource;
    static const auto draw = gl::DrawArraysInstanced;
    static const auto draw_elements = gl::DrawElementsInstanced;
    gl::ShaderSource = [](GLuint shader, GLsizei count, const GLchar* const* text, const GLint* lengths) {
        ++angle.source_uploads;
        std::string whole;
        for (GLsizei i = 0; i < count; ++i) whole += lengths ? std::string(text[i], size_t(lengths[i])) : std::string(text[i]);
        if (angle.as_in_010 && gl_driver.shader_types[shader] == GL_FRAGMENT_SHADER) whole = AsIn010(whole);
        const GLchar* one = whole.c_str();
        source(shader, 1, &one, nullptr);
    };
    gl::AttachShader = [](GLuint program, GLuint shader) {
        if (gl_driver.shader_types[shader] == GL_FRAGMENT_SHADER) angle.fragments[program] = gl_driver.sources[shader];
        attach(program, shader);
    };
    gl::GetProgramiv = [](GLuint, GLenum what, GLint* out) { *out = what == GL_LINK_STATUS && !angle.links ? GL_FALSE : what == GL_INFO_LOG_LENGTH ? 0 : GL_TRUE; };
    gl::GetError = []() -> GLenum {
        ++angle.errors_asked;
        if (angle.errors.empty()) return GL_NO_ERROR;
        const GLenum error = angle.errors.front();
        angle.errors.erase(angle.errors.begin());
        return error;
    };
    gl::DrawArraysInstanced = [](GLenum mode, GLint first, GLsizei count, GLsizei instances) {
        if (AngleDraws()) draw(mode, first, count, instances);
    };
    gl::DrawElementsInstanced = [](GLenum mode, GLsizei count, GLenum type, const void* offset, GLsizei instances) {
        if (AngleDraws()) draw_elements(mode, count, type, offset, instances);
    };
}

struct Totals {
    u64 draws = OpenGL::render_stats.draws, submitted = OpenGL::render_stats.submitted, refused = OpenGL::render_stats.refused,
        unexplained = OpenGL::render_stats.unexplained, recovered = OpenGL::render_stats.recovered, programs = OpenGL::render_stats.programs,
        failed = OpenGL::render_stats.failed_programs, found = OpenGL::render_stats.programs_found, stages = OpenGL::render_stats.stages,
        switches = OpenGL::render_stats.program_switches, uploads = OpenGL::render_stats.uploads, readbacks = OpenGL::render_stats.readbacks,
        waits = OpenGL::render_stats.fence_waits;
};
/// The renderer over that driver, with what it counted since it started. Scenes made before it are lost with the guest's memory.
class AngleGame {
public:
    explicit AngleGame(const char* serial = "CUSA19610", const char* version = "01.00", bool gles = true) : game((GuestMemory::Clear(), gles), serial, version) {
        InstallAngle();
    }
    /// How many of `times` draws of each scene, in turn, reached the picture.
    size_t Draw(std::initializer_list<const Scene*> scenes, u32 times = 1) {
        size_t drawn = 0;
        for (u32 done = 0; done < times;) {
            CommandBuffer commands;
            for (u32 batch = 0; batch < 100 && done < times; ++batch, ++done) {
                for (const Scene* scene : scenes) commands.Draw(*scene);
            }
            game.Submit(commands);
            game.Finish();
            drawn += std::exchange(gl_driver.draws, {}).size();
        }
        return drawn;
    }
    void Flip() {
        game.liverpool->SendCommand<true>([this] { game.rasterizer->OnFlip(); });
    }

    /// The draws of one scene as the driver got them.
    std::vector<GlDraw> Record(const Scene& scene) { return game.Draw(scene); }

    GlGame game;
    Totals before;
};
Scene WithLoop(u64 id = 1, const Shape& shape = ConstantBound()) {
    Scene scene(id);
    scene.pixel_shader = WriteShader(std::vector<u32>(shape.code), 0x10090000 + id);
    return scene;
}

/// A picture of one colour, four bytes a texel, in the guest's memory.
struct Painted {
    static constexpr u32 kSide = 64, kBytes = kSide * kSide * 4;
    explicit Painted(u32 colour, u32 data_format = 10) : texels(GuestMemory::Take<u32>(kSide * kSide, 64 * 1024)) {
        Paint(colour);
        const auto words = Descriptors();
        std::memcpy(&sharp, words.data(), sizeof(sharp));
        sharp.width = sharp.height = sharp.pitch = kSide - 1;
        sharp.data_format = data_format;
        sharp.tiling_index = u32(AmdGpu::TileMode::DisplayLinearAligned);
        sharp.base_address = Address() >> 8;
    }
    void Paint(u32 colour) { std::fill_n(texels, kSide * kSide, colour); }
    u64 Address() const { return GuestMemory::Address(texels); }

    u32* texels;
    AmdGpu::Image sharp{};
};
[[maybe_unused]] Scene Textured(const Painted& picture, u64 id = 1) {
    Scene scene(id, std::vector<FetchInput>(4), true);
    scene.image = picture.sharp;
    return scene;
}
constexpr GLuint kFirstPicture = 1; // the unit of a pixel shader's first texture; the shader ring has unit 0

/// Draws of one variant as the renderer sends them: what became of each, and how often the driver was asked.
struct WatchRun {
    u64 sent = 0, drawn = 0, refused = 0, checks = 0;
};
template <typename Watch> WatchRun Through(Watch& watch, u32 draws, bool refuse, u32 program = 1, u64 targets = 1) {
    WatchRun run;
    for (u32 i = 0; i < draws; ++i) {
        const bool check = watch.Before(program, targets);
        ++run.sent;
        run.drawn += !refuse;
        if (!check) continue;
        ++run.checks;
        watch.After(refuse);
        run.refused += refuse;
    }
    return run;
}

/// What `work` writes to the log.
template <typename Work> std::string LogOf(Work work) {
    const fixture::TempFolder folder;
    const fs::path file = folder.path() / "log.txt";
    std::fflush(stdout);
#ifdef _WIN32
    const int usual = _dup(_fileno(stdout));
    std::FILE* to = _wfopen(file.c_str(), L"wb");
    _dup2(_fileno(to), _fileno(stdout));
    work();
    std::fflush(stdout);
    _dup2(usual, _fileno(stdout));
    _close(usual);
#else
    const int usual = dup(fileno(stdout));
    std::FILE* to = std::fopen(file.c_str(), "wb");
    dup2(fileno(to), fileno(stdout));
    work();
    std::fflush(stdout);
    dup2(usual, fileno(stdout));
    close(usual);
#endif
    std::fclose(to);
    std::ifstream in(file, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    std::erase(text, '\r');
    return text;
}
inline size_t Count(const std::string& text, const std::string& part) {
    size_t count = 0;
    for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) ++count;
    return count;
}

// The start of the reported log, and the lines ANGLE and this version write in it.
const std::string kReportedStart =
    "Launcher: build CUSA19610 1.00 USA: CUSA19610, region USA, APP_VER 01.00, VERSION 01.00, base game, main archive ROBO_US.CPK\n"
    "TSR: game build CUSA19610 1.00 USA\n"
    "Renderer: selected d3d11, active Direct3D 11 via ANGLE\n"
    "Direct3D 11: vendor Google Inc. (NVIDIA), renderer ANGLE (NVIDIA, NVIDIA GeForce RTX 4070 Ti SUPER (0x00002689) Direct3D11 vs_5_0 ps_5_0, "
    "D3D11-32.0.16.2124), version OpenGL ES 3.0.0 (ANGLE 2.1.25748 git hash: 890b5d8fa298), GLSL ES OpenGL ES GLSL ES 3.00\n"
    "Direct3D 11: feature level 11_1\n";
const std::string kReportedPicture = "Render resolution: requested 4K (3840x2160), effective 4K, main render target 3840x2160, PS4 Pro path\n";
const std::string kX4029 = "error X4029: infinite loop detected - loop never exits\n";

} // namespace
