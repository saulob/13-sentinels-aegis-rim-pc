// The title screen of a picture wider than 16:9: its layout continued in memory, what the frame then shows, the hooks around
// it, and the title files of the nine builds. With --proof <folder> it writes the frames of the real title for the picture
// check of tests/ultrawide_title_proof.py instead.
#include "title_lab.h"

#include "supervised.h"
#include "tsr_picture.h"
#include "video_core/renderer_opengl/gl_post_plan.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <ranges>
#include <thread>

using namespace title;

extern "C" {
extern int failing_title_art_allow;
TitleArtResult failing_title_art_show(uint8_t* file, const uint8_t* element, int canvas_width, const TitleArtMemory* memory);
TitleArtReport failing_title_art_report(void);
void failing_title_art_reset(void);
}

namespace {

constexpr int kLeftPieces = 21, kRightPieces = 12 + 3 + 5, kSlopePieces = 11, kPolePieces = 14, kGlowPieces = 2;
constexpr int kRubbleAdded = kLeftPieces + kRightPieces + kSlopePieces + kPolePieces + kGlowPieces; // of the made-up layout
constexpr int kRealRubble = 1876, kRealElements = 75, kRealPetals = 50;                 // of the game's
constexpr size_t kExtended[] = {kPainting, kLeftRubble, kRightRubble, kSlope, kPole, kGlow};
constexpr size_t kRubble[] = {kLeftRubble, kRightRubble, kSlope, kPole};
// How many pieces of the painting a width takes: 106 at 21:9 and 278 at 32:9, a few more or less by rounding.
bool PaintingAdded(int added, int canvas) { return canvas <= 2600 ? added >= 90 && added <= 120 : added >= 250 && added <= 300; }

using Bytes = FileBytes;
// The made-up layout before and after it is continued.
struct Continued {
    Fresh fresh;
    Layout layout;
    Bytes colours, areas, positions, sprites, elements, whole;
    TitleArtReport report;
    explicit Continued(int canvas = kCanvas, uint8_t version = 7) : layout(Layers(), version) {
        const uint32_t count = layout.originals();
        colours = Records(layout.Table(0), count, kColourBytes);
        areas = Records(layout.Table(1), count, kQuadBytes);
        positions = Records(layout.Table(2), count, kQuadBytes);
        sprites = Records(layout.Table(4), count, kSpriteBytes);
        elements = Records(layout.Table(6), kElements, kElementBytes);
        whole = layout.Bytes();
        REQUIRE(layout.Show(canvas) == TITLE_ART_SHOWN);
        report = title_art_report();
    }
    bool Begins(int section, const Bytes& original) const { return !std::memcmp(layout.Table(section), original.data(), original.size()); }
};
void Refused(Layout& layout, const char* why) {
    const Bytes before = layout.Bytes();
    CHECK(layout.Show(kCanvas) == TITLE_ART_REFUSED);
    CHECK(layout.Bytes() == before);
    const TitleArtReport report = title_art_report();
    CHECK(report.refusal && std::string_view(report.refusal) == why);
}
void Untouched(Layout& layout, int canvas, size_t element) {
    const Bytes before = layout.Bytes();
    CHECK(layout.Show(canvas, element) == TITLE_ART_OTHER);
    CHECK(layout.Bytes() == before);
}
constexpr const char* kUnknownPainting = "its painting is not the one known";

// ---------------------------------------------------------------- 001-015: what is taken for the title ---

void Recognised() {
    Continued title;
    CHECK(PaintingAdded(title.report.painting, kCanvas) && title.report.foreground == kRubbleAdded && title.report.elements == 6);
    CHECK(!title.report.refusal);
}
template <uint8_t version> void Version() {
    Continued title(kCanvas, version);
    CHECK(PaintingAdded(title.report.painting, kCanvas) && title.report.foreground == kRubbleAdded && title.report.particles == 6);
    CHECK(title.layout.SpriteCount() > title.layout.originals());
}
void UnknownVersion() {
    Fresh fresh;
    Layout layout(Layers(), 5);
    Refused(layout, "its version is unknown");
}
void NotASpriteFile() {
    Fresh fresh;
    Layout layout;
    layout.file()[0] = 'X';
    Untouched(layout, kCanvas, kPainting);
}
void AnotherFile() {
    Fresh fresh;
    Layout layout(Layers(), 7, "battle.mbs");
    Untouched(layout, kCanvas, kPainting);
}
void AnotherElement() {
    Fresh fresh;
    Layout layout;
    for (const size_t element : {size_t(kVeil), size_t(kLeftRubble), size_t(kClouds), size_t(kLettering)}) Untouched(layout, kCanvas, element);
}
template <typename Change> void OtherPainting(Change&& change) {
    Fresh fresh;
    Sprites layers = Layers();
    change(layers[kPainting]);
    Layout layout(layers);
    Refused(layout, kUnknownPainting);
}
void FourteenTiles() { OtherPainting([](auto& tiles) { tiles.pop_back(); }); }
void MovedTile() { OtherPainting([](auto& tiles) { tiles[7].x0 += 1; }); }
void OtherArea() { OtherPainting([](auto& tiles) { tiles[3].u1 -= 1.f / 4096; }); }
void OtherTexture() { OtherPainting([](auto& tiles) { tiles[0].texture = 1; }); }
template <int canvas> void NotWider() {
    Fresh fresh;
    Layout layout;
    Untouched(layout, canvas, kPainting);
}
void Reports() {
    Fresh fresh;
    Layout broken(Layers(), 5), sound;
    CHECK(broken.Show(kCanvas) == TITLE_ART_REFUSED && title_art_report().refusal);
    CHECK(sound.Show(kCanvas) == TITLE_ART_SHOWN && !title_art_report().refusal && PaintingAdded(title_art_report().painting, kCanvas));
}

// ------------------------------------------------- 016-030: the original records and the vertical framing ---

void SpritesStay() { Continued title; CHECK(title.Begins(4, title.sprites)); }
void PositionsStay() { Continued title; CHECK(title.Begins(2, title.positions)); }
void AreasStay() { Continued title; CHECK(title.Begins(1, title.areas)); }
void ColoursStay() { Continued title; CHECK(title.Begins(0, title.colours)); }
void OtherElementsStay() {
    Continued title;
    for (const size_t e : {size_t(kVeil), size_t(kClouds), size_t(kLettering), size_t(kParticles)}) {
        CHECK(!std::memcmp(title.layout.Element(e), &title.elements[e * kElementBytes], kElementBytes));
    }
}
void ExtendedKeepOriginals() {
    Continued title;
    for (const size_t e : kExtended) {
        const uint32_t first = Layout::Read<uint32_t>(&title.elements[e * kElementBytes + 16]);
        const uint16_t count = Layout::Read<uint16_t>(&title.elements[e * kElementBytes + 22]);
        const uint32_t at = title.layout.First(e) + title.layout.Count(e) - count;
        CHECK(!std::memcmp(title.layout.SpriteAt(at), &title.sprites[first * kSpriteBytes], count * kSpriteBytes));
    }
}
void BoundsStay() {
    Continued title;
    for (size_t e = 0; e < kElements; ++e) CHECK(!std::memcmp(title.layout.Element(e), &title.elements[e * kElementBytes], 16));
}
void OnlyGrows() {
    Continued title;
    for (size_t e = 0; e < kElements; ++e) CHECK(title.layout.Count(e) >= Layout::Read<uint16_t>(&title.elements[e * kElementBytes + 22]));
}
void OtherSectionsStay() {
    Continued title;
    for (const int section : {3, 5, 6, 7, 8, 9, 10}) {
        CHECK(!std::memcmp(title.layout.file() + 0xb0 + 8 * section, &title.whole[0xb0 + 8 * section], 8));
    }
}
// What is added to the painting begins and ends at the painting's own rows; an enlarged patch ends below them, unseen.
void PaintingHeights() {
    Continued title;
    float least = 0, most = 0;
    for (const Quad& quad : Of(Frame(title.layout), kPainting)) {
        if (!quad.added) continue;
        least = std::min(least, quad.at[0][1]);
        most = std::max(most, quad.at[1][1]);
        CHECK(quad.at[0][1] >= -309.6f * kScale && quad.at[3][1] == quad.at[0][1]);
    }
    CHECK(least <= -309.4f * kScale && most >= 308.9f * kScale);
}
// Every group of rubble that stands on the ground reaches the lower edge of the picture.
void RubbleHeights() {
    Continued title;
    for (const size_t element : kRubble) {
        float most = 0;
        for (const Quad& quad : Of(Frame(title.layout), element)) {
            if (quad.added) most = std::max({most, quad.at[1][1], quad.at[2][1]});
        }
        CHECK(most >= 540);
    }
}
void AddedUnder(std::initializer_list<size_t> elements) {
    Continued title;
    for (const size_t element : elements) {
        bool original = false, added = false;
        for (const Quad& quad : Of(Frame(title.layout), element)) {
            CHECK(!quad.added || !original);
            original = !quad.added;
            added |= quad.added;
        }
        CHECK(added && original);
    }
}
void PaintingAddedUnder() { AddedUnder({kPainting}); }
void RubbleAddedUnder() { AddedUnder({kLeftRubble, kRightRubble, kSlope, kPole}); }
void AddedColoursOwn() {
    Continued title;
    for (const size_t element : kExtended) {
        for (uint32_t i = title.layout.First(element); i < title.layout.First(element) + title.layout.Count(element); ++i) {
            const uint8_t* const sprite = title.layout.SpriteAt(i);
            const bool added = Layout::Read<uint32_t>(sprite + 16) >= title.layout.originals();
            CHECK((Layout::Read<uint16_t>(sprite + 14) >= title.layout.originals()) == added);
            CHECK((Layout::Read<uint16_t>(sprite + 12) >= title.layout.originals()) == added);
        }
    }
}
void HeaderAndTransforms() {
    Continued title;
    CHECK(!std::memcmp(title.layout.file(), title.whole.data(), 0x50));
    CHECK(!std::memcmp(title.layout.file() + 0x80, &title.whole[0x80], 0x30));
    CHECK(Layout::Read<uint16_t>(title.layout.file() + 0x62) == kElements);
}

// --------------------------------------------------------------------- 031-045: every width ---

template <int width, int height> void Width() {
    Fresh fresh;
    Layout layout;
    const Frames frames = FramesAt(layout, {width, height});
    Clean(PictureRule(frames));
    double least = 0, most = 0;
    for (const Quad& quad : frames.after) {
        if (quad.element != kPainting) continue;
        for (const auto& point : quad.at) {
            least = std::min(least, double(point[0]));
            most = std::max(most, double(point[0]));
        }
    }
    CHECK(least <= -frames.half && most >= frames.half);
}

// ------------------------------------------------------- 046-060: colour, transparency, continuity ---

void PaintingKeepsColour() {
    Continued title(kWidestCanvas);
    for (const Quad& quad : Of(Frame(title.layout), kPainting)) {
        // Its own colours, or the haze's: a little warmer than white.
        for (const auto& c : quad.colour) CHECK(c[0] >= 245 && c[1] >= 237 && c[2] >= 224 && c[0] >= c[1] && c[1] >= c[2]);
    }
}
void PaintingAreasInside() {
    Continued title(kWidestCanvas);
    for (const Quad& quad : Frame(title.layout)) {
        if (quad.element != kPainting || !quad.added) continue;
        const float u = (quad.uv[0][0] + quad.uv[2][0]) / 2, v = (quad.uv[0][1] + quad.uv[1][1]) / 2;
        const bool inside = std::ranges::any_of(kTiles, [&](const auto& t) {
            return u * 4096 >= t[4] && u * 4096 <= t[5] && v * 4096 >= t[6] && v * 4096 <= t[7];
        });
        CHECK(inside);
    }
}
// The strips over the joins: full at the cut, gone at their outer end.
void FadeEnds() {
    Continued title;
    for (const size_t element : {size_t(kLeftRubble), size_t(kRightRubble), size_t(kSlope)}) {
        int full = 0, gone = 0;
        for (const Quad& quad : Of(Frame(title.layout), element)) {
            const bool left = quad.at[0][0] < 0;
            for (const int corner : {0, 1, 2, 3}) {
                if (!quad.added || quad.colour[0][3] == quad.colour[3][3]) continue;
                const bool outer = left == (corner < 2);
                full += !outer && quad.colour[corner][3] == 255;
                gone += outer && quad.colour[corner][3] == 0;
            }
        }
        CHECK(full > 0 && gone > 0);
    }
}
void FadeFalls() {
    Continued title;
    for (const size_t element : {size_t(kLeftRubble), size_t(kRightRubble), size_t(kSlope)}) {
        for (const Quad& quad : Of(Frame(title.layout), element)) {
            if (!quad.added) continue;
            const bool left = quad.at[0][0] < 0;
            for (const auto& [a, b] : {std::pair{0, 3}, std::pair{1, 2}}) {
                CHECK(left ? quad.colour[a][3] <= quad.colour[b][3] : quad.colour[b][3] <= quad.colour[a][3]);
            }
        }
    }
}
void FadeKeepsColour() {
    Continued title;
    for (const Quad& quad : Frame(title.layout)) {
        if (!quad.added || quad.element == kPainting) continue;
        for (const auto& colour : quad.colour) CHECK(colour[0] == colour[1] && colour[1] == colour[2] && colour[0] > 0);
    }
}
void NoSeam(int canvas, std::initializer_list<double> junctions) {
    Continued title(canvas);
    Problems problems;
    for (const double junction : junctions) AskSeam(problems, Frame(title.layout), junction);
    Clean(problems);
}
void LeftSeam() { NoSeam(kCanvas, {kEdges[0]}); }
void RightSeam() { NoSeam(kCanvas, {kEdges[1]}); }
void WidestSeams() { NoSeam(kWidestCanvas, {kEdges[0], kEdges[1]}); }
void RubbleJoins() {
    Continued title;
    Problems problems;
    AskJoins(problems, Frame(title.layout));
    problems.erase("step");
    Clean(problems);
}
// Across the painting's edge the art goes on as it was.
void EdgeGoesOn() {
    Continued title;
    for (const double edge : kEdges) {
        const Canvas strip = Paint(Of(Frame(title.layout), kPainting), edge - 6, edge + 6, -400, 400, 1);
        for (int y = 0; y < strip.height; ++y) CHECK(Difference(strip.At(4, y), strip.At(7, y)) < 0.03f);
    }
}
void NoneAdded(uint8_t texture) {
    Continued title(kWidestCanvas);
    for (const Quad& quad : Frame(title.layout)) CHECK(!quad.added || quad.texture != texture);
}
void NoCloudCopies() { NoneAdded(1); }
void NoParticleCopies() { NoneAdded(5); }
void NoTextCopies() { NoneAdded(4); }
void PiecesStandUpright() {
    Continued title;
    for (const Quad& quad : Frame(title.layout)) {
        if (!quad.added || quad.element == kPole) continue; // the pole leans, and one of its tiles lies on its side
        CHECK(quad.at[0][1] < quad.at[1][1] && quad.at[0][0] == quad.at[1][0] && quad.at[3][0] == quad.at[2][0]);
        CHECK(quad.uv[0][1] < quad.uv[1][1]);
    }
}

// ---------------------------------------------- 061-075: the robot, the figure, the logo and the texts ---

void Markers(TsrSize target, const char* about) {
    Fresh fresh;
    Layout layout;
    const Frames frames = FramesAt(layout, target);
    Problems problems;
    AskMarkers(problems, frames.original, frames.made);
    std::erase_if(problems, [&](const std::string& problem) { return !problem.starts_with(about); });
    Clean(problems);
}
void RobotOnce() { Markers(kWide, "robot"); }
void FigureOnce() { Markers(kWide, "figure"); }
void RobotWidest() { Markers(kWidest, "robot"); }
void FigureWidest() { Markers(kWidest, "figure"); }
void LogoStays() { Markers(kWidest, "logo"); }
void PromptStays() { Markers(kWidest, "prompt"); }
void TextsStay(int canvas) {
    Fresh fresh;
    Layout layout;
    const auto texts = [&] {
        std::vector<std::array<std::array<float, 2>, 4>> at;
        for (const Quad& quad : Frame(layout)) {
            if (quad.texture == 4) at.push_back(quad.at);
        }
        return at;
    };
    const auto before = texts();
    REQUIRE(layout.Show(canvas) == TITLE_ART_SHOWN);
    CHECK(before.size() == 3 && texts() == before);
}
void TextsWide() { TextsStay(kCanvas); }
void TextsWidest() { TextsStay(kWidestCanvas); }
// Nothing the painting's added parts sample holds the robot or what stands in the middle.
void NoSourceInTheMiddle() {
    Continued title(5760);
    for (const Quad& quad : Of(Frame(title.layout), kPainting)) {
        if (!quad.added) continue;
        const float u = (quad.uv[0][0] + quad.uv[2][0]) / 2 * 4096, v = (quad.uv[0][1] + quad.uv[1][1]) / 2 * 4096;
        for (const auto& t : kTiles) {
            if (u < t[4] || u > t[5] || v < t[6] || v > t[7]) continue;
            const float x = t[0] / 2.f + (u - t[4]) / (t[5] - t[4]) * (t[1] - t[0]) / 2.f;
            const float y = t[2] / 2.f + (v - t[6]) / (t[7] - t[6]) * (t[3] - t[2]) / 2.f;
            CHECK(x <= -200 || x >= 238 || y <= -200);
        }
    }
}
void OnlyCutRubble() {
    Continued title;
    CHECK(title.layout.Count(kLeftRubble) == 3 + kLeftPieces && title.layout.Count(kRightRubble) == 3 + kRightPieces);
    CHECK(title.layout.Count(kSlope) == 1 + kSlopePieces && title.layout.Count(kPole) == 1 + kPolePieces);
}
void FlatNotAdded() {
    Continued title;
    for (const size_t element : {size_t(kLeftRubble), size_t(kRightRubble)}) {
        for (uint32_t i = title.layout.First(element); i < title.layout.First(element) + title.layout.Count(element); ++i) {
            const uint8_t* const sprite = title.layout.SpriteAt(i);
            CHECK(sprite[5] != kPlain || Layout::Read<uint32_t>(sprite + 16) < title.layout.originals());
        }
    }
}
void RobotNotInCopies(int channel_robot) {
    Continued title(kWidestCanvas);
    std::vector<Quad> added = Frame(title.layout);
    std::erase_if(added, [](const Quad& quad) { return !quad.added; });
    const Canvas canvas = Paint(added, -kWidestCanvas / 2.0, kWidestCanvas / 2.0);
    CHECK(Find(canvas, kMarkers[channel_robot]).pixels == 0);
}
void NoRobotCopied() { RobotNotInCopies(0); }
void NoFigureCopied() { RobotNotInCopies(1); }
void CloudsAndParticlesKept() {
    Continued title;
    for (const size_t e : {size_t(kClouds), size_t(kLettering), size_t(kParticles)}) {
        CHECK(title.layout.First(e) == Layout::Read<uint32_t>(&title.elements[e * kElementBytes + 16]));
        CHECK(title.layout.Count(e) == Layout::Read<uint16_t>(&title.elements[e * kElementBytes + 22]));
    }
}
void SameCentre() {
    Fresh fresh;
    Layout layout;
    Problems problems;
    const Frames frames = FramesAt(layout, kWidest);
    AskCentre(problems, frames.original, frames.made);
    Clean(problems);
}

// ---------------------------------------------------------- 076-090: through the hooks, frame by frame ---

void TitleFrame() {
    Hooked hooked;
    CHECK(hooked.Frame(true) == 0 && hooked.Now() == WIDE_TITLE && hooked.ContinuedNow());
}
void AfterTitle() {
    Hooked hooked;
    CHECK(hooked.Frame(true) == 0);
    for (int i = 0; i < 3; ++i) CHECK(std::abs(hooked.Frame(false) - kOriginal) < 0.001 && hooked.Now() == WIDE_ORIGINAL);
}
void BehindBlack() {
    Hooked hooked;
    Begin(hooked.game, false);
    hooked.Painting(hooked.layout);
    hooked.game.Queue(kBlackPanel);
    CHECK(std::abs(End(hooked.game, false) - kOriginal) < 0.001 && hooked.Now() == WIDE_CLOSED);
}
void IllustrationWins() {
    Hooked hooked;
    Begin(hooked.game, false);
    hooked.game.ShowIllustration(WIDE_SITE_ART_0);
    hooked.Painting(hooked.layout);
    CHECK(std::abs(End(hooked.game, false) - kOriginal) < 0.001 && hooked.Now() == WIDE_ILLUSTRATION);
}
void GameplayAfterTitle() {
    Hooked hooked;
    CHECK(hooked.Frame(true) == 0);
    Clean(WorldRule(hooked.game, hooked.original, kWide));
    CHECK(hooked.Now() == WIDE_WORLD);
}
void TitleAgain() {
    Hooked hooked;
    CHECK(hooked.Frame(true) == 0);
    const uint8_t* const table = hooked.layout.Table(4);
    CHECK(hooked.Frame(false, true) == 0 && hooked.Now() == WIDE_WORLD);
    CHECK(hooked.Frame(true) == 0 && hooked.Now() == WIDE_TITLE && hooked.layout.Table(4) == table);
}
void Reloaded() {
    Hooked hooked;
    Layout again;
    CHECK(hooked.Frame(true) == 0);
    // As Exit Game's labels are written into the continued layout.
    uint8_t* const edited = hooked.layout.Table(0) + hooked.layout.First(kVeil) * kColourBytes;
    const uint8_t own = *edited;
    *edited = uint8_t(own + 1);
    Begin(hooked.game, false);
    hooked.Painting(again);
    CHECK(End(hooked.game, false) == 0 && again.Table(4) == hooked.layout.Table(4) && again.Table(2) == hooked.layout.Table(2));
    CHECK(*edited == own);
}
void FromTheFirstFrame() {
    Hooked hooked;
    Begin(hooked.game, false);
    hooked.Draw(hooked.layout, kPainting, MatrixOf({kPainting, 2, 2, 60, 0})); // the opening layout, before it settles
    CHECK(End(hooked.game, false) == 0 && hooked.Now() == WIDE_TITLE);
}
void AnotherLayoutItsOwn() {
    Hooked hooked;
    Sprites layers = Layers();
    layers[kLeftRubble][0].y0 += 4;
    Layout other(layers);
    CHECK(hooked.Frame(true) == 0);
    Begin(hooked.game, false);
    hooked.Painting(other);
    CHECK(End(hooked.game, false) == 0 && other.Table(4) != hooked.layout.Table(4));
}
void ContinuedOnce() {
    Hooked hooked;
    CHECK(hooked.Frame(true) == 0);
    const Bytes once = hooked.layout.Bytes();
    CHECK(hooked.layout.Show(kWidestCanvas) == TITLE_ART_SHOWN && hooked.layout.Bytes() == once);
}
void NothingLeft() {
    Hooked hooked;
    for (int round = 0; round < 3; ++round) {
        CHECK(hooked.Frame(true) == 0);
        CHECK(std::abs(hooked.Frame(false) - kOriginal) < 0.001);
        CHECK(std::abs(hooked.Frame(false) - kOriginal) < 0.001);
    }
}
void NotAtOwnShape() {
    Hooked hooked({1920, 1080});
    const Bytes before = hooked.layout.Bytes();
    CHECK(hooked.Frame(true) == 0 && hooked.Now() != WIDE_TITLE);
    CHECK(hooked.layout.Bytes() == before);
}
void CountsTitleFrames() {
    Hooked hooked;
    for (int i = 0; i < 5; ++i) hooked.Frame(true);
    CHECK(wide_view_compositions().frames[WIDE_TITLE] == 5);
}
void Names() {
    CHECK(std::string_view(wide_composition_name(WIDE_TITLE)).find("title") != std::string_view::npos);
    for (int i = 0; i < WIDE_COMPOSITIONS; ++i) CHECK(*wide_composition_name(WideComposition(i)));
}
void VeilStillSpans() {
    Hooked hooked;
    const Matrix given = MatrixOf({kVeil, 2, 2, 0, 0});
    Begin(hooked.game, false);
    const Matrix queued = hooked.Draw(hooked.layout, kVeil, given);
    End(hooked.game, false);
    CHECK(Near(queued[0] * 480, Across(kWide), 1) && queued[5] == given[5]);
}

// --------------------------------------------- 091-105: the title files of the nine builds (official only) ---

// Runs `check` on each title layout of a build; SKIPPED where the files are not here.
void EachTitle(const GameBuild& build, const std::function<void(const official::Found&, const std::string& language)>& check) {
    std::string missing;
    for (const std::string& language : Languages(build)) {
        const About about(BuildKey(build) + " " + language);
        const official::Found found = official::Find(build, "GUI/title.mbs", {language});
        if (found.bytes.empty()) missing = found.why;
        else check(found, language);
    }
    if (!missing.empty()) Skip("GUI/title.mbs of " + BuildKey(build) + ": " + missing);
}
void ContinueReal(const Bytes& bytes, int canvas) {
    Fresh fresh;
    RealLayout title(bytes);
    std::array<Bytes, 4> before;
    const std::array<std::pair<int, size_t>, 4> tables{{{0, kColourBytes}, {1, kQuadBytes}, {2, kQuadBytes}, {4, kSpriteBytes}}};
    for (size_t i = 0; i < 4; ++i) before[i] = Records(title.Table(tables[i].first), title.Count(tables[i].first), tables[i].second);
    REQUIRE(title.Show(canvas) == TITLE_ART_SHOWN);
    const TitleArtReport report = title_art_report();
    CHECK(PaintingAdded(report.painting, canvas) && report.foreground == kRealRubble && report.elements == kRealElements);
    CHECK(report.particles == kRealPetals);
    for (size_t i = 0; i < 4; ++i) CHECK(!std::memcmp(title.Table(tables[i].first), before[i].data(), before[i].size()));
}
template <int index> void RealBuild() {
    EachTitle(BuildOf(kBuilds[index]), [](const official::Found& found, const std::string&) {
        for (const int canvas : {kCanvas, kWidestCanvas}) ContinueReal(found.bytes, canvas);
    });
}
void NineSupported() {
    CHECK(SupportedBuilds().size() == std::size(kBuilds));
    for (const char* key : kBuilds) CHECK(BuildKey(BuildOf(key)) == key);
}
void OwnLayouts() {
    EveryBuild([](const GameBuild& build, const official::Found& found, const std::string&) {
        const std::string key = BuildKey(build);
        CHECK(found.update == (key == "CUSA19610-1.02" || key == "CUSA10602-1.03" || key == "CUSA10602-1.04"));
    });
}
void TextAtlases() {
    std::string missing;
    for (const char* key : kBuilds) {
        const official::Found found = official::Find(BuildOf(key), "GUI/title.ftx");
        if (found.bytes.empty()) missing += std::string(key) + "; ";
        else CHECK(found.bytes.size() > 0x100000 && !std::memcmp(found.bytes.data(), "FTEX", 4));
    }
    if (!missing.empty()) Skip("no official GUI/title.ftx for " + missing);
}
void ExitGameAfter() {
    EveryBuild([](const GameBuild&, const official::Found& found, const std::string& language) {
        Fresh fresh;
        RealLayout title(found.bytes);
        REQUIRE(title.Show(kCanvas) == TITLE_ART_SHOWN);
        CHECK(PatchLoaded(title, language) == EXIT_GAME_PATCHED);
    });
}
void ExitGameBefore() {
    EveryBuild([](const GameBuild&, const official::Found& found, const std::string& language) {
        Fresh fresh;
        RealLayout title(found.bytes);
        REQUIRE(PatchLoaded(title, language) == EXIT_GAME_PATCHED);
        REQUIRE(title.Show(kCanvas) == TITLE_ART_SHOWN);
        CHECK(PaintingAdded(title_art_report().painting, kCanvas) && title_art_report().foreground == kRealRubble);
        CHECK(PatchLoaded(title, language) == EXIT_GAME_ALREADY);
    });
}
void RealReach() {
    EveryBuild([](const GameBuild&, const official::Found& found, const std::string&) {
        Fresh fresh;
        RealLayout title(found.bytes);
        REQUIRE(title.Show(kWidestCanvas) == TITLE_ART_SHOWN);
        const uint8_t* const element = title.Table(6) + kElementBytes;
        const uint32_t first = Layout::Read<uint32_t>(element + 16);
        float least = 0, most = 0;
        for (uint32_t i = first; i < first + Layout::Read<uint16_t>(element + 22); ++i) {
            const uint32_t position = Layout::Read<uint32_t>(title.Table(4) + i * kSpriteBytes + 16);
            for (int point = 1; point < 5; ++point) {
                const float x = Layout::Read<float>(title.Table(2) + position * kQuadBytes + 8 * point);
                least = std::min(least, x);
                most = std::max(most, x);
            }
        }
        CHECK(least * kScale + 2 <= -kWidestCanvas / 2.0 && most * kScale + 2 >= kWidestCanvas / 2.0);
    });
}

// ----------------------------------------------- 106-120: memory, the cache, the cost and the renderers ---

const void* blocked = nullptr;
int asked = 0;
int Guarded(const void* start, uint64_t size) {
    ++asked;
    const uint8_t* const at = static_cast<const uint8_t*>(start);
    const uint8_t* const no = static_cast<const uint8_t*>(blocked);
    return (!no || !(no >= at && no < at + size)) && Readable(start, size);
}
void UnreadableTable() {
    for (const int section : {0, 1, 2, 4, 6}) {
        Fresh fresh;
        Layout layout;
        const Bytes before = layout.Bytes();
        blocked = layout.Table(section);
        CHECK(ShowWith(layout.file(), layout.Element(kPainting), kCanvas, Guarded) != TITLE_ART_SHOWN);
        blocked = nullptr;
        CHECK(layout.Bytes() == before);
    }
}
// The address of the last table ends the header; a file cut before it is not looked into.
void CutHeader() {
    for (const size_t end : {size_t(0x100), size_t(0x107)}) {
        Fresh fresh;
        Layout layout;
        const Bytes before = layout.Bytes();
        blocked = layout.file() + end;
        CHECK(ShowWith(layout.file(), layout.Element(kPainting), kCanvas, Guarded) == TITLE_ART_OTHER);
        blocked = nullptr;
        CHECK(layout.Bytes() == before);
    }
}
void TablesPastTheHeader() {
    for (const uint8_t version : {6, 7, 8}) {
        Fresh fresh;
        const Layout layout(Layers(), version);
        const size_t whole = layout.Bytes().size();
        for (int section = 0; section < 11; ++section) {
            const uint8_t* const table = layout.Table(section);
            CHECK(table >= layout.file() + kTablesAt + 11 * 8 && table < layout.file() + whole);
        }
    }
}
void RubbleIndexOutside() {
    for (const size_t field : {size_t(12), size_t(14), size_t(16)}) {
        Fresh fresh;
        Layout layout;
        uint8_t* const sprite = layout.SpriteAt(layout.First(kLeftRubble));
        const uint16_t wrong = 0x7000;
        std::memcpy(sprite + field, &wrong, 2);
        CHECK(layout.Show(kCanvas) == TITLE_ART_SHOWN && title_art_report().foreground == kRubbleAdded - kLeftPieces);
    }
}
void PaintingIndexOutside() {
    Fresh fresh;
    Layout layout;
    const uint32_t wrong = 0x7000;
    std::memcpy(layout.SpriteAt(layout.First(kPainting)) + 16, &wrong, 4);
    Refused(layout, kUnknownPainting);
}
void CountsOutside() {
    for (const auto& [place, value] : {std::pair<size_t, uint32_t>{0x50, 0x100000}, {0x50, 0}}) {
        Fresh fresh;
        Layout layout;
        layout.Put<uint32_t>(place, value);
        Refused(layout, "a record count is out of range");
    }
}
void NoPaintingElement() {
    Fresh fresh;
    Layout layout;
    layout.Put<uint16_t>(0x62, 1);
    Refused(layout, "a record count is out of range");
}
void RangeOutside() {
    Fresh fresh;
    Layout layout;
    const uint16_t wrong = 2000;
    std::memcpy(layout.Element(kLeftRubble) + 22, &wrong, 2);
    CHECK(layout.Show(kCanvas) == TITLE_ART_SHOWN && title_art_report().foreground == kRubbleAdded - kLeftPieces && layout.Count(kLeftRubble) == wrong);
}
void CacheFull() {
    Fresh fresh;
    std::vector<std::unique_ptr<Layout>> layouts;
    for (int i = 0; i < 9; ++i) {
        Sprites layers = Layers();
        layers[kVeil][0].colour[0] = uint8_t(i);
        layouts.push_back(std::make_unique<Layout>(layers));
        CHECK(layouts.back()->Show(kCanvas) == (i < 8 ? TITLE_ART_SHOWN : TITLE_ART_REFUSED));
    }
    CHECK(layouts.back()->SpriteCount() == layouts.back()->originals());
}
void Sections() {
    Continued title;
    for (const int section : {0, 1, 2, 4}) {
        uint64_t bytes = 0;
        CHECK(title_art_section(title.layout.Table(section), &bytes) == section && bytes > 0);
    }
    CHECK(title_art_section(title.layout.Table(6), nullptr) == -1 && title_art_section(nullptr, nullptr) == -1);
    CHECK(title_art_section(title.layout.file(), nullptr) == -1);
}
void ReadWhileWritten() {
    Fresh fresh;
    std::vector<std::unique_ptr<Layout>> layouts;
    for (int i = 0; i < 8; ++i) {
        Sprites layers = Layers();
        layers[kVeil][0].colour[1] = uint8_t(i);
        layouts.push_back(std::make_unique<Layout>(layers));
    }
    std::atomic<bool> done{false};
    std::atomic<int> wrong{0};
    std::thread reader([&] {
        while (!done) {
            for (const auto& layout : layouts) {
                uint64_t at, bytes = 0;
                __atomic_load(reinterpret_cast<const uint64_t*>(layout->file() + 0xb0 + 8 * 4), &at, __ATOMIC_ACQUIRE);
                const int section = title_art_section(reinterpret_cast<const void*>(at), &bytes);
                wrong += section != -1 && (section != 4 || bytes == 0);
            }
        }
    });
    for (const auto& layout : layouts) CHECK(layout->Show(kCanvas) == TITLE_ART_SHOWN);
    done = true;
    reader.join();
    CHECK(wrong == 0);
}
int Asks(Layout& layout, int canvas) {
    asked = 0;
    ShowWith(layout.file(), layout.Element(kPainting), canvas, Guarded);
    return asked;
}
void ShownCostsOneLook() {
    Continued title;
    for (int i = 0; i < 100; ++i) CHECK(Asks(title.layout, kCanvas) == 1);
}
void OtherFilesCostOneLook() {
    Fresh fresh;
    Layout other(Layers(), 7, "menu.mbs");
    CHECK(Asks(other, kCanvas) == 1);
}
void OwnShapeCostsNothing() {
    Fresh fresh;
    Layout layout;
    CHECK(Asks(layout, 1920) == 0);
}
void ExtendedReadByHooks() {
    Hooked hooked;
    for (int i = 0; i < 3; ++i) CHECK(hooked.Frame(true) == 0);
    const WideHookCounts counts = wide_view_hook_counts();
    CHECK(counts.layers[WIDE_LAYER_INVALID] == 0 && counts.layers[WIDE_LAYER_PICTURE_KEPT] >= 3);
}
// Every renderer covers the sides from what the frame tells, through the same placement of the picture.
void NoCoverForTheTitle() {
    Hooked hooked;
    const float kept = float(hooked.Frame(true));
    for (const TsrSize window : {TsrSize{3440, 1440}, {1920, 1080}, {1920, 810}, {5120, 1440}}) {
        CHECK(!TsrPicture::Cover(kWide.width, kWide.height, window.width, window.height, false, kept).any);
    }
    const float after = float(hooked.Frame(false));
    CHECK(TsrPicture::Cover(kWide.width, kWide.height, 3440, 1440, false, after).any);
}
void PassesUnchanged() {
    for (const TsrSize window : {TsrSize{3414, 1440}, {1920, 810}, {2560, 1080}}) {
        const OpenGL::PostPlan plan = OpenGL::PlanPicture(false, false, false, kWide.width, kWide.height, window.width, window.height);
        CHECK(!plan.Any() && plan.width == kWide.width && plan.height == kWide.height);
    }
}

// ------------------------------------------------------ 151-160: what the sides look like, at every shape ---

constexpr TsrSize kUltraWide{2560, 1080}, kSuperWide{7680, 1440}; // 21:9, and wider than 32:9
Problems Quality(TsrSize target) {
    Fresh fresh;
    Layout layout;
    return QualityRule(FramesAt(layout, target));
}
void Free(TsrSize target, std::initializer_list<const char*> from) {
    Problems found = Quality(target), wrong;
    for (const char* problem : from) {
        if (found.contains(problem)) wrong.insert(problem);
    }
    Clean(wrong);
}
void SmoothWide() { Free(kUltraWide, {"vertical line", "horizontal line"}); }
void SmoothWidest() { Free(kWidest, {"vertical line", "horizontal line"}); }
void ShapesWide() { Free(kUltraWide, {"stretched"}); }
void ShapesWidest() { Free(kWidest, {"stretched"}); }
void NotReflectedWide() { Free(kUltraWide, {"reflected"}); }
void NotReflectedWidest() { Free(kWidest, {"reflected"}); }
void SidesDiffer() { Free(kWidest, {"sides symmetric"}); }
void NotRepeated() { Free(kWidest, {"repeated"}); }
void WiderStill() { Clean(Quality(kSuperWide)); }
void WiderStillCovered() {
    Fresh fresh;
    Layout layout;
    Clean(PictureRule(FramesAt(layout, kSuperWide)));
}

// ------------------------------------------------------------ 161-170: joins, gradients and texture areas ---

void JoinOf(size_t element, double cut, double top, double bottom) {
    Continued title;
    Problems problems;
    AskJoin(problems, Frame(title.layout), element, cut, top * kScale, bottom * kScale);
    Clean(problems);
}
void PileJoin() { JoinOf(kLeftRubble, kCuts[0], 160, 300); }
void SlopeJoin() { JoinOf(kSlope, kCuts[0], 202, 303); }
void MoundJoin() { JoinOf(kRightRubble, kCuts[1], 72, 215); }
void FadedAreBlended() {
    Continued title(kWidestCanvas);
    int faded = 0;
    for (const Quad& quad : Frame(title.layout)) {
        const bool full = std::ranges::all_of(quad.colour, [](const auto& c) { return c[3] == 0xff; });
        if (!quad.added || full) continue;
        CHECK(!quad.solid);
        ++faded;
    }
    CHECK(faded > 50);
}
// The band of light over the picture goes on past 16:9 in its own colour, without a step, and goes out.
void LightGoesOn() {
    Continued title(kWidestCanvas);
    const std::vector<Quad> band = Frame(title.layout, {{kGlow, kScale, kScale, 0, 0}});
    REQUIRE(band.size() == 1 + kGlowPieces);
    for (const Quad& quad : band) {
        CHECK(quad.light);
        for (const auto& c : quad.colour) CHECK(c[0] == 0xff && c[1] == 128 && c[2] == 64 && (c[3] == 48 || (quad.added && !c[3])));
    }
    const Canvas light = Paint(band, -1400, 1400, 100, 101, 1);
    for (int x = 1; x < light.width; ++x) CHECK(std::abs(light.At(x, 0)[0] - light.At(x - 1, 0)[0]) < 0.01f);
    CHECK(light.At(400, 0)[0] > 0.1f && light.At(0, 0)[0] == 0 && light.At(light.width - 1, 0)[0] == 0);
}
void FadesAndLight() {
    FadedAreBlended();
    LightGoesOn();
}
void SolidIsFull() {
    Continued title(kWidestCanvas);
    int solid = 0;
    for (const Quad& quad : Frame(title.layout)) {
        if (!quad.added || !quad.solid) continue;
        CHECK(quad.texture == 0);
        for (const auto& c : quad.colour) CHECK(c[3] == 0xff);
        ++solid;
    }
    CHECK(solid > 10);
}
// The opening pans the layers: at every moment of it the sides are covered and 16:9 is the original's.
void WholeOpening() {
    Fresh fresh;
    Layout before, after;
    REQUIRE(after.Show(kWidestCanvas) == TITLE_ART_SHOWN);
    for (const float gone : {0.f, 0.2f, 0.45f, 0.7f, 0.9f, 1.f}) {
        const About about(Text("%d%% of the opening", int(gone * 100)));
        const std::vector<Placed> placed = OpeningTitle(gone);
        const Canvas original = Paint(Frame(before, placed), -1920, 1920), made = Paint(Frame(after, placed), -1920, 1920);
        Problems problems;
        AskCentre(problems, original, made);
        AskSides(problems, made);
        Clean(problems);
    }
}
// At no moment of the opening does an added quad come further into 16:9 than under the cut piece's own opaque end.
void AddedStaysOutside() {
    Continued title(kWidestCanvas);
    for (int step = 0; step <= 50; ++step) {
        for (const Quad& quad : Frame(title.layout, OpeningTitle(float(step) / 50))) {
            if (!quad.added) continue;
            const auto [low, high] = std::ranges::minmax(quad.at | std::views::transform([](const auto& p) { return p[0]; }));
            CHECK(high <= -958.7f || low >= 958.7f);
        }
    }
}
void AreasInsideTiles() {
    Continued title(5760);
    for (const Quad& quad : Of(Frame(title.layout), kPainting)) {
        if (!quad.added) continue;
        const float u = (quad.uv[0][0] + quad.uv[2][0]) * 2048, v = (quad.uv[0][1] + quad.uv[2][1]) * 2048;
        const auto tile = std::ranges::find_if(kTiles, [&](const auto& t) { return u >= t[4] && u <= t[5] && v >= t[6] && v <= t[7]; });
        REQUIRE(tile != std::end(kTiles));
        for (const auto& uv : quad.uv) {
            CHECK(uv[0] * 4096 >= (*tile)[4] + 0.98f && uv[0] * 4096 <= (*tile)[5] - 0.98f);
            CHECK(uv[1] * 4096 >= (*tile)[6] + 0.98f && uv[1] * 4096 <= (*tile)[7] - 0.98f);
        }
    }
}
void PiecesInsideTheirTexture() {
    Continued title;
    for (const Quad& quad : Frame(title.layout)) {
        if (!quad.added) continue;
        for (const auto& uv : quad.uv) CHECK(uv[0] >= 0 && uv[0] <= 1 && uv[1] >= 0 && uv[1] <= 1);
    }
}
// Where two cells of a patch share a corner they agree on its opacity, so no fade breaks at the lines it is cut along.
void FadesMeet() {
    Continued title(kWidestCanvas);
    const std::vector<Quad> quads = Of(Frame(title.layout), kPainting);
    int met = 0;
    for (size_t i = 0; i + 1 < quads.size(); ++i) {
        const Quad &above = quads[i], &below = quads[i + 1];
        if (!above.added || !below.added || above.at[1] != below.at[0] || above.at[2] != below.at[3]) continue;
        CHECK(above.colour[1] == below.colour[0] && above.colour[2] == below.colour[3]);
        ++met;
    }
    CHECK(met > 50);
}

// --------------------------------------------------------------- 171-180: petals, the opening and the fade ---

struct Flown {
    Fresh fresh;
    Paths paths;
    Layout layout;
    TitleArtResult result;
    explicit Flown(Paths given, uint8_t version = 7)
        : paths(std::move(given)), layout(Layers(), version, "title.mbs", paths), result(layout.Show(kCanvas)) {
        CHECK(result == TITLE_ART_SHOWN);
    }
};
void PetalsFade() {
    const Flown flown(Petals());
    Problems problems;
    AskPetals(problems, flown.layout, flown.paths);
    Clean(problems);
    CHECK(title_art_report().particles == 6);
}
void PetalsFadeSteadily() {
    const Flown flown({Petal(-700, 700, 71)});
    int last = -1;
    for (int k = 0; k < 10; ++k) {
        CHECK(flown.layout.Opacity(k) > last && flown.layout.Opacity(k) == flown.layout.Opacity(70 - k));
        last = flown.layout.Opacity(k);
    }
}
void PetalStartsInside() {
    const Flown flown({Petal(-200, 560, 40)});
    for (int k = 0; k < 30; ++k) CHECK(flown.layout.Opacity(k) == 0x96);
    CHECK(flown.layout.Opacity(39) == 0);
}
void LargerThingsKept() {
    const Flown flown({Petal(-700, 700, 71, 0x96, 1), Petal(-700, 700, 12)}); // 75 units large, and a way of a few keyframes
    CHECK(title_art_report().particles == 0);
    for (size_t k = 0; k < 71 + 12; ++k) CHECK(flown.layout.Opacity(k) == 0x96);
}
void SharedTransformKept() {
    Paths paths{Petal(-560, 540, 45), Petal(-100, 100, 21)};
    paths[1][10].transform = 0; // the first path's outermost one, used in the middle of another way
    const Flown flown(paths);
    CHECK(flown.layout.Opacity(0) == 0x96 && flown.layout.Opacity(44) == 0);
}
void FadedOnceOnly() {
    Fresh fresh;
    Layout layout;
    const Bytes original = layout.Bytes();
    const auto opacities = [&] {
        std::vector<int> all;
        for (size_t k = 0; k < 90; ++k) all.push_back(layout.Opacity(k));
        return all;
    };
    REQUIRE(layout.Show(kCanvas) == TITLE_ART_SHOWN);
    const std::vector<int> once = opacities();
    // The game loads the header and the sprites again but keeps these transforms.
    std::memcpy(layout.file(), original.data(), 0x100);
    std::memcpy(layout.Table(6), &original[size_t(layout.Table(6) - layout.file())], kElements * kElementBytes);
    REQUIRE(layout.Show(kCanvas) == TITLE_ART_SHOWN);
    CHECK(opacities() == once && title_art_cost().made == 1 && title_art_cost().reused == 1);
}
const void* unreadable = nullptr;
int WithoutOne(const void* start, uint64_t size) { return start != unreadable && Readable(start, size); }
void MotionUnreadable() {
    for (const int section : {7, 8, 10}) {
        Fresh fresh;
        Layout layout;
        unreadable = layout.Table(section);
        CHECK(ShowWith(layout.file(), layout.Element(kPainting), kCanvas, WithoutOne) == TITLE_ART_SHOWN);
        CHECK(title_art_report().particles == 0 && layout.Opacity(0) == 0x96);
    }
}
void MotionOutside() {
    Fresh fresh;
    Layout layout;
    const uint32_t element = 0x7fffffff;
    const uint16_t transform = 0xffff, range[2] = {0xfff0, 0xffff};
    std::memcpy(layout.KeyAt(3), &element, 4);
    std::memcpy(layout.KeyAt(20) + 4, &transform, 2);
    std::memcpy(layout.Table(10) + kLayerBytes, range, 4);
    CHECK(layout.Show(kCanvas) == TITLE_ART_SHOWN && title_art_report().particles >= 0);
}
template <uint8_t version> bool FadesIn() {
    const Flown flown(Petals(), version);
    return title_art_report().particles == 6 && flown.layout.Opacity(0) == 0;
}
void PetalsEveryVersion() { CHECK(FadesIn<6>() && FadesIn<7>() && FadesIn<8>()); }
void UnderTheVeil() {
    Hooked hooked;
    for (const float gone : {0.f, 0.5f, 1.f}) {
        Begin(hooked.game, false);
        hooked.Draw(hooked.layout, kPainting, MatrixOf(OpeningTitle(gone)[0]));
        hooked.Draw(hooked.layout, kVeil, MatrixOf({kVeil, 2, 2, 0, 0})); // the fade from black over the painting
        const double kept = End(hooked.game, false);
        CHECK(hooked.ContinuedNow());
        CHECK((hooked.Now() == WIDE_TITLE && kept == 0) || (hooked.Now() == WIDE_CLOSED && std::abs(kept - kOriginal) < 0.001));
    }
    CHECK(hooked.Frame(true) == 0 && hooked.Now() == WIDE_TITLE);
}

// -------------------------------- 181-190: New Game, Load Game, Continue, Options, Exit Game and back again ---

const SpriteLayer kMenuText{.sprites = {{4}}, .part = "menu", .bounds = {-420, 120, 420, 420}};
const SpriteLayer kScreen{.sprites = {{0}, {2}}, .part = "scene"}; // a picture of a screen's own over the whole canvas
// A frame of the title with a menu's texts over it, as New Game, Load Game, Options and Exit Game are asked for.
void OverTheTitle(Hooked& hooked, int texts) {
    Begin(hooked.game, false);
    hooked.Painting(hooked.layout);
    for (int i = 0; i < texts; ++i) hooked.game.Queue(kMenuText);
    CHECK(End(hooked.game, false) == 0 && hooked.Now() == WIDE_TITLE);
}
void Elsewhere(Hooked& hooked) {
    Begin(hooked.game, false);
    hooked.game.Queue(kScreen);
    hooked.game.Queue(kMenuText);
    CHECK(End(hooked.game, false) > 0 && hooked.Now() != WIDE_TITLE);
}
void NewGame() {
    Hooked hooked;
    OverTheTitle(hooked, 1);
    OverTheTitle(hooked, 3);
    Begin(hooked.game, false);
    hooked.Painting(hooked.layout);
    hooked.game.Queue(kBlackPanel);
    End(hooked.game, false);
    CHECK(hooked.Now() == WIDE_CLOSED);
    Clean(WorldRule(hooked.game, hooked.original, kWide));
    CHECK(title_art_cost().made == 1);
}
void LoadGameOverTitle() {
    Hooked hooked;
    for (int frame = 0; frame < 3; ++frame) OverTheTitle(hooked, 6);
}
void LoadGameOwnScreen() {
    Hooked hooked;
    OverTheTitle(hooked, 1);
    for (int frame = 0; frame < 3; ++frame) Elsewhere(hooked);
    OverTheTitle(hooked, 1); // cancelled
    CHECK(title_art_cost().made == 1 && title_art_cost().reused == 0);
}
void ContinueGame() {
    Hooked hooked;
    OverTheTitle(hooked, 1);
    Clean(WorldRule(hooked.game, hooked.original, kWide));
    CHECK(hooked.Now() == WIDE_WORLD);
    Elsewhere(hooked);
}
void OptionsAndBack() {
    Hooked hooked;
    for (int round = 0; round < 4; ++round) {
        OverTheTitle(hooked, 8);
        Elsewhere(hooked);
        OverTheTitle(hooked, 1);
    }
    CHECK(title_art_cost().made == 1 && title_art_cost().bytes > 0);
}
// Exit Game's labels go into the layout after it is continued: they stay as long as this layout is shown.
void ExitGameKept() {
    Hooked hooked;
    OverTheTitle(hooked, 1);
    uint8_t* const label = hooked.layout.Table(0) + hooked.layout.First(kLettering) * kColourBytes;
    *label = 0x12;
    for (int frame = 0; frame < 5; ++frame) OverTheTitle(hooked, 1);
    CHECK(*label == 0x12);
}
void SeveralReturns() {
    Fresh fresh;
    std::vector<std::unique_ptr<Layout>> loaded; // the game loads the file anew each time
    size_t bytes = 0;
    for (int round = 0; round < 20; ++round) {
        loaded.push_back(std::make_unique<Layout>());
        CHECK(loaded.back()->Show(kCanvas) == TITLE_ART_SHOWN);
        if (!round) bytes = title_art_cost().bytes;
    }
    CHECK(title_art_cost().made == 1 && title_art_cost().reused == 19 && title_art_cost().bytes == bytes);
}
// Leave through Exit Game, start again and come back, with the real labels of every build and language.
void ExitGameAndBack() {
    EveryBuild([](const GameBuild&, const official::Found& found, const std::string& language) {
        Fresh fresh;
        for (const bool patched_first : {false, true, false}) {
            RealLayout title(found.bytes);
            if (patched_first) REQUIRE(PatchLoaded(title, language) == EXIT_GAME_PATCHED);
            RealLayout reference(found.bytes);
            if (patched_first) REQUIRE(PatchLoaded(reference, language) == EXIT_GAME_PATCHED);
            REQUIRE(title.Show(kCanvas) == TITLE_ART_SHOWN);
            for (const auto& [section, size] : {std::pair{0, kColourBytes}, {1, kQuadBytes}, {2, kQuadBytes}, {4, kSpriteBytes}}) {
                CHECK(!std::memcmp(title.Table(section), reference.Table(section), reference.Count(section) * size));
            }
            if (!patched_first) REQUIRE(PatchLoaded(title, language) == EXIT_GAME_PATCHED);
        }
    });
}
void AnotherResolution() {
    Fresh fresh;
    Layout wide, widest;
    REQUIRE(wide.Show(kCanvas) == TITLE_ART_SHOWN && widest.Show(kWidestCanvas) == TITLE_ART_SHOWN);
    CHECK(title_art_cost().made == 2 && widest.Count(kPainting) > wide.Count(kPainting) && widest.Table(4) != wide.Table(4));
}
// F11 and another window size keep the canvas, and with it the layout; only the picture is placed anew.
void FullScreenAndBack() {
    Hooked hooked;
    OverTheTitle(hooked, 1);
    const Bytes once = hooked.layout.Bytes();
    for (const TsrSize window : {TsrSize{3440, 1440}, {1920, 810}, {3440, 1440}, {1280, 540}}) {
        OverTheTitle(hooked, 1);
        CHECK(!TsrPicture::Cover(kWide.width, kWide.height, window.width, window.height, false, 0).any);
    }
    CHECK(hooked.layout.Bytes() == once && title_art_cost().made == 1);
}

// -------------------------------------------- 191-200: what it costs, what fails, and the same everywhere ---

double Milliseconds(const std::function<void()>& work) {
    const auto start = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
// Measured on the largest title of the nine builds that is here, else on the made-up one. The limits are far above what the
// work needs: they catch a change of its order, not a slow computer.
void CostMeasured() {
    Fresh fresh;
    Bytes largest;
    for (const char* key : kBuilds) {
        const GameBuild& build = BuildOf(key);
        for (const std::string& language : Languages(build)) {
            official::Found found = official::Find(build, "GUI/title.mbs", {language});
            if (found.bytes.size() > largest.size()) largest = std::move(found.bytes);
        }
    }
    std::unique_ptr<RealLayout> real, again;
    Layout own, reloaded;
    if (!largest.empty()) real = std::make_unique<RealLayout>(largest), again = std::make_unique<RealLayout>(largest);
    const auto show = [&](bool second) { return real ? (second ? *again : *real).Show(kWidestCanvas) : (second ? reloaded : own).Show(kWidestCanvas); };
    const double made = Milliseconds([&] { CHECK(show(false) == TITLE_ART_SHOWN); });
    const TitleArtReport report = title_art_report();
    const double reused = Milliseconds([&] { CHECK(show(true) == TITLE_ART_SHOWN); });
    const double frames = Milliseconds([&] { for (int i = 0; i < 10000; ++i) show(false); });
    const TitleArtCost cost = title_art_cost();
    std::printf("title art cost (%s, 32:9): %d painting and %d rubble quads in %d elements, %zu KiB, made in %.2f ms, taken again in "
                "%.2f ms, %.0f ns a frame\n", real ? "real layout" : "made-up layout", report.painting, report.foreground, report.elements,
                cost.bytes / 1024, made, reused, frames * 100);
    CHECK(cost.made == 1 && cost.reused == 1 && cost.bytes < 2 * 1024 * 1024);
    CHECK(made < 500 && reused < 500 && frames < 1000);
}
void RecordsShared() {
    Continued title;
    // One record of area for each piece, though many elements are cut the same way.
    Sprites layers = Layers();
    layers.push_back(layers[kPole]);
    layers.push_back(layers[kPole]);
    Layout more(layers);
    const auto areas = [](const Layout& layout) { return Layout::Read<uint16_t>(layout.file() + 0x56) - layout.originals(); };
    const uint32_t before = areas(title.layout);
    REQUIRE(more.Show(kCanvas) == TITLE_ART_SHOWN);
    CHECK(title_art_report().foreground == kRubbleAdded + 2 * kPolePieces && areas(more) == before);
}
void QuadsAFrame() {
    Continued title(kWidestCanvas);
    size_t added = 0;
    for (const Quad& quad : Frame(title.layout)) added += quad.added;
    CHECK(added < 400);
    std::printf("title art: %zu quads added to a 32:9 frame\n", added);
}
// The module once more, with an allocator that can be told to fail (title_art_failing.c).
void* TakeWhileAllowed(uint64_t size) { return failing_title_art_allow-- > 0 ? card::Take(size) : nullptr; }
void WithoutMemory() {
    const TitleArtMemory memory{Readable, card::Drawable, TakeWhileAllowed, nullptr};
    for (int allowed = 0; allowed < 5; ++allowed) {
        const About about(Text("%d allocations", allowed));
        Layout layout;
        const Bytes before = layout.Bytes();
        failing_title_art_reset();
        failing_title_art_allow = allowed;
        const TitleArtResult result = failing_title_art_show(layout.file(), layout.Element(kPainting), kCanvas, &memory);
        if (allowed < 3) {
            CHECK(result == TITLE_ART_REFUSED && layout.Bytes() == before);
            CHECK(std::string_view(failing_title_art_report().refusal).starts_with("there is no memory for it"));
        } else { // only the petals are left as they were
            CHECK(result == TITLE_ART_SHOWN && failing_title_art_report().particles == -1 && layout.Opacity(0) == 0x96);
        }
        // The title does not change under the player when memory is back.
        failing_title_art_allow = 100;
        CHECK(failing_title_art_show(layout.file(), layout.Element(kPainting), kCanvas, &memory) == result);
        CHECK((layout.SpriteCount() > layout.originals()) == (result == TITLE_ART_SHOWN));
        failing_title_art_reset();
    }
    card::Recycle();
}
void AfterTheFileIsGone() {
    Fresh fresh;
    auto first = std::make_unique<Layout>();
    REQUIRE(first->Show(kCanvas) == TITLE_ART_SHOWN);
    const uint8_t* const table = first->Table(4);
    first.reset();
    Layout second;
    CHECK(second.Show(kCanvas) == TITLE_ART_SHOWN && second.Table(4) == table && !Frame(second).empty());
}
void VersionsApart() {
    Fresh fresh;
    Layout six(Layers(), 6), seven(Layers(), 7), eight(Layers(), 8);
    for (Layout* layout : {&six, &seven, &eight}) CHECK(layout->Show(kCanvas) == TITLE_ART_SHOWN);
    CHECK(PaintingAdded(title_art_report().painting, kCanvas));
    for (const Layout* layout : {&six, &seven, &eight}) CHECK(Frame(*layout).size() == Frame(six).size());
}
void ReadWhileReused() {
    Fresh fresh;
    std::vector<std::unique_ptr<Layout>> layouts;
    for (int i = 0; i < 40; ++i) layouts.push_back(std::make_unique<Layout>());
    REQUIRE(layouts[0]->Show(kCanvas) == TITLE_ART_SHOWN);
    std::atomic<bool> done{false};
    std::atomic<int> wrong{0};
    const uint8_t* const table = layouts[0]->Table(4);
    std::thread reader([&] {
        while (!done) {
            uint64_t bytes = 0;
            wrong += title_art_section(table, &bytes) != 4 || bytes == 0;
        }
    });
    for (const auto& layout : layouts) CHECK(layout->Show(kCanvas) == TITLE_ART_SHOWN && layout->Table(4) == table);
    done = true;
    reader.join();
    CHECK(wrong == 0);
}
// Nothing random, and nothing left over from the run before: the same bytes every time.
void SameEveryTime() {
    const auto made = [](int canvas) {
        Fresh fresh;
        Layout layout;
        REQUIRE(layout.Show(canvas) == TITLE_ART_SHOWN);
        const uint32_t records = Layout::Read<uint16_t>(layout.file() + 0x58);
        Bytes all = Records(layout.Table(2), records, kQuadBytes);
        const Bytes areas = Records(layout.Table(1), Layout::Read<uint16_t>(layout.file() + 0x56), kQuadBytes);
        all.insert(all.end(), areas.begin(), areas.end());
        return all;
    };
    CHECK(made(kCanvas) == made(kCanvas) && made(kWidestCanvas) == made(kWidestCanvas) && made(kCanvas) != made(kWidestCanvas));
}
// The recipe is keyed to texels: the nine builds have the same cut pieces at the same places, and get the same.
void SameInEveryBuild() {
    std::set<std::vector<int>> all;
    EveryBuild([&](const GameBuild&, const official::Found& found, const std::string&) {
        Fresh fresh;
        RealLayout title(found.bytes);
        REQUIRE(title.Show(kWidestCanvas) == TITLE_ART_SHOWN);
        const TitleArtReport report = title_art_report();
        all.insert({report.painting, report.foreground, report.elements, report.particles});
    });
    CHECK(all.size() <= 1);
}
void NarrowAddsLittle() {
    Fresh fresh;
    Layout layout;
    REQUIRE(layout.Show(CanvasWidth({1940, 1080})) == TITLE_ART_SHOWN);
    CHECK(title_art_report().painting < 60);
    Layout again;
    Clean(PictureRule(FramesAt(again, {1940, 1080})));
}

constexpr fixture::Scenario kScenarios[] = {
    {1, "the title's painting is recognised and continued", Recognised},
    {2, "a version 6 layout (Japan 1.00 and 1.03, Asia)", Version<6>},
    {3, "a version 7 layout (USA and Europe)", Version<7>},
    {4, "a version 8 layout (the 1.02 and 1.04 updates)", Version<8>},
    {5, "an unknown version is refused and left as it is", UnknownVersion},
    {6, "what is not a sprite file is not touched", NotASpriteFile},
    {7, "another sprite file with the same records is not the title", AnotherFile},
    {8, "another element of the title does not start anything", AnotherElement},
    {9, "a painting of fourteen tiles is refused", FourteenTiles},
    {10, "a painting with one tile moved is refused", MovedTile},
    {11, "a painting with another texture area is refused", OtherArea},
    {12, "a painting of another texture is refused", OtherTexture},
    {13, "a 16:9 canvas is left alone", NotWider<1920>},
    {14, "a narrower canvas is left alone", NotWider<1440>},
    {15, "the report names why a layout was refused, and nothing after a good one", Reports},
    {16, "the original sprites stay as they are", SpritesStay},
    {17, "the original positions stay", PositionsStay},
    {18, "the original texture areas stay", AreasStay},
    {19, "the original colours stay", ColoursStay},
    {20, "elements without copies keep their records", OtherElementsStay},
    {21, "an extended element still holds its original sprites in order", ExtendedKeepOriginals},
    {22, "no element's bounds change", BoundsStay},
    {23, "no element loses a sprite", OnlyGrows},
    {24, "the other sections stay where they were", OtherSectionsStay},
    {25, "what is added to the painting has the painting's rows", PaintingHeights},
    {26, "what is added to the rubble stands on the lower edge", RubbleHeights},
    {27, "what is added to the painting lies under the originals", PaintingAddedUnder},
    {28, "what is added to the rubble lies under the originals", RubbleAddedUnder},
    {29, "added quads have colours and areas of their own", AddedColoursOwn},
    {30, "the header and the element count stay", HeaderAndTransforms},
    {31, "1920x810", Width<1920, 810>},
    {32, "2560x1080", Width<2560, 1080>},
    {33, "3414x1440", Width<3414, 1440>},
    {34, "3416x1440", Width<3416, 1440>},
    {35, "3440x1440", Width<3440, 1440>},
    {36, "3840x1600 (24:10)", Width<3840, 1600>},
    {37, "3840x1080 (32:9)", Width<3840, 1080>},
    {38, "5120x1440 (32:9)", Width<5120, 1440>},
    {39, "7680x2160 (32:9)", Width<7680, 2160>},
    {40, "2561x1440, odd width", Width<2561, 1440>},
    {41, "1940x1080, barely wider", Width<1940, 1080>},
    {42, "2048x858 (cinema)", Width<2048, 858>},
    {43, "3000x1300, custom", Width<3000, 1300>},
    {44, "6000x1440, extreme", Width<6000, 1440>},
    {45, "3840x1646, odd height share", Width<3840, 1646>},
    {46, "the painting keeps its colours beside 16:9", PaintingKeepsColour},
    {47, "what is added samples only painted atlas", PaintingAreasInside},
    {48, "the strips over the joins fade from full to nothing", FadeEnds},
    {49, "the fade only falls outward", FadeFalls},
    {50, "the fade changes alpha, not colour", FadeKeepsColour},
    {51, "no seam on the left", LeftSeam},
    {52, "no seam on the right", RightSeam},
    {53, "no seam at any junction at 32:9", WidestSeams},
    {54, "the rubble goes on at its cuts without a hole", RubbleJoins},
    {55, "across the painting's edge the art goes on as it was", EdgeGoesOn},
    {56, "no cloud is copied", NoCloudCopies},
    {57, "no particle is copied", NoParticleCopies},
    {58, "a veil over the whole canvas still spans the picture", VeilStillSpans},
    {59, "no text or logo is copied", NoTextCopies},
    {60, "added pieces stand upright", PiecesStandUpright},
    {61, "one robot at 21:9", RobotOnce},
    {62, "one figure at 21:9", FigureOnce},
    {63, "one robot of the same size at 32:9", RobotWidest},
    {64, "one figure of the same size at 32:9", FigureWidest},
    {65, "the logo once, unmoved", LogoStays},
    {66, "Press Any Button once, unmoved", PromptStays},
    {67, "every text quad unchanged at 21:9", TextsWide},
    {68, "every text quad unchanged at 32:9", TextsWidest},
    {69, "no copy holds the robot", NoRobotCopied},
    {70, "no copy holds the figure", NoFigureCopied},
    {71, "nothing added comes from the middle of the painting", NoSourceInTheMiddle},
    {72, "only rubble cut at the edge goes on", OnlyCutRubble},
    {73, "flat pieces are not copied", FlatNotAdded},
    {74, "clouds, text and particles keep their ranges", CloudsAndParticlesKept},
    {75, "the whole 16:9 part is the original's at 32:9", SameCentre},
    {76, "a title frame leaves the whole width uncovered", TitleFrame},
    {77, "the frames after the title cover the sides again", AfterTitle},
    {78, "behind a black panel the sides are covered", BehindBlack},
    {79, "an illustration in the frame keeps 16:9", IllustrationWins},
    {80, "gameplay after the title is as without it", GameplayAfterTitle},
    {81, "back to the title after gameplay, without new copies", TitleAgain},
    {82, "a reloaded title takes the copies made before", Reloaded},
    {83, "the first frame of the opening layout is continued (Skip Intro on or off)", FromTheFirstFrame},
    {84, "another layout gets copies of its own", AnotherLayoutItsOwn},
    {85, "a continued layout is not continued again", ContinuedOnce},
    {86, "title and other frames in turn leave nothing behind", NothingLeft},
    {87, "at 16:9 nothing changes", NotAtOwnShape},
    {88, "every title frame is counted as one", CountsTitleFrames},
    {89, "every composition has a name", Names},
    {90, "a title frame and a following one", AfterTitle},
    {91, "title of CUSA19610 1.00", RealBuild<0>},
    {92, "title of CUSA19610 1.01", RealBuild<1>},
    {93, "title of CUSA19610 1.02", RealBuild<2>},
    {94, "title of CUSA19620 1.00", RealBuild<3>},
    {95, "title of CUSA19620 1.01", RealBuild<4>},
    {96, "title of CUSA10602 1.00", RealBuild<5>},
    {97, "title of CUSA10602 1.03", RealBuild<6>},
    {98, "title of CUSA10602 1.04", RealBuild<7>},
    {99, "title of CUSA18093 1.00", RealBuild<8>},
    {100, "the nine builds are the supported ones", NineSupported},
    {101, "updates bring their own title layout where they should", OwnLayouts},
    {102, "every build has its title textures", TextAtlases},
    {103, "Exit Game goes into a continued title, every build and language", ExitGameAfter},
    {104, "a title with Exit Game is continued, every build and language", ExitGameBefore},
    {105, "the painting reaches the edges at 32:9 in every build", RealReach},
    {106, "a table that cannot be read is not used", UnreadableTable},
    {107, "a rubble piece naming records outside is left out", RubbleIndexOutside},
    {108, "a painting naming records outside is refused", PaintingIndexOutside},
    {109, "counts out of range are refused", CountsOutside},
    {110, "a layout without the painting's element is refused", NoPaintingElement},
    {111, "an element with sprites outside is left alone", RangeOutside},
    {112, "a ninth different layout is refused", CacheFull},
    {113, "only the copies are named as sections", Sections},
    {114, "reading sections while copies are made", ReadWhileWritten},
    {115, "a continued title costs one look a frame", ShownCostsOneLook},
    {116, "another sprite file costs one look", OtherFilesCostOneLook},
    {117, "a 16:9 picture costs nothing", OwnShapeCostsNothing},
    {118, "the sprite hook reads the extended element", ExtendedReadByHooks},
    {119, "Vulkan, OpenGL and Direct3D 11 cover nothing on the title, the sides after it", NoCoverForTheTitle},
    {120, "no picture pass changes size for the title", PassesUnchanged},
    {151, "no line across or down in the sides at 21:9", SmoothWide},
    {152, "no line across or down in the sides at 32:9", SmoothWidest},
    {153, "nothing added is stretched at 21:9", ShapesWide},
    {154, "nothing added is stretched at 32:9", ShapesWidest},
    {155, "the sides are no reflection at 21:9", NotReflectedWide},
    {156, "the sides are no reflection at 32:9", NotReflectedWidest},
    {157, "the left side is not the right one turned round", SidesDiffer},
    {158, "nothing repeats across a side at 32:9", NotRepeated},
    {159, "wider than 32:9 the sides stay natural", WiderStill},
    {160, "wider than 32:9 everything is covered and 16:9 unchanged", WiderStillCovered},
    {161, "the left pile goes on without gap or step", PileJoin},
    {162, "the left slope goes on without gap or step", SlopeJoin},
    {163, "the right mound goes on without gap or step", MoundJoin},
    {164, "what fades is blended, and the band of light goes on and out", FadesAndLight},
    {165, "what is drawn solid has its full opacity", SolidIsFull},
    {166, "the whole opening: sides covered, 16:9 the original's", WholeOpening},
    {167, "nothing added comes into 16:9 during the opening", AddedStaysOutside},
    {168, "the painting's parts keep a texel from their tiles' borders", AreasInsideTiles},
    {169, "every piece samples inside its texture", PiecesInsideTheirTexture},
    {170, "fades meet where a patch is cut", FadesMeet},
    {171, "petals fade beside 16:9 and are unchanged inside", PetalsFade},
    {172, "a petal fades steadily over all it flies outside", PetalsFadeSteadily},
    {173, "a petal that starts inside starts as before", PetalStartsInside},
    {174, "larger things and short ways are left alone", LargerThingsKept},
    {175, "a transform also used inside is left alone", SharedTransformKept},
    {176, "petals are not faded twice", FadedOnceOnly},
    {177, "keyframes that cannot be read leave the petals alone", MotionUnreadable},
    {178, "keyframes naming records outside do no harm", MotionOutside},
    {179, "petals fade in every version of the layout", PetalsEveryVersion},
    {180, "the first frames under the fade from black", UnderTheVeil},
    {181, "New Game: the question, the fade and the game", NewGame},
    {182, "Load Game with its list over the title", LoadGameOverTitle},
    {183, "Load Game with a screen of its own, cancelled", LoadGameOwnScreen},
    {184, "Continue leaves nothing of the title behind", ContinueGame},
    {185, "Options and back, several times", OptionsAndBack},
    {186, "Exit Game's labels stay while the title is shown", ExitGameKept},
    {187, "twenty returns to the title take one copy", SeveralReturns},
    {188, "Exit Game and back, every build and language", ExitGameAndBack},
    {189, "another resolution gets a copy of its own", AnotherResolution},
    {190, "F11 and window sizes change nothing in the layout", FullScreenAndBack},
    {191, "time and memory, measured", CostMeasured},
    {192, "elements cut the same way share their records", RecordsShared},
    {193, "the quads added to a frame are few", QuadsAFrame},
    {194, "every allocation that can fail", WithoutMemory},
    {195, "the copy outlives the file it was made of", AfterTheFileIsGone},
    {196, "layouts of three versions side by side", VersionsApart},
    {197, "reading sections while a copy is taken again", ReadWhileReused},
    {198, "the same bytes every time", SameEveryTime},
    {199, "the same in every build and language", SameInEveryBuild},
    {200, "a barely wider picture takes only what it needs", NarrowAddsLittle},
    {301, "a file cut inside its last table's address is not looked into", CutHeader},
    {302, "the made-up file's tables lie past its header", TablesPastTheHeader},
};
static_assert(std::size(kScenarios) == 172);

// ------------------------------------------------------------------ the frames for the picture check ---

// A layer as the game shows it at a moment: its keyframes last a number of frames each, and some go over into the next.
struct Pose {
    uint32_t element = 0;
    std::array<float, 8> moved{}; // place, -, -, turn, size
    std::array<float, 4> colour{};
};
Pose PoseAt(RealLayout& title, uint32_t layer, uint32_t frame) {
    const uint8_t* const at = title.Table(10) + kLayerBytes * size_t(layer);
    const uint32_t first = Layout::Read<uint16_t>(at), count = Layout::Read<uint16_t>(at + 2), length = Layout::Read<uint32_t>(at + 4);
    if (!count) return {};
    if (length) frame = std::min(frame, length - 1);
    const auto key = [&](uint32_t k) { return title.Table(8) + kKeyBytes * size_t(k); };
    const auto pose = [&](uint32_t k) {
        const uint8_t* const transform = title.Table(7) + kTransformBytes * size_t(Layout::Read<uint16_t>(key(k) + 4));
        Pose found{Layout::Read<uint32_t>(key(k)), {}, {}};
        std::memcpy(found.moved.data(), transform, sizeof(found.moved));
        for (size_t c = 0; c < 4; ++c) found.colour[c] = transform[32 + c] / 255.f;
        return found;
    };
    uint32_t k = first, start = 0;
    const auto lasts = [&](uint32_t which) { return std::max<uint32_t>(Layout::Read<uint16_t>(key(which) + 6), 1); };
    while (k + 1 < first + count && frame >= start + lasts(k)) start += lasts(k++);
    Pose now = pose(k);
    if (!(Layout::Read<uint32_t>(key(k) + 8) & 0x20) || k + 1 >= first + count) return now;
    const Pose next = pose(k + 1);
    const float gone = std::min(1.f, float(frame - start) / float(lasts(k)));
    for (size_t i = 0; i < 8; ++i) now.moved[i] += (next.moved[i] - now.moved[i]) * gone;
    for (size_t i = 0; i < 4; ++i) now.colour[i] += (next.colour[i] - now.colour[i]) * gone;
    return now;
}
// Which of the title's animations are on the screen together, and how far each of them is.
struct Moment {
    const char* name;
    std::vector<std::pair<std::string_view, uint32_t>> parts;
    bool exit_game = false;
};
const Moment kMoments[] = {
    {"waiting", {{"title_02", 200}}},
    {"opening_start", {{"title_00", 120}}},
    {"opening_half", {{"title_00", 480}}},
    {"opening_end", {{"title_00", 959}}},
    {"logo", {{"title_01", 359}}},
    {"menu", {{"title_02", 200}, {"NEW_GAME_00", 119}, {"LOAD_GAME_00", 119}}},
    {"exit_game", {{"title_02", 200}, {"NEW_GAME_P00", 119}, {"LOAD_GAME_P00", 119}, {"EXTRA_GAME_P00", 119}}, true},
};
// A line a quad: when, added or not, texture, blending, four corners, four texture corners, four colours. `originals` tells
// the added positions apart.
int WriteFrame(std::ofstream& out, RealLayout& title, const Moment& moment, const char* when, uint32_t originals) {
    int written = 0;
    for (const auto& [name, frame] : moment.parts) {
        for (const uint8_t* at = title.Table(9); at + 48 <= title.Table(10); at += 48) {
            const char* const part = reinterpret_cast<const char*>(at + 16);
            if (std::string_view(part, strnlen(part, 24)) != name) continue;
            const uint32_t first = Layout::Read<uint16_t>(at + 40);
            for (uint32_t layer = first; layer < first + at[42]; ++layer) {
                const Pose pose = PoseAt(title, layer, frame);
                if (pose.colour[3] <= 0) continue;
                const uint8_t* const element = title.Table(6) + kElementBytes * size_t(pose.element);
                const uint32_t from = Layout::Read<uint32_t>(element + 16);
                const float c = std::cos(pose.moved[5]), s = std::sin(pose.moved[5]);
                for (uint32_t i = from; i < from + Layout::Read<uint16_t>(element + 22); ++i) {
                    const uint8_t* const sprite = title.Table(4) + kSpriteBytes * size_t(i);
                    if (sprite[5] != kTextured) continue;
                    const uint32_t position = Layout::Read<uint32_t>(sprite + 16);
                    const Vertices given = ByAddress(title.file(), sprite);
                    out << when << ' ' << (position >= originals) << ' ' << int(sprite[7]) << ' ' << int(sprite[6]);
                    for (int corner = 1; corner < 5; ++corner) {
                        const float x = given.points[2 * corner] * pose.moved[6];
                        const float y = given.points[2 * corner + 1] * pose.moved[7];
                        out << ' ' << 2 * (x * c - y * s + pose.moved[0]) << ' ' << 2 * (x * s + y * c + pose.moved[1]);
                    }
                    for (int corner = 1; corner < 5; ++corner)
                        out << ' ' << given.areas[2 * corner] << ' ' << given.areas[2 * corner + 1];
                    for (int corner = 1; corner < 5; ++corner)
                        for (size_t k = 0; k < 4; ++k) out << ' ' << std::lround(float(given.colours[4 * corner + k]) * pose.colour[k]);
                    out << '\n';
                    ++written;
                }
            }
        }
    }
    return written;
}
// The textures as the game has them once Exit Game's label is in, one file for all the builds that have the same.
std::string WriteTextures(const fs::path& folder, const std::string& language, Bytes textures) {
    const lab::Texture atlas = lab::Atlas(lab::TexturesOf(textures));
    std::vector<uint8_t> words(textures.begin() + std::ptrdiff_t(atlas.data), textures.begin() + std::ptrdiff_t(atlas.data + atlas.size));
    REQUIRE(lab::PatchAtlas(lab::LabelsOf(language), atlas, words) == EXIT_GAME_PATCHED);
    std::ranges::copy(words, textures.begin() + std::ptrdiff_t(atlas.data));
    const std::string name = Text("textures-%08x.ftx", exit_game_crc32(textures.data(), textures.size()));
    if (!fs::exists(folder / name)) {
        std::ofstream file(folder / name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(textures.data()), std::streamsize(textures.size()));
        REQUIRE(file.good());
    }
    return name;
}
// 0: frames written; 1: a title was not continued; 2: no build's official title files are here.
int WriteProof(const fs::path& folder) {
    constexpr TsrSize kSizes[] = {{3414, 1440}, {5120, 1440}, {2560, 1080}, {3440, 1440}, {3840, 1600}, {7680, 2160}};
#ifdef _WIN32
    const fs::path here = folder / "windows";
#else
    const fs::path here = folder / "linux";
#endif
    int written = 0;
    bool first = true;
    for (const char* key : kBuilds) {
        const GameBuild& build = BuildOf(key);
        const std::string language = Languages(build).front();
        const official::Found layout = official::Find(build, "GUI/title.mbs", {language}), textures = official::Find(build, "GUI/title.ftx", {language});
        if (layout.bytes.empty() || textures.bytes.empty()) {
            std::printf("proof %s: no official title files (%s)\n", key, (layout.bytes.empty() ? layout.why : textures.why).c_str());
            continue;
        }
        const fs::path out = here / key;
        fs::create_directories(out);
        const std::string drawn = WriteTextures(here, language, textures.bytes);
        // The first build: every size waiting, 32:9 at the opening too, 21:9 at every moment. The others: where most is seen.
        for (const TsrSize& size : kSizes) {
            const size_t place = size_t(&size - kSizes), moments = place == 0 ? std::size(kMoments) : place == 1 ? 4 : 1;
            for (const Moment& moment : kMoments) {
                if (first ? size_t(&moment - kMoments) >= moments : place > 1 || !moment.exit_game) continue;
                Fresh fresh;
                RealLayout title(layout.bytes);
                if (moment.exit_game) REQUIRE(PatchLoaded(title, language) == EXIT_GAME_PATCHED);
                const uint32_t originals = title.Count(2);
                std::ofstream frame(out / (Named(size) + "_" + moment.name + ".txt"));
                frame << "frame " << size.width << ' ' << size.height << ' ' << CanvasWidth(size) << ' ' << drawn << '\n';
                const int before = WriteFrame(frame, title, moment, "before", originals);
                if (title.Show(CanvasWidth(size)) != TITLE_ART_SHOWN || WriteFrame(frame, title, moment, "after", originals) <= before) {
                    std::printf("proof %s: the title was not continued\n", key);
                    return 1;
                }
                ++written;
            }
        }
        first = false;
    }
    std::printf("proof: %d frames written\n", written);
    return written ? 0 : 2;
}

} // namespace

// TSR_TITLE_PROOF names the folder for the frames when the runner wants them beside the tests, as it does in UbuntuBuild.
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--proof") return WriteProof(PathFromUtf8(argv[2]));
    const int tests = fixture::RunIsolated<kScenarios>("ultrawide title", argc, argv);
    const char* const folder = std::getenv("TSR_TITLE_PROOF");
    const int proof = argc == 1 && folder && *folder ? WriteProof(PathFromUtf8(folder)) : 0;
    return tests ? tests : proof == 1;
}
