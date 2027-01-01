// The commands with which Vulkan, OpenGL and Direct3D 11 put a finished frame into the window, recorded from the presenters'
// own code and carried out by a small painter that keeps the rules a driver has: scissor, viewport, masks, blits. What it
// cannot show is a real driver's filtering and the image on a monitor.
#include "ultrawide_scene_rules.h"

#include "announced.h"

#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>

#include "tsr_aspect.h"
#include "tsr_picture.h"
#include "video_core/renderer_opengl/gl_show_picture.h"
#include "video_core/renderer_vulkan/vk_show_picture.h"

namespace gl {
#define TSR_GL_DEFINE_CORE(prototype, name) decltype(&::prototype) name;
#define TSR_GL_DEFINE(type, name) type name;
TSR_GL_CORE_FUNCTIONS(TSR_GL_DEFINE_CORE)
TSR_GL_EXTENSION_FUNCTIONS(TSR_GL_DEFINE)
TSR_GL_OPTIONAL_FUNCTIONS(TSR_GL_DEFINE)
#undef TSR_GL_DEFINE_CORE
#undef TSR_GL_DEFINE
} // namespace gl

using namespace fixture;

namespace {

using TsrPicture::Area;
using Problems = std::set<std::string>;

struct Size {
    int width = 0, height = 0;
};
std::string Named(Size size) { return std::to_string(size.width) + "x" + std::to_string(size.height); }
double Shape(Size size) { return double(size.width) / size.height; }
std::string Shown(const Problems& problems) {
    std::string text;
    for (const std::string& problem : problems) text += (text.empty() ? "" : ", ") + problem;
    return text.empty() ? "nothing" : text;
}
void Expect(const Problems& problems) {
    const About about("wrong: " + Shown(problems));
    CHECK(problems.empty());
}

// ------------------------------------------------------------------------------ images ---

constexpr u32 kBlack = 0xff000000, kStale = 0xff0000ff, kPaper = 0xff808080, kInk = 0xff20c020, kSide = 0xffc08020;
constexpr std::array<u32, 4> kCorners{0xff010101, 0xff020202, 0xff030303, 0xff040404}; // top left, top right, bottom left, bottom right

struct Image {
    Size size;
    std::vector<u32> texels;
    explicit Image(Size size_ = {}, u32 color = kStale) : size(size_), texels(size_t(size_.width) * size_t(size_.height), color) {}
    u32& At(int x, int y) { return texels[size_t(y) * size_t(size.width) + size_t(x)]; }
    u32 At(int x, int y) const { return texels[size_t(y) * size_t(size.width) + size_t(x)]; }
};
// A frame of the game: a circle in the middle, other things at the sides of the original picture, and marked corners.
Image Frame(Size size, u32 paper = kPaper) {
    Image image(size);
    const double unit = std::min(size.width / 16.0, size.height / 9.0), radius = 3 * unit;
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            const double dx = x + 0.5 - size.width / 2.0, dy = y + 0.5 - size.height / 2.0;
            const bool side = std::abs(dx) > 8 * unit + 0.5 || std::abs(dy) > 4.5 * unit + 0.5;
            image.At(x, y) = dx * dx + dy * dy < radius * radius ? kInk : side ? kSide : paper;
        }
    }
    const int mark = std::max(4, size.height / 40);
    for (int y = 0; y < mark; ++y) {
        for (int x = 0; x < mark; ++x) {
            image.At(x, y) = kCorners[0];
            image.At(size.width - 1 - x, y) = kCorners[1];
            image.At(x, size.height - 1 - y) = kCorners[2];
            image.At(size.width - 1 - x, size.height - 1 - y) = kCorners[3];
        }
    }
    return image;
}

// ------------------------------------------------------------------------------ the painters ---

struct Command {
    std::string name;
    Area area{};
};

// OpenGL's part of a full-screen pass: what the driver keeps between calls decides what reaches the window.
class GlCard {
public:
    GlCard(Size window, bool gles) : screen(window), gles_(gles) {
        current = this;
        viewport_ = scissor_ = {0, 0, window.width, window.height};
        Connect();
    }
    ~GlCard() { current = nullptr; }
    GlCard(const GlCard&) = delete;
    GlCard& operator=(const GlCard&) = delete;

    std::map<GLuint, const Image*> textures;
    Image screen;
    std::vector<Command> commands;
    std::set<std::string> refused; // calls OpenGL ES does not have
    Area viewport() const { return viewport_; }

private:
    static inline GlCard* current = nullptr;

    bool Writes(int x, int y) const {
        return framebuffer_ == 0 && color_mask_ && !(enabled_.contains(GL_SCISSOR_TEST) && !Holds(scissor_, x, y));
    }
    static bool Holds(const Area& area, int x, int y) { return x >= area.x && y >= area.y && x < area.x + area.width && y < area.y + area.height; }
    void ClearScreen() {
        for (int y = 0; y < screen.size.height; ++y) {
            for (int x = 0; x < screen.size.width; ++x) {
                if (Writes(x, screen.size.height - 1 - y)) screen.At(x, y) = clear_;
            }
        }
    }
    // The triangle covers the viewport; ShowFragment turns the frame over, so the top of the window gets the first row.
    void Draw() {
        const auto texture = textures.find(units_[0]);
        const bool stopped = enabled_.contains(GL_RASTERIZER_DISCARD) || enabled_.contains(GL_CULL_FACE) || enabled_.contains(GL_DEPTH_TEST) ||
                             enabled_.contains(GL_STENCIL_TEST) || blending_ || polygon_mode_ != GL_FILL || !program_ || !vertex_array_;
        if (stopped || texture == textures.end() || viewport_.width <= 0 || viewport_.height <= 0) return;
        const Image& frame = *texture->second;
        for (int y = 0; y < screen.size.height; ++y) {
            const int from_below = screen.size.height - 1 - y;
            for (int x = 0; x < screen.size.width; ++x) {
                if (!Holds(viewport_, x, from_below) || !Writes(x, from_below)) continue;
                const double u = (x + 0.5 - viewport_.x) / viewport_.width, v = 1 - (from_below + 0.5 - viewport_.y) / viewport_.height;
                screen.At(x, y) = frame.At(std::min(int(u * frame.size.width), frame.size.width - 1), std::min(int(v * frame.size.height), frame.size.height - 1));
            }
        }
    }
    void Note(const char* name, Area area = {}) { commands.push_back({name, area}); }
    void DesktopOnly(const char* name) {
        if (gles_) refused.insert(name);
    }
    void Connect() {
        gl::Viewport = [](GLint x, GLint y, GLsizei width, GLsizei height) {
            current->viewport_ = {x, y, width, height};
            current->Note("viewport", current->viewport_);
        };
        gl::Scissor = [](GLint x, GLint y, GLsizei width, GLsizei height) { current->scissor_ = {x, y, width, height}; };
        gl::ClearColor = [](GLfloat red, GLfloat green, GLfloat blue, GLfloat) {
            const auto byte = [](GLfloat value) { return u32(value * 255.0f + 0.5f); };
            current->clear_ = 0xff000000 | byte(blue) << 16 | byte(green) << 8 | byte(red);
        };
        gl::Clear = [](GLbitfield) {
            current->Note("clear");
            current->ClearScreen();
        };
        gl::DrawArrays = [](GLenum, GLint, GLsizei) {
            current->Note("draw", current->viewport_);
            current->Draw();
        };
        gl::Enable = [](GLenum cap) { current->enabled_.insert(cap); };
        gl::Disable = [](GLenum cap) { current->enabled_.erase(cap); };
        gl::Enablei = [](GLenum, GLuint target) { current->blending_ |= target == 0; };
        gl::Disablei = [](GLenum, GLuint target) { current->blending_ &= target != 0; };
        gl::ColorMaski = [](GLuint target, GLboolean red, GLboolean green, GLboolean blue, GLboolean) {
            if (target == 0) current->color_mask_ = red && green && blue;
        };
        gl::DepthMask = [](GLboolean) {};
        gl::DepthRange = [](GLdouble, GLdouble) { current->DesktopOnly("glDepthRange"); };
        gl::DepthRangef = [](GLfloat, GLfloat) {};
        gl::PolygonMode = gles_ ? nullptr : +[](GLenum, GLenum mode) { current->polygon_mode_ = mode; };
        gl::BindFramebuffer = [](GLenum, GLuint framebuffer) { current->framebuffer_ = framebuffer; };
        gl::ActiveTexture = [](GLenum unit) { current->unit_ = unit - GL_TEXTURE0; };
        gl::BindTexture = [](GLenum, GLuint texture) { current->units_[current->unit_] = texture; };
        gl::BindSampler = [](GLuint, GLuint) {};
        gl::BindVertexArray = [](GLuint vertex_array) { current->vertex_array_ = vertex_array; };
        gl::UseProgram = [](GLuint program) { current->program_ = program; };
    }

    const bool gles_;
    Area viewport_, scissor_;
    std::set<GLenum> enabled_;
    std::map<GLenum, GLuint> units_;
    GLenum unit_ = 0, polygon_mode_ = GL_FILL;
    GLuint framebuffer_ = 0, vertex_array_ = 0, program_ = 0;
    u32 clear_ = 0;
    bool blending_ = false, color_mask_ = true;
};

// Vulkan's transfer commands on images known by their handles.
class VkCard {
public:
    explicit VkCard(Size window) : screen(window) {}
    Image screen;
    const Image* frame = nullptr;
    mutable std::vector<Command> commands;
    mutable Problems wrong;

    static vk::Image Handle(uint64_t value) { return vk::Image(reinterpret_cast<VkImage>(value)); }
    static vk::Image ScreenHandle() { return Handle(0x10); }
    static vk::Image FrameHandle() { return Handle(0x20); }

    void clearColorImage(vk::Image image, vk::ImageLayout layout, const vk::ClearColorValue& color, const vk::ImageSubresourceRange& range) const {
        commands.push_back({"clear", {}});
        if (image != ScreenHandle() || layout != vk::ImageLayout::eTransferDstOptimal || range.levelCount != 1 || range.aspectMask != vk::ImageAspectFlagBits::eColor) {
            wrong.insert("clears something else than the window");
            return;
        }
        const auto byte = [&](size_t channel) { return u32(color.float32[channel] * 255.0f + 0.5f); };
        std::ranges::fill(Screen().texels, 0xff000000 | byte(2) << 16 | byte(1) << 8 | byte(0));
    }
    void pipelineBarrier(vk::PipelineStageFlags from, vk::PipelineStageFlags to, vk::DependencyFlags, const vk::MemoryBarrier& barrier, std::nullptr_t, std::nullptr_t) const {
        Barrier(from, to, barrier);
    }
    void blitImage(vk::Image source, vk::ImageLayout source_layout, vk::Image target, vk::ImageLayout target_layout, const vk::ImageBlit& blit, vk::Filter filter) const {
        const auto& from = blit.srcOffsets;
        const auto& to = blit.dstOffsets;
        commands.push_back({"blit", {to[0].x, to[0].y, to[1].x - to[0].x, to[1].y - to[0].y}});
        if (source != FrameHandle() || target != ScreenHandle() || source_layout != vk::ImageLayout::eTransferSrcOptimal || target_layout != vk::ImageLayout::eTransferDstOptimal) {
            wrong.insert("blits other images");
            return;
        }
        if (filter != vk::Filter::eLinear) wrong.insert("not filtered");
        // Vulkan leaves the result undefined outside either image.
        if (from[0].x < 0 || from[0].y < 0 || from[1].x > frame->size.width || from[1].y > frame->size.height || to[0].x < 0 || to[0].y < 0 ||
            to[1].x > screen.size.width || to[1].y > screen.size.height) {
            wrong.insert("blits outside an image");
            return;
        }
        for (int y = to[0].y; y < to[1].y; ++y) {
            for (int x = to[0].x; x < to[1].x; ++x) {
                const double u = (x + 0.5 - to[0].x) / (to[1].x - to[0].x), v = (y + 0.5 - to[0].y) / (to[1].y - to[0].y);
                Screen().At(x, y) = frame->At(from[0].x + int(u * (from[1].x - from[0].x)), from[0].y + int(v * (from[1].y - from[0].y)));
            }
        }
    }

private:
    Image& Screen() const { return const_cast<Image&>(screen); }
    void Barrier(vk::PipelineStageFlags from, vk::PipelineStageFlags to, const vk::MemoryBarrier& barrier) const {
        commands.push_back({"barrier", {}});
        if (from != vk::PipelineStageFlagBits::eTransfer || to != vk::PipelineStageFlagBits::eTransfer || barrier.srcAccessMask != vk::AccessFlagBits::eTransferWrite) {
            wrong.insert("does not wait for the clear");
        }
    }
};

// ------------------------------------------------------------------------------ what a window has to show ---

enum class Api { kVulkan, kOpenGl, kDirect3D11 };
constexpr Api kApis[] = {Api::kVulkan, Api::kOpenGl, Api::kDirect3D11};
const char* NameOf(Api api) { return api == Api::kVulkan ? "Vulkan" : api == Api::kOpenGl ? "OpenGL" : "Direct3D 11"; }

struct Seen {
    Image screen;
    std::vector<Command> commands;
    Problems problems; // of the commands themselves
};

// What the game's last draw can leave behind in OpenGL.
void LeaveGameState(OpenGL::GlState& state, Size window) {
    using Cap = OpenGL::GlState::Cap;
    for (const Cap cap : {Cap::ScissorTest, Cap::DepthTest, Cap::StencilTest, Cap::CullFace, Cap::RasterizerDiscard}) state.Enable(cap, true);
    state.Scissor(window.width / 4, window.height / 4, window.width / 3, window.height / 3);
    state.Viewport(3, 5, 640, 360);
    state.BindFramebuffer(77);
    state.BlendEnable(0, true);
    state.ColorMask(0, 0);
    state.PolygonMode(GL_LINE);
}

// The commands as the presenter gives them; `present` takes their place in a counterproof.
using GlPresent = void (*)(OpenGL::GlState&, const OpenGL::ShownPicture&, int, int, bool);
void PortGl(OpenGL::GlState& state, const OpenGL::ShownPicture& picture, int width, int height, bool stretch) {
    OpenGL::ResetForPass(state);
    OpenGL::DrawPicture(state, picture, width, height, stretch);
}
using VkPresent = void (*)(const VkCard&, Size, Size, bool);
void PortVk(const VkCard& card, Size frame, Size window, bool stretch) {
    Vulkan::RecordPicture(card, VkCard::FrameHandle(), frame.width, frame.height, VkCard::ScreenHandle(), {u32(window.width), u32(window.height)}, stretch);
}

// Vulkan draws the game's picture into a frame of the size it is shown at, the others show it as it is.
Seen Present(Api api, const Image& picture, Size window, bool stretch, GlPresent gl_present = PortGl, VkPresent vk_present = PortVk) {
    if (api == Api::kVulkan) {
        VkCard card(window);
        const Area size = TsrPicture::Frame(float(picture.size.width) / float(picture.size.height), window.width, window.height);
        Image frame({size.width, size.height});
        for (int y = 0; y < size.height; ++y) {
            for (int x = 0; x < size.width; ++x) {
                frame.At(x, y) = picture.At(int((x + 0.5) / size.width * picture.size.width), int((y + 0.5) / size.height * picture.size.height));
            }
        }
        card.frame = &frame;
        vk_present(card, frame.size, window, stretch);
        return {std::move(card.screen), std::move(card.commands), std::move(card.wrong)};
    }
    const bool gles = api == Api::kDirect3D11;
    GlCard card(window, gles);
    card.textures[9] = &picture;
    OpenGL::GlState state(gles);
    LeaveGameState(state, window);
    card.commands.clear();
    gl_present(state, {.texture = 9, .width = picture.size.width, .height = picture.size.height, .vertex_array = 1, .program = 2, .sampler = 3}, window.width, window.height, stretch);
    Problems problems;
    for (const std::string& call : card.refused) problems.insert(call + " is not in OpenGL ES");
    if (!(card.viewport() == Area{0, 0, window.width, window.height})) problems.insert("the overlay would be drawn into a part of the window");
    return {std::move(card.screen), std::move(card.commands), problems};
}

std::optional<Area> PlaceOf(const Image& screen, u32 color) {
    int left = screen.size.width, right = -1, top = screen.size.height, bottom = -1;
    for (int y = 0; y < screen.size.height; ++y) {
        for (int x = 0; x < screen.size.width; ++x) {
            if (screen.At(x, y) != color) continue;
            left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
        }
    }
    return right < 0 ? std::nullopt : std::optional(Area{left, top, right - left + 1, bottom - top + 1});
}

// Worked out here, apart from the port: the whole picture, at one scale, as large as the window lets it, in its middle; black
// around it. 854 and similar widths are rounded, and a gap of half a percent may be closed.
Problems WindowProblems(const Seen& seen, Size picture, bool stretch) {
    Problems problems = seen.problems;
    const Image& screen = seen.screen;
    const Size window = screen.size;
    const double scale = std::min(double(window.width) / picture.width, double(window.height) / picture.height);
    const double width = stretch ? window.width : picture.width * scale, height = stretch ? window.height : picture.height * scale;
    const double left = (window.width - width) / 2, top = (window.height - height) / 2;
    const double slack = 2 + std::max(window.width, window.height) / 200.0;
    if (PlaceOf(screen, kStale)) problems.insert("an older frame shows through");
    const std::array<std::optional<Area>, 4> corners{PlaceOf(screen, kCorners[0]), PlaceOf(screen, kCorners[1]), PlaceOf(screen, kCorners[2]), PlaceOf(screen, kCorners[3])};
    if (std::ranges::any_of(corners, [](const auto& corner) { return !corner.has_value(); })) {
        problems.insert("a part of the picture is cut off");
        return problems;
    }
    const double x0 = corners[0]->x, y0 = corners[0]->y, x1 = corners[3]->x + corners[3]->width, y1 = corners[3]->y + corners[3]->height;
    if (corners[1]->y != corners[0]->y || corners[2]->x != corners[0]->x || corners[1]->x <= corners[0]->x || corners[2]->y <= corners[0]->y) problems.insert("mirrored or turned over");
    if (std::abs(x0 - left) > slack || std::abs(x1 - left - width) > slack || std::abs(y0 - top) > slack || std::abs(y1 - top - height) > slack) problems.insert("not in its place");
    const std::optional<Area> circle = PlaceOf(screen, kInk);
    if (!circle) {
        problems.insert("nothing in the middle");
        return problems;
    }
    const double wanted = stretch ? (width / picture.width) / (height / picture.height) : 1;
    if (std::abs(double(circle->width) / circle->height / wanted - 1) > 0.012 + 3.0 / circle->height) problems.insert("bent");
    for (int y = 0; y < window.height; y += 3) {
        for (int x = 0; x < window.width; x += 3) {
            const bool inside = x >= x0 && x < x1 && y >= y0 && y < y1;
            if (!inside && screen.At(x, y) != kBlack) problems.insert("something beside the picture");
            if (inside && screen.At(x, y) == kBlack) problems.insert("a hole in the picture");
        }
    }
    return problems;
}

constexpr Size kPictures[] = {{1920, 1080}, {2580, 1080}, {3440, 1440}, {3840, 1080}, {1920, 1200}, {1440, 1080}, {2592, 1080}, {4096, 1152}};
constexpr Size kWindows[] = {{1518, 640}, {1920, 810}, {2560, 1440}, {3414, 1440}, {5120, 1440}, {1920, 1080}, {3440, 1440}, {1280, 800}, {1024, 768}, {2560, 720}, {720, 1280}};

void EveryWindow(Api api, bool stretch) {
    for (const Size picture : kPictures) {
        const Image frame = Frame(picture);
        for (const Size window : kWindows) {
            const About about(Named(picture) + " in " + Named(window));
            Expect(WindowProblems(Present(api, frame, window, stretch), picture, stretch));
        }
    }
}
void OnVulkan() {
    EveryWindow(Api::kVulkan, false);
    const Seen seen = Present(Api::kVulkan, Frame({2580, 1080}), {1920, 1080}, false);
    REQUIRE(seen.commands.size() == 3); // cleared before it is drawn over, with the wait between
    CHECK(seen.commands[0].name == "clear" && seen.commands[1].name == "barrier" && seen.commands[2].name == "blit");
}
void OnOpenGl(Api api) {
    EveryWindow(api, false);
    const Seen seen = Present(api, Frame({2580, 1080}), {1920, 1080}, false);
    std::vector<std::string> names;
    for (const Command& command : seen.commands) names.push_back(command.name);
    CHECK((names == std::vector<std::string>{"viewport", "clear", "viewport", "draw", "viewport"}));
}
void Stretched() {
    for (const Api api : kApis) {
        const About about(NameOf(api));
        EveryWindow(api, true);
    }
}
// Vulkan and the others may differ by the pixel their roundings differ by, not by more.
void AllAlike() {
    for (const Size picture : kPictures) {
        const Image frame = Frame(picture);
        for (const Size window : kWindows) {
            const About about(Named(picture) + " in " + Named(window));
            const Image vulkan = Present(Api::kVulkan, frame, window, false).screen, opengl = Present(Api::kOpenGl, frame, window, false).screen,
                        direct3d = Present(Api::kDirect3D11, frame, window, false).screen;
            CHECK(opengl.texels == direct3d.texels);
            for (const u32 color : {kInk, kCorners[0], kCorners[3]}) {
                const std::optional<Area> one = PlaceOf(vulkan, color), other = PlaceOf(opengl, color);
                REQUIRE(one && other);
                CHECK(std::abs(one->x - other->x) <= 2 && std::abs(one->y - other->y) <= 2 && std::abs(one->width - other->width) <= 2 && std::abs(one->height - other->height) <= 2);
            }
        }
    }
}

// The frame Vulkan makes for a window is shown pixel by pixel, where the others show the picture.
void NoLineLost() {
    for (const Size picture : kPictures) {
        int smaller = 0, moved = 0;
        for (int width = 320; width <= 5200; width += 7) {
            for (int height = 200; height <= 2200; height += 11) {
                const Area frame = TsrPicture::Frame(float(picture.width) / float(picture.height), width, height), shown = TsrPicture::Blit(frame.width, frame.height, width, height);
                smaller += shown.width != frame.width || shown.height != frame.height;
                moved += !(shown == TsrPicture::Fit(picture.width, picture.height, width, height));
            }
        }
        const About about(Named(picture) + ": " + std::to_string(smaller) + " windows with a resized frame, " + std::to_string(moved) + " with it elsewhere");
        CHECK(!smaller && !moved);
    }
}

// One OpenGL context through a run: the window and the render resolution change, and nothing of the last size stays.
void Changing() {
    for (const bool gles : {false, true}) {
        const About about(gles ? "Direct3D 11" : "OpenGL");
        OpenGL::GlState state(gles);
        for (const auto& [picture, window] : {std::pair<Size, Size>{{1920, 1080}, {1920, 1080}}, {{2580, 1080}, {3440, 1440}}, {{2580, 1080}, {1280, 720}}, {{1920, 1080}, {3440, 1440}},
                                              {{3840, 2160}, {1518, 640}}, {{2580, 1080}, {1518, 640}}, {{1920, 1080}, {1, 1}}}) {
            const About which(Named(picture) + " in " + Named(window));
            GlCard card(window, gles);
            const Image frame = Frame(picture);
            card.textures[9] = &frame;
            state.Invalidate(); // as after the overlay, for the driver here is a new one each time
            LeaveGameState(state, window);
            PortGl(state, {.texture = 9, .width = picture.width, .height = picture.height, .vertex_array = 1, .program = 2, .sampler = 3}, window.width, window.height, false);
            if (window.width > 1) Expect(WindowProblems({card.screen, card.commands, {}}, picture, false));
            CHECK(!PlaceOf(card.screen, kStale));
        }
        GlCard card({640, 360}, gles); // before the first frame there is only black
        state.Invalidate();
        PortGl(state, {}, 640, 360, false);
        CHECK(PlaceOf(card.screen, kBlack) == (Area{0, 0, 640, 360}));
    }
}

// The cover of the overlay over what a frame has beside its 16:9 middle, in the window each renderer shows.
void CoverSides(Image& screen, Size picture, float kept) {
    const TsrPicture::Outside outside = TsrPicture::Cover(picture.width, picture.height, screen.size.width, screen.size.height, false, kept);
    for (const Area& side : outside.areas) {
        for (int y = side.y; outside.any && y < side.y + side.height; ++y) {
            for (int x = side.x; x < side.x + side.width; ++x) screen.At(x, y) = kBlack;
        }
    }
}
void Covered() {
    for (const Api api : kApis) {
        const About about(NameOf(api));
        for (const Size picture : {Size{2580, 1080}, {3440, 1440}, {3840, 1080}}) {
            for (const Size window : {Size{1518, 640}, {1920, 810}, {3440, 1440}, {2560, 720}, {1920, 1080}}) {
                const About which(Named(picture) + " in " + Named(window));
                Image screen = Present(api, Frame(picture), window, false).screen;
                CHECK(PlaceOf(screen, kSide).has_value());
                const std::optional<Area> circle = PlaceOf(screen, kInk);
                CoverSides(screen, picture, TsrPicture::kOriginalShape); // a picture kept at 16:9: the sides black, the middle as it was
                CHECK(!PlaceOf(screen, kSide) && PlaceOf(screen, kInk) == circle);
                const std::optional<Area> paper = PlaceOf(screen, kPaper);
                REQUIRE(paper.has_value());
                CHECK(std::abs(double(paper->width) / paper->height - 16.0 / 9) < 0.03);
                Image scene = Present(api, Frame(picture), window, false).screen;
                const std::vector<u32> before = scene.texels;
                CoverSides(scene, picture, 0); // a scene of its own width: nothing is covered
                CHECK(scene.texels == before);
            }
        }
    }
}
// What the code of each build asks for a scene and for a 16:9 page, as each renderer puts it in the window, with the sides
// covered as the overlay covers them.
void EveryBuild() {
    constexpr TsrSize kDisplays[] = {{2560, 1600}, {3440, 1440}, {3414, 1440}, {3840, 1600}, {5120, 1440}};
    size_t missing = 0;
    for (const tsr::GameBuild& build : tsr::SupportedBuilds()) {
        const std::string key = tsr::BuildKey(build), boot = lab::BootOf(key);
        if (boot.empty()) {
            ++missing;
            continue;
        }
        scene::WideGame game(lab::WideFormOf(tsr::CodeBuildKey(build)), &boot);
        for (const TsrSize display : kDisplays) {
            TsrViewChoice choice{TSR_ASPECT_ORIGINAL, 1, 1};
            for (int i = 0; i < TSR_ASPECT_COUNT; ++i) {
                const double named = double(tsr_aspects[i].width) / tsr_aspects[i].height, shape = double(display.width) / display.height;
                if (i != TSR_ASPECT_ORIGINAL && std::abs(shape / named - 1) <= 0.03) choice.aspect = i;
            }
            const TsrSize target = tsr_view_select(&choice, &tsr_resolutions[tsr_resolution_index("native")], display, {}).target;
            const About about(key + ", " + Named({target.width, target.height}));
            REQUIRE(choice.aspect != TSR_ASPECT_ORIGINAL && game.Install(target));
            const auto asked = [&](bool world) {
                scene::Begin(game, world);
                return float(scene::End(game, world));
            };
            const float page = asked(false), wide = asked(true);
            CHECK(std::abs(page - TsrPicture::kOriginalShape) < 0.01f && wide == 0);
            const Size size{target.width, target.height}, window{display.width / 4, display.height / 4};
            const Image frame = Frame(size);
            for (const Api api : kApis) {
                const About which(NameOf(api));
                const Seen seen = Present(api, frame, window, false);
                Expect(WindowProblems(seen, size, false));
                TsrPicture::SideCover cover;
                int uncovered = 0;
                for (const float now : {page, wide, wide, wide, page}) {
                    Image screen = seen.screen;
                    const float kept = cover.Kept(now, float(Shape(size)));
                    CoverSides(screen, size, kept);
                    const std::optional<Area> side = PlaceOf(screen, kSide);
                    uncovered += side.has_value();
                    CHECK(!side || (now == wide && std::max(double(side->width) / window.width, double(side->height) / window.height) > 0.98));
                    CHECK(PlaceOf(screen, kInk) == PlaceOf(seen.screen, kInk));
                    cover.Shown(now, float(Shape(size)));
                }
                CHECK(uncovered == 1); // the third picture of the scene, once those before it were shown
            }
        }
        for (const Api api : kApis) std::printf("coverage: True Ultrawide and True Aspect Ratio, %s | %s\n", NameOf(api), key.c_str());
    }
    lab::MissingImages(missing, tsr::SupportedBuilds().size());
}
// A fade or a mask the game drew over its whole picture is whole in the window: no line of another brightness.
void Fades() {
    for (const Api api : kApis) {
        const About about(NameOf(api));
        for (const u32 veil : {u32(0xffffffff), u32(0xff303030), kBlack}) {
            for (const Size window : {Size{1518, 640}, {3440, 1440}, {1920, 1080}}) {
                const Size picture{3440, 1440};
                Image frame(picture, veil);
                const Seen seen = Present(api, frame, window, false);
                CHECK(seen.problems.empty());
                const std::optional<Area> shown = PlaceOf(seen.screen, veil);
                REQUIRE(shown.has_value());
                CHECK(size_t(std::ranges::count(seen.screen.texels, veil)) == size_t(shown->width) * size_t(shown->height));
                CHECK(veil == kBlack || std::abs(shown->width - std::min(window.width, int(window.height * Shape(picture)))) <= window.width / 100);
                CHECK(!PlaceOf(seen.screen, kStale));
            }
        }
    }
}
// What both presenters call, so that the commands above are the ones a window gets.
void Wired() {
    const auto source = [](const char* file) { return Read(tsr::PathFromUtf8(TSR_SOURCE_DIR) / tsr::PathFromUtf8(file)); };
    const std::string vulkan = source("gpu/shadps4/video_core/renderer_vulkan/vk_presenter.cpp"), opengl = source("gpu/shadps4/video_core/renderer_opengl/gl_presenter.cpp"),
                      rasterizer = source("gpu/shadps4/video_core/renderer_opengl/gl_rasterizer.cpp"), overlay = source("gpu/shim/tsr_overlay.cpp");
    CHECK(vulkan.find("RecordPicture(cmdbuf, frame->image") != std::string::npos && vulkan.find("cmdbuf.blitImage(") == std::string::npos);
    CHECK(opengl.find("DrawPicture(state,") != std::string::npos && rasterizer.find("ResetForPass(state);") != std::string::npos);
    CHECK(overlay.find("TsrPicture::Cover(") != std::string::npos);
}

// ------------------------------------------------------------------------------ counterproofs ---

Problems GlDefect(GlPresent present, Size picture = {2580, 1080}, Size window = {1518, 640}, Api api = Api::kOpenGl) {
    return WindowProblems(Present(api, Frame(picture), window, false, present), picture, false);
}
void Defects() {
    using OpenGL::GlState;
    using OpenGL::ShownPicture;
    CHECK(GlDefect(PortGl).empty());
    // The game's scissor and masks are left on.
    CHECK(!GlDefect([](GlState& state, const ShownPicture& picture, int width, int height, bool stretch) { OpenGL::DrawPicture(state, picture, width, height, stretch); }).empty());
    // A picture enlarged until it fills the window loses its top and bottom.
    CHECK(GlDefect([](GlState& state, const ShownPicture& picture, int width, int height, bool) {
              OpenGL::ResetForPass(state);
              const int tall = width * picture.height / picture.width;
              OpenGL::DrawPicture(state, picture, width, height, false);
              state.Viewport(0, (height - tall) / 2, width, tall);
              gl::DrawArrays(GL_TRIANGLES, 0, 3);
              state.Viewport(0, 0, width, height);
          }, {1920, 1080}).contains("a part of the picture is cut off"));
    CHECK(GlDefect([](GlState& state, const ShownPicture& picture, int width, int height, bool) { PortGl(state, picture, width, height, true); }, {1920, 1080}).contains("bent"));
    // Not cleared: what the window had stays beside the picture.
    CHECK(GlDefect([](GlState& state, const ShownPicture& picture, int width, int height, bool) {
              OpenGL::ResetForPass(state);
              const Area shown = TsrPicture::Fit(picture.width, picture.height, width, height);
              state.Viewport(shown.x, shown.y, shown.width, shown.height);
              state.BindVertexArray(picture.vertex_array);
              state.UseProgram(picture.program);
              state.BindTexture(0, GL_TEXTURE_2D, picture.texture);
              gl::DrawArrays(GL_TRIANGLES, 0, 3);
          }, {1920, 1080}).contains("an older frame shows through"));
    // Direct3D 11: a call OpenGL ES does not have.
    CHECK(!GlDefect([](GlState& state, const ShownPicture& picture, int width, int height, bool stretch) {
               PortGl(state, picture, width, height, stretch);
               gl::DepthRange(0, 1);
           }, {2580, 1080}, {1518, 640}, Api::kDirect3D11).empty());

    const auto vulkan = [](VkPresent present, Size picture, Size window) {
        return WindowProblems(Present(Api::kVulkan, Frame(picture), window, false, PortGl, present), picture, false);
    };
    CHECK(vulkan(PortVk, {1920, 1080}, {1518, 640}).empty());
    CHECK(vulkan([](const VkCard& card, Size frame, Size window, bool) { PortVk(card, frame, window, true); }, {1920, 1080}, {1518, 640}).contains("bent"));
    // Only the middle of the frame is taken, as a zoom does.
    CHECK(vulkan([](const VkCard& card, Size frame, Size window, bool) {
              PortVk(card, frame, window, false);
              vk::ImageBlit blit = Vulkan::MakeImageBlit(frame.width, frame.height, {0, 0, window.width, window.height});
              const int cut = (frame.height - frame.width * window.height / window.width) / 2;
              blit.srcOffsets[0].y = cut;
              blit.srcOffsets[1].y = frame.height - cut;
              card.blitImage(VkCard::FrameHandle(), vk::ImageLayout::eTransferSrcOptimal, VkCard::ScreenHandle(), vk::ImageLayout::eTransferDstOptimal, blit, vk::Filter::eLinear);
          }, {1920, 1080}, {1518, 640}).contains("a part of the picture is cut off"));
    CHECK(vulkan([](const VkCard& card, Size frame, Size window, bool) {
              card.blitImage(VkCard::FrameHandle(), vk::ImageLayout::eTransferSrcOptimal, VkCard::ScreenHandle(), vk::ImageLayout::eTransferDstOptimal,
                             Vulkan::MakeImageBlit(frame.width, frame.height, {-5, 0, window.width, window.height}), vk::Filter::eLinear);
          }, {1920, 1080}, {1518, 640}).contains("blits outside an image"));
}

constexpr Scenario kScenarios[] = {
    {930, "Vulkan: the clear and the blit of every picture in every window", OnVulkan},
    {931, "OpenGL: the same, after whatever the game's last draw left behind", [] { OnOpenGl(Api::kOpenGl); }},
    {932, "Direct3D 11: the same with what OpenGL ES has", [] { OnOpenGl(Api::kDirect3D11); }},
    {933, "Stretch in the three renderers", Stretched},
    {934, "the three renderers put it in the same place", AllAlike},
    {940, "a frame made for a window is not resized again", NoLineLost},
    {935, "a run that changes its window and its render resolution, and the time before the first frame", Changing},
    {936, "black sides beside an unknown title over each renderer's picture, and none over a scene", Covered},
    {937, "fades and masks over the whole picture stay whole", Fades},
    {1105, "the nine builds' own code in the three renderers: scenes wide, pages between black sides", EveryBuild},
    {938, "the presenters use these commands", Wired},
    {939, "counterproofs: a scissor left on, a zoom, a stretch, no clear, a blit outside, a call Direct3D 11 lacks", Defects},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("ultrawide renderers", argc, argv);
}
