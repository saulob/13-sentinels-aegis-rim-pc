// What a graphics card is given of the wider title. Session 088 showed a black screen because the added tables lay where no
// card reads: here the game's own code makes the vertex buffers, and only what the runtime lets the renderers read is drawn.
#include "title_lab.h"

#include "supervised.h"
#include "title_streams.h"
#include "tsr_picture.h"
#include "video_core/renderer_opengl/gl_post_plan.h"

#include <thread>

using namespace title;

namespace {

using Bytes = FileBytes;
constexpr size_t kExtended[] = {kPainting, kLeftRubble, kRightRubble, kSlope, kPole, kGlow};
constexpr TsrSize kSizes[] = {{3414, 1440}, {5120, 1440}, {2560, 1080}, {3440, 1440}, {3840, 1600}, {7680, 2160}};
constexpr int kLongEnough = 100; // frames after which a title no card reads is given up

StreamCode* CodeOf(const char* build) {
    StreamCode* const code = StreamsOf(build);
    if (!code) lab::MissingImages(1, 1);
    return code;
}
void InEveryCode(const std::function<void(StreamCode&)>& check) {
    size_t missing = 0;
    for (const char* const build : kBuilds) {
        const About about(build);
        if (StreamCode* const code = StreamsOf(build)) check(*code);
        else ++missing;
    }
    lab::MissingImages(missing, std::size(kBuilds));
}
bool SameBytes(const Vertices& one, const Vertices& other) { return !std::memcmp(&one, &other, sizeof(one)); }
// The processor's view, without a card.
Vertices InMemory(const uint8_t* file, const uint8_t* sprite) {
    const auto table = [&](int section) { return reinterpret_cast<const uint8_t*>(Layout::Read<uint64_t>(file + 0xb0 + 8 * section)); };
    Vertices seen;
    std::memcpy(seen.points.data(), table(2) + Layout::Read<uint32_t>(sprite + 16) * kQuadBytes, kQuadBytes);
    std::memcpy(seen.areas.data(), table(1) + Layout::Read<uint16_t>(sprite + 12) * kQuadBytes, kQuadBytes);
    std::memcpy(seen.colours.data(), table(0) + Layout::Read<uint16_t>(sprite + 14) * kColourBytes, kColourBytes);
    return seen;
}
void Refused(Layout& layout, TitleArtResult result, const Bytes& before, std::string_view why) {
    CHECK(result == TITLE_ART_REFUSED && layout.Bytes() == before);
    const char* const said = title_art_report().refusal;
    CHECK(said && std::string_view(said) == why);
}
void EachSprite(const Layout& layout, const std::function<void(const uint8_t* sprite)>& check) {
    for (const size_t element : kExtended) {
        for (uint32_t i = layout.First(element); i < layout.First(element) + layout.Count(element); ++i) check(layout.SpriteAt(i));
    }
}

// ---------------------------------------- 211-225: the game's code, its numbers and the places they go to ---

template <int build> void InTheGamesCode() {
    StreamCode* const code = CodeOf(kBuilds[build]);
    if (!code) return;
    Fresh fresh;
    Layout layout;
    Clean(PictureRule(FramesAt(layout, kWide, Through(*code))));
    EachSprite(layout, [&](const uint8_t* sprite) {
        CHECK(SameBytes(BoundBy(*code, layout.file(), sprite), InMemory(layout.file(), sprite)));
    });
}
void BuffersOfSix() {
    InEveryCode([](StreamCode& code) {
        Fresh fresh;
        Layout layout;
        REQUIRE(layout.Show(kCanvas) == TITLE_ART_SHOWN);
        EachSprite(layout, [&](const uint8_t* sprite) {
            const Streams made = code.Bind(layout.file(), sprite);
            CHECK(made.vertices == 6 && made.positions.Records() == 6 && made.colours.Records() == 6 && made.areas.Records() == 6);
            CHECK(made.positions.Stride() == 8 && made.colours.Stride() == 4 && made.areas.Stride() == 8);
            CHECK(made.positions.Encoded() == reinterpret_cast<uint64_t>(layout.Table(2)) + Layout::Read<uint32_t>(sprite + 16) * kQuadBytes);
        });
    });
}
// The number of a position has room for 32 bits in a sprite, but the game reads 16.
void SixteenBits() {
    InEveryCode([](StreamCode& code) {
        Layout layout;
        const uint64_t positions = reinterpret_cast<uint64_t>(layout.Table(2));
        std::array<uint8_t, kSpriteBytes> sprite{};
        for (const uint32_t number : {0u, 5u, 0xffffu, 0x10005u}) {
            std::memcpy(&sprite[16], &number, 4);
            CHECK(code.Bind(layout.file(), sprite.data()).positions.Encoded() == positions + (number & 0xffff) * kQuadBytes);
        }
    });
}
void LastRecords() {
    InEveryCode([](StreamCode& code) {
        Layout layout;
        std::array<uint8_t, kSpriteBytes> sprite{};
        std::memset(&sprite[12], 0xff, 4);
        const Streams made = code.Bind(layout.file(), sprite.data());
        CHECK(made.areas.Encoded() == reinterpret_cast<uint64_t>(layout.Table(1)) + 0xffff * kQuadBytes);
        CHECK(made.colours.Encoded() == reinterpret_cast<uint64_t>(layout.Table(0)) + 0xffff * kColourBytes);
    });
}
Sprite Flat() { return {-10, -10, 10, 10, 0, 0, 0, 0, 0, kPlain}; }
void TooManyRecords() {
    Fresh fresh;
    Sprites layers = Layers();
    layers[kVeil].resize(65400, Flat());
    Layout layout(layers);
    const Bytes before = layout.Bytes();
    Refused(layout, layout.Show(kCanvas), before, "its records would outgrow their numbers");
}
void TooManyInAnElement() {
    Fresh fresh;
    Sprites layers = Layers();
    layers[kLeftRubble].resize(65530, Flat());
    Layout layout(layers, 8);
    const Bytes before = layout.Bytes();
    Refused(layout, layout.Show(kCanvas), before, "an element would hold too many sprites");
}
void TooManyDraws() {
    Fresh fresh;
    Sprites layers = Layers();
    const std::vector<Sprite> pole = layers[kPole];
    layers.insert(layers.end(), 600, pole);
    Layout layout(layers);
    const Bytes before = layout.Bytes();
    Refused(layout, layout.Show(kCanvas), before, "it would take more draws than a frame holds");
}

// ----------------------------------------------------------- 226-240: the memory and what is read of it ---

void TablesWhereCardsRead() {
    Fresh fresh;
    Layout layout;
    REQUIRE(layout.Show(kWidestCanvas) == TITLE_ART_SHOWN);
    for (const int section : {0, 1, 2, 4}) {
        uint64_t bytes = 0;
        REQUIRE(title_art_section(layout.Table(section), &bytes) == section);
        const uint64_t at = reinterpret_cast<uint64_t>(layout.Table(section));
        CHECK(at % 16 == 0 && at + bytes <= card::kAddresses && runtime_memory_is_mapped(at, bytes));
        CHECK(runtime_memory_clamp(at, bytes) == bytes);
    }
}
void NothingBesideTheTables() {
    Fresh fresh;
    Layout layout;
    REQUIRE(layout.Show(kCanvas) == TITLE_ART_SHOWN && card::taken.size() == 1);
    const auto [block, size] = card::taken[0];
    for (const int section : {0, 1, 2, 4}) {
        uint64_t bytes = 0;
        title_art_section(layout.Table(section), &bytes);
        const uint8_t* const start = static_cast<const uint8_t*>(block);
        CHECK(layout.Table(section) >= start && layout.Table(section) + bytes <= start + size);
    }
}
void PortMemory() {
    const uint64_t left = runtime_memory_flexible_available();
    auto* const one = static_cast<uint8_t*>(runtime_memory_port_map(20000));
    auto* const other = static_cast<uint8_t*>(runtime_memory_port_map(16384));
    REQUIRE(one && other);
    CHECK(std::all_of(one, one + 20000, [](uint8_t b) { return !b; }));
    std::memset(one, 1, 32768);
    CHECK(!*other && *one == 1 && runtime_memory_flexible_available() == left);
    CHECK(card::Drawable(one, 32768) && reinterpret_cast<uint64_t>(one) >= 0xf000000000u);
}
void PortMemoryRefused() {
    CHECK(!runtime_memory_port_map(0));
    CHECK(!runtime_memory_port_map(uint64_t(1) << 40) && !runtime_memory_port_map(~uint64_t(0)));
    CHECK(runtime_memory_port_map(1));
}
void ReadsCounted() {
    void* const block = card::Block(64);
    const std::vector<uint8_t> heap(64);
    std::array<uint8_t, 64> out;
    const uint64_t reads = runtime_memory_port_reads(), outside = runtime_memory_unmapped_reads();
    for (int i = 0; i < 3; ++i) card::Given(reinterpret_cast<uint64_t>(block), out.data(), 64);
    CHECK(runtime_memory_port_reads() == reads + 3 && runtime_memory_unmapped_reads() == outside);
    card::Given(reinterpret_cast<uint64_t>(heap.data()), out.data(), 64);
    CHECK(runtime_memory_port_reads() == reads + 3 && runtime_memory_unmapped_reads() == outside + 1);
    card::Give(block, 64);
}
void HeapIsNotGiven() {
    const std::vector<uint8_t> heap(4096, 0x5a);
    std::array<uint8_t, 48> out;
    CHECK(card::Given(reinterpret_cast<uint64_t>(heap.data()), out.data(), out.size()) == 0);
    CHECK(std::ranges::all_of(out, [](uint8_t b) { return !b; }));
}
void AddedUnderOriginals() {
    Fresh fresh;
    Layout layout;
    REQUIRE(layout.Show(kCanvas) == TITLE_ART_SHOWN);
    for (const size_t element : kExtended) {
        bool original = false;
        for (const Quad& quad : Frame(layout, {{element, 1, 1, 0, 0}})) {
            CHECK(!(quad.added && original));
            original |= !quad.added;
        }
        CHECK(original);
    }
}
void OriginalsGivenAsBefore() {
    Fresh fresh;
    Layout layout;
    const auto originals = [&] {
        std::vector<Quad> quads = Frame(layout);
        std::erase_if(quads, [](const Quad& quad) { return quad.added; });
        return quads;
    };
    const std::vector<Quad> before = originals();
    REQUIRE(layout.Show(kWidestCanvas) == TITLE_ART_SHOWN);
    const std::vector<Quad> after = originals();
    REQUIRE(before.size() == after.size());
    for (size_t i = 0; i < before.size(); ++i)
        CHECK(before[i].at == after[i].at && before[i].uv == after[i].uv && before[i].colour == after[i].colour && before[i].texture == after[i].texture);
}
uint16_t Elements(RealLayout& title) { return Layout::Read<uint16_t>(title.file() + (title.file()[0x12] == 8 ? 0x6a : 0x62)); }
void RealTitlesInTheCode() {
    size_t missing = 0;
    EveryBuild([&](const GameBuild& build, const official::Found& found, const std::string& language) {
        if (language != Languages(build).front()) return;
        StreamCode* const code = StreamsOf(BuildKey(build));
        if (!code) return void(++missing);
        Fresh fresh;
        RealLayout title(found.bytes);
        REQUIRE(title.Show(kWidestCanvas) == TITLE_ART_SHOWN);
        const uint32_t sprites = title.Count(4);
        size_t given = 0;
        for (uint32_t i = 0; i < sprites; ++i) {
            const uint8_t* const sprite = title.Table(4) + size_t(i) * kSpriteBytes;
            if (sprite[5] != kTextured) continue;
            CHECK(SameBytes(BoundBy(*code, title.file(), sprite), InMemory(title.file(), sprite)));
            ++given;
        }
        CHECK(given > 1876);
    });
    lab::MissingImages(missing, std::size(kBuilds));
}
void EveryVersion() {
    for (const uint8_t version : {uint8_t(6), uint8_t(7), uint8_t(8)}) {
        const About about(Text("version %d", version));
        Fresh fresh;
        Layout layout(Layers(), version);
        Clean(PictureRule(FramesAt(layout, kWide)));
    }
}
void EveryWidth() {
    for (const TsrSize size : kSizes) {
        const About about(Named(size));
        Fresh fresh;
        Layout layout;
        REQUIRE(layout.Show(CanvasWidth(size)) == TITLE_ART_SHOWN);
        EachSprite(layout, [&](const uint8_t* sprite) { CHECK(SameBytes(ByAddress(layout.file(), sprite), InMemory(layout.file(), sprite))); });
    }
}
void FewDraws() {
    EveryBuild([](const GameBuild&, const official::Found& found, const std::string&) {
        Fresh fresh;
        RealLayout title(found.bytes);
        REQUIRE(title.Show(kWidestCanvas) == TITLE_ART_SHOWN);
        const TitleArtReport report = title_art_report();
        CHECK(report.painting + report.foreground < 8192 && report.extended > report.sprites && title.Count(4) == report.extended);
        for (uint32_t e = 0; e < Elements(title); ++e) {
            const uint8_t* const element = title.Table(6) + e * kElementBytes;
            CHECK(uint64_t(Layout::Read<uint32_t>(element + 16)) + Layout::Read<uint16_t>(element + 22) <= report.extended);
        }
    });
}
void GivenOnReturn() {
    Fresh fresh;
    Layout first, second;
    REQUIRE(first.Show(kCanvas) == TITLE_ART_SHOWN && second.Show(kCanvas) == TITLE_ART_SHOWN);
    CHECK(title_art_cost().reused == 1 && first.Table(2) == second.Table(2));
    EachSprite(second, [&](const uint8_t* sprite) { CHECK(SameBytes(ByAddress(second.file(), sprite), InMemory(second.file(), sprite))); });
}
void LaterWritesGiven() {
    Fresh fresh;
    Layout layout;
    REQUIRE(layout.Show(kCanvas) == TITLE_ART_SHOWN);
    const uint8_t* const sprite = layout.SpriteAt(layout.First(kLettering));
    const Vertices before = ByAddress(layout.file(), sprite);
    std::memset(layout.Table(0) + Layout::Read<uint16_t>(sprite + 14) * kColourBytes, 0x12, kColourBytes);
    const Vertices after = ByAddress(layout.file(), sprite);
    CHECK(before.colours != after.colours && std::ranges::all_of(after.colours, [](uint8_t c) { return c == 0x12; }));
}
void SeveralReaders() {
    Fresh fresh;
    Layout layout;
    REQUIRE(layout.Show(kCanvas) == TITLE_ART_SHOWN);
    std::atomic<int> wrong{0};
    const auto read = [&] {
        for (int round = 0; round < 50; ++round)
            EachSprite(layout, [&](const uint8_t* sprite) { wrong += !SameBytes(ByAddress(layout.file(), sprite), InMemory(layout.file(), sprite)); });
    };
    std::thread one(read), other(read);
    one.join();
    other.join();
    CHECK(wrong == 0);
}

// ------------------------------------------ 241-255: the picture, the fade, the passes and what is presented ---

void PictureAt(TsrSize size) {
    Fresh fresh;
    Layout layout;
    Clean(PictureRule(FramesAt(layout, size)));
}
void PictureWide() { PictureAt(kWide); }
void PictureWidest() { PictureAt(kWidest); }
void QualityGiven() {
    Fresh fresh;
    Layout layout;
    Clean(QualityRule(FramesAt(layout, kWide)));
}
double Light(const Canvas& canvas, bool sides) {
    double sum = 0, pixels = 0;
    for (int y = 0; y < canvas.height; ++y) {
        for (int x = 0; x < canvas.width; ++x) {
            if ((std::abs(canvas.X(x)) >= 960) != sides) continue;
            const auto& at = canvas.At(x, y);
            sum += (at[0] + at[1] + at[2]) / 3;
            ++pixels;
        }
    }
    return pixels ? sum / pixels : 0;
}
void NotBlack() {
    Fresh fresh;
    Layout layout;
    const Frames frames = FramesAt(layout, kWide);
    CHECK(Light(frames.original, true) < 0.1 && Light(frames.made, true) > 0.2);
    CHECK(Light(frames.made, false) > 0.2 && std::abs(Light(frames.made, false) - Light(frames.original, false)) < 0.002);
}
// The panel of a fade gets clearer from frame to frame: black is over with it.
void FadeEnds() {
    Hooked hooked;
    for (int opacity = 0xff; opacity >= 0; opacity -= 0x11) {
        SpriteLayer panel = kBlackPanel;
        panel.opacity = uint8_t(opacity);
        Begin(hooked.game, false);
        hooked.Painting(hooked.layout);
        hooked.game.Queue(panel);
        const double kept = End(hooked.game, false);
        CHECK((opacity >= 0xf8) == (kept > 0) && hooked.Now() == (opacity >= 0xf8 ? WIDE_CLOSED : WIDE_TITLE));
    }
}
// Black over a title the card does read is no failure of it.
void LongBlack() {
    Hooked hooked;
    card::Connect(runtime_memory_port_reads);
    for (int frame = 0; frame < 3 * kLongEnough; ++frame) {
        Begin(hooked.game, false);
        hooked.Painting(hooked.layout);
        title::Frame(hooked.layout, {{kPainting, 1, 1, 0, 0}});
        hooked.game.Queue(kBlackPanel);
        End(hooked.game, false);
        CHECK(hooked.ContinuedNow());
    }
    CHECK(hooked.Frame(true) == 0 && hooked.Now() == WIDE_TITLE && title_art_report().confirmed);
}
// The 34 and 478 of 512 frames in the log of session 088 are what a title that is shown has: not the defect.
void PassesOfSession088() {
    Hooked hooked;
    int kept = 0, open = 0;
    for (int frame = 0; frame < 512; ++frame) ++(hooked.Frame(frame >= 34) > 0 ? kept : open);
    CHECK(kept == 34 && open == 478);
}
void GiveUp(Hooked& hooked) {
    card::Connect(runtime_memory_port_reads);
    int frames = 0;
    while (hooked.Frame(true) == 0 && ++frames < 2 * kLongEnough) {}
    CHECK(frames > 0 && frames < kLongEnough);
}
void GameplayAfterGivingUp() {
    Hooked hooked;
    GiveUp(hooked);
    Clean(WorldRule(hooked.game, hooked.original, kWide));
    CHECK(hooked.Now() == WIDE_WORLD);
}
void* NoMemory(uint64_t) { return nullptr; }
void RefusedAsIn085() {
    Hooked hooked;
    wide_view_set_card_memory(NoMemory, nullptr);
    const Bytes before = hooked.layout.Bytes();
    for (int frame = 0; frame < 5; ++frame) {
        const double kept = hooked.Frame(true);
        CHECK(std::abs(kept - kOriginal) < 0.001 && hooked.Now() == WIDE_ORIGINAL && hooked.layout.Bytes() == before);
        CHECK(TsrPicture::Cover(kWide.width, kWide.height, 3440, 1440, false, float(kept)).any);
    }
}
void RefusedPicture() {
    Fresh fresh;
    Layout layout;
    const TitleArtMemory none{Readable, card::Drawable, NoMemory, nullptr};
    const std::vector<Quad> before = Frame(layout);
    REQUIRE(title_art_show(layout.file(), layout.Element(kPainting), kCanvas, &none) == TITLE_ART_REFUSED);
    Problems problems;
    const Canvas original = Paint(before, -1280, 1280), made = Paint(Frame(layout), -1280, 1280);
    AskCentre(problems, original, made);
    AskMarkers(problems, original, made);
    Clean(problems);
    CHECK(Light(made, false) > 0.2);
}
void KeptAfterGivingUp() {
    Hooked hooked;
    GiveUp(hooked);
    for (int frame = 0; frame < 5; ++frame)
        CHECK(std::abs(hooked.Frame(true) - kOriginal) < 0.001 && hooked.Now() == WIDE_ORIGINAL && !hooked.ContinuedNow());
}
void PresentersAlike() {
    for (const TsrSize size : kSizes) {
        const OpenGL::PostPlan plan = OpenGL::PlanPicture(false, false, false, size.width, size.height, size.width, size.height);
        CHECK(!plan.Any() && plan.width == size.width && plan.height == size.height);
    }
}
void WholeTargetShown() {
    for (const TsrSize size : kSizes) {
        CHECK(!TsrPicture::Cover(size.width, size.height, size.width, size.height, false, 0).any);
        CHECK(TsrPicture::Cover(size.width, size.height, size.width, size.height, false, float(kOriginal)).any);
    }
}
void OpeningInTheCode() {
    StreamCode* const code = CodeOf("CUSA19610-1.00");
    if (!code) return;
    Fresh fresh;
    Layout before, after;
    REQUIRE(after.Show(kCanvas) == TITLE_ART_SHOWN);
    for (const float gone : {0.f, 0.5f, 1.f}) {
        const std::vector<Placed> placed = OpeningTitle(gone);
        const Canvas original = Paint(Frame(before, placed, Through(*code)), -1280, 1280), made = Paint(Frame(after, placed, Through(*code)), -1280, 1280);
        Problems problems;
        AskCentre(problems, original, made);
        AskSides(problems, made);
        Clean(problems);
    }
}
void BothFrames() {
    Hooked hooked;
    for (const uint32_t frame : {0u, 1u, 0u, 1u}) {
        hooked.game.Covers({kHud}, frame);
        hooked.Painting(hooked.layout);
        hooked.game.Covers({kHud}, frame ^ 1);
        CHECK(WideGame::Kept() == 0 && hooked.Now() == WIDE_TITLE);
    }
}

// ----------------------------------------- 256-270: Exit Game, Skip Intro, languages, returns and recovery ---

// A digest of what the card is given of every original sprite, whatever was added around it.
uint64_t OriginalsOf(RealLayout& title, const std::vector<uint16_t>& counts) {
    uint64_t digest = 0xcbf29ce484222325u;
    for (size_t e = 0; e < counts.size(); ++e) {
        const uint8_t* const element = title.Table(6) + e * kElementBytes;
        const uint32_t end = Layout::Read<uint32_t>(element + 16) + Layout::Read<uint16_t>(element + 22);
        for (uint32_t i = end - counts[e]; i < end; ++i) {
            const Vertices given = ByAddress(title.file(), title.Table(4) + size_t(i) * kSpriteBytes);
            uint64_t words[sizeof(given) / 8];
            std::memcpy(words, &given, sizeof(words));
            for (const uint64_t word : words) digest = (digest ^ word) * 0x100000001b3u;
        }
    }
    return digest;
}
struct Compared {
    std::string name;
    uint64_t original, exit_game, wide, wide_then_exit, exit_then_wide, installed_again, returned, other_language, other_size;
    bool grew;
};
const std::vector<Compared>& Comparisons() {
    static const std::vector<Compared> all = [] {
        std::vector<Compared> made;
        std::vector<uint64_t> spoken; // the languages of a build, loaded one after the other without a new start
        for (const char* const key : kBuilds) {
            const GameBuild& build = BuildOf(key);
            std::vector<official::Found> files;
            for (const std::string& language : Languages(build)) files.push_back(official::Find(build, "GUI/title.mbs", {language}));
            const auto counts_of = [](RealLayout& title) {
                std::vector<uint16_t> counts;
                for (uint32_t e = 0; e < Elements(title); ++e) counts.push_back(Layout::Read<uint16_t>(title.Table(6) + e * kElementBytes + 22));
                return counts;
            };
            spoken.clear();
            {
                Fresh fresh;
                for (const official::Found& found : files) {
                    if (found.bytes.empty()) continue;
                    RealLayout title(found.bytes);
                    const auto counts = counts_of(title);
                    title.Show(kCanvas);
                    spoken.push_back(OriginalsOf(title, counts));
                }
            }
            size_t next = 0;
            for (size_t i = 0; i < files.size(); ++i) {
                if (files[i].bytes.empty()) continue;
                const std::string language = Languages(build)[i];
                Fresh fresh;
                Compared one{};
                one.name = std::string(key) + " " + language;
                RealLayout original(files[i].bytes);
                const std::vector<uint16_t> counts = counts_of(original);
                one.original = OriginalsOf(original, counts);
                RealLayout exit(files[i].bytes);
                REQUIRE(PatchLoaded(exit, language) == EXIT_GAME_PATCHED);
                one.exit_game = OriginalsOf(exit, counts);
                RealLayout wide(files[i].bytes);
                one.grew = wide.Show(kCanvas) == TITLE_ART_SHOWN && wide.Count(4) > original.Count(4);
                one.wide = OriginalsOf(wide, counts);
                REQUIRE(PatchLoaded(wide, language) == EXIT_GAME_PATCHED);
                one.wide_then_exit = OriginalsOf(wide, counts);
                wide.Show(kCanvas);
                CHECK(PatchLoaded(wide, language) == EXIT_GAME_ALREADY);
                one.installed_again = OriginalsOf(wide, counts);
                RealLayout returned(files[i].bytes);
                one.grew &= returned.Show(kCanvas) == TITLE_ART_SHOWN;
                one.returned = OriginalsOf(returned, counts);
                REQUIRE(exit.Show(kCanvas) == TITLE_ART_SHOWN);
                one.exit_then_wide = OriginalsOf(exit, counts);
                RealLayout wider(files[i].bytes);
                one.grew &= wider.Show(kWidestCanvas) == TITLE_ART_SHOWN;
                one.other_size = OriginalsOf(wider, counts);
                one.other_language = spoken[next++];
                made.push_back(one);
            }
        }
        return made;
    }();
    return all;
}
// The layouts that are not here, each by its build and language.
std::string MissingLayouts() {
    static const std::string missing = [] {
        std::string text;
        for (const char* const key : kBuilds) {
            const GameBuild& build = BuildOf(key);
            for (const std::string& language : Languages(build)) {
                const official::Found found = official::Find(build, "GUI/title.mbs", {language});
                if (found.bytes.empty()) text += (text.empty() ? "" : "; ") + std::string(key) + " " + language + ": " + found.why;
            }
        }
        return text;
    }();
    return missing;
}
void Compare(const std::function<bool(const Compared&)>& holds) {
    for (const Compared& one : Comparisons()) {
        const About about(one.name);
        CHECK(holds(one));
    }
    if (!MissingLayouts().empty()) Skip("GUI/title.mbs is not here for " + MissingLayouts());
}
void OnlyOriginal() { Compare([](const Compared& c) { return c.original != 0; }); }
void OnlyExitGame() { Compare([](const Compared& c) { return c.exit_game != c.original; }); }
// The layout with what was added to these elements alone; with none it is the game's own, in the new tables.
void EachPartAlone() {
    const std::vector<std::vector<size_t>> parts{{}, {kPainting}, {kLeftRubble, kRightRubble}, {kSlope, kPole}, {kGlow}};
    for (const std::vector<size_t>& part : parts) {
        const About about(part.empty() ? "nothing added" : "element " + std::to_string(part.front()));
        Fresh fresh;
        Layout layout;
        const Canvas original = Paint(Frame(layout), -kCanvas / 4.0, kCanvas / 4.0);
        std::array<uint16_t, kElements> own{};
        for (const size_t element : kExtended) own[element] = uint16_t(layout.Count(element));
        REQUIRE(layout.Show(kCanvas) == TITLE_ART_SHOWN);
        for (const size_t element : kExtended) {
            if (std::ranges::find(part, element) != part.end()) continue;
            const uint32_t first = layout.First(element) + layout.Count(element) - own[element];
            std::memcpy(layout.Element(element) + 16, &first, 4);
            std::memcpy(layout.Element(element) + 22, &own[element], 2);
        }
        Problems problems;
        const Canvas made = Paint(Frame(layout), -kCanvas / 4.0, kCanvas / 4.0);
        AskCentre(problems, original, made);
        AskMarkers(problems, original, made);
        Clean(problems);
    }
}
void OnlyUltrawide() {
    Compare([](const Compared& c) { return c.grew && c.wide == c.original; });
    EachPartAlone();
}
void Together() { Compare([](const Compared& c) { return c.wide_then_exit == c.exit_game && c.exit_then_wide == c.exit_game; }); }
void InstalledAgain() { Compare([](const Compared& c) { return c.installed_again == c.exit_game; }); }
void ReturnedToTitle() { Compare([](const Compared& c) { return c.returned == c.original; }); }
void AnotherLanguage() { Compare([](const Compared& c) { return c.other_language == c.original; }); }
void AnotherSize() { Compare([](const Compared& c) { return c.other_size == c.original; }); }

// With Skip Intro the first frame of all is the waiting title.
void TitleFirst() {
    Hooked hooked;
    card::Connect(runtime_memory_port_reads);
    const std::vector<Quad> before = title::Frame(hooked.layout);
    CHECK(hooked.Frame(true) == 0 && hooked.Now() == WIDE_TITLE);
    Frames frames{before, title::Frame(hooked.layout), {}, {}, kCanvas / 2.0};
    frames.original = Paint(frames.before, -frames.half, frames.half);
    frames.made = Paint(frames.after, -frames.half, frames.half);
    Clean(PictureRule(frames));
    CHECK(hooked.Frame(true) == 0 && title_art_report().confirmed);
}
void TwentyReturns() {
    Fresh fresh;
    for (int round = 0; round < 20; ++round) {
        Layout layout;
        REQUIRE(layout.ShowCounted(kCanvas) == TITLE_ART_SHOWN);
        CHECK(!title_art_report().confirmed);
        CHECK(Frame(layout).size() > 100);
        CHECK(layout.ShowCounted(kCanvas) == TITLE_ART_SHOWN && title_art_report().confirmed);
    }
    CHECK(card::asked == 1);
}
void MemoryOnce() {
    Fresh fresh;
    std::vector<std::unique_ptr<Layout>> loaded;
    size_t bytes = 0;
    for (int round = 0; round < 12; ++round) {
        loaded.push_back(std::make_unique<Layout>());
        REQUIRE(loaded.back()->Show(kCanvas) == TITLE_ART_SHOWN);
        if (!round) bytes = title_art_cost().bytes;
    }
    CHECK(title_art_cost().bytes == bytes && card::taken.size() == 1 && card::taken[0].second <= bytes);
}
int tried = 0, looks = 0;
void* CountedNoMemory(uint64_t) { return ++tried, nullptr; }
int CountedReadable(const void* start, uint64_t size) { return ++looks, Readable(start, size); }
void AskedOnceOnly() {
    Fresh fresh;
    Layout layout;
    const TitleArtMemory none{CountedReadable, card::Drawable, CountedNoMemory, nullptr};
    tried = 0;
    for (int frame = 0; frame < 100; ++frame) {
        looks = 0;
        CHECK(title_art_show(layout.file(), layout.Element(kPainting), kCanvas, &none) == TITLE_ART_REFUSED);
        CHECK(!frame || looks == 1);
    }
    CHECK(tried == 1);
}
TitleArtResult Unread(Layout& layout, int frames = kLongEnough) {
    TitleArtResult result = TITLE_ART_OTHER;
    for (int frame = 0; frame < frames; ++frame) result = layout.ShowCounted(kCanvas);
    return result;
}
void LabelsComeBackToo() {
    Fresh fresh;
    Layout layout;
    uint8_t* const own = layout.Table(0);
    REQUIRE(layout.ShowCounted(kCanvas) == TITLE_ART_SHOWN && layout.Table(0) != own);
    const size_t label = layout.First(kLettering) * kColourBytes;
    std::memset(layout.Table(0) + label, 0x12, kColourBytes);
    CHECK(Unread(layout) == TITLE_ART_REFUSED && layout.Table(0) == own && own[label] == 0x12 && own[label + kColourBytes - 1] == 0x12);
}
void ReloadedAfterGivingUp() {
    Fresh fresh;
    Layout layout;
    REQUIRE(Unread(layout) == TITLE_ART_REFUSED);
    Layout again;
    const Bytes before = again.Bytes();
    CHECK(again.ShowCounted(kCanvas) == TITLE_ART_REFUSED && again.Bytes() == before);
}
void OffAfterGivingUp() {
    Fresh fresh;
    Layout layout;
    REQUIRE(Unread(layout) == TITLE_ART_REFUSED);
    const Bytes before = layout.Bytes();
    CHECK(layout.ShowCounted(1920) == TITLE_ART_OTHER && layout.Bytes() == before);
}

// ------------------------------------------------------------- 271-280: the game's own title when it fails ---

constexpr const char* kNoMemory = "there is no memory for it that the graphics card reads";
constexpr const char* kNotDrawable = "the graphics card could not read its memory";
void RefusedWith(const TitleArtMemory& memory, const char* why) {
    Fresh fresh;
    Layout layout;
    const Bytes before = layout.Bytes();
    Refused(layout, title_art_show(layout.file(), layout.Element(kPainting), kCanvas, &memory), before, why);
}
void NobodyToAsk() { RefusedWith({Readable, card::Drawable, nullptr, nullptr}, kNoMemory); }
void NoneLeft() { RefusedWith({Readable, card::Drawable, NoMemory, nullptr}, kNoMemory); }
std::vector<std::vector<uint64_t>> heap;
void* FromHeap(uint64_t size) { return heap.emplace_back(size / 8 + 1).data(); }
void HeapRefused() {
    RefusedWith({Readable, card::Drawable, FromHeap, nullptr}, kNotDrawable);
    RefusedWith({Readable, nullptr, card::Take, nullptr}, kNotDrawable);
}
void ThroughTheHooks(void* (*take)(uint64_t)) {
    Hooked hooked;
    const Bytes before = hooked.layout.Bytes();
    wide_view_set_card_memory(take, runtime_memory_port_reads);
    for (int frame = 0; frame < 3; ++frame) CHECK(std::abs(hooked.Frame(true) - kOriginal) < 0.001);
    CHECK(hooked.layout.Bytes() == before && std::string_view(title_art_report().refusal) == kNotDrawable);
}
void HeapInTheHooks() { ThroughTheHooks(FromHeap); }
void PastFortyBits() {
    ThroughTheHooks([](uint64_t) { return reinterpret_cast<void*>(card::kAddresses - 0x4000); });
}
void OneAttempt() {
    Fresh fresh;
    std::vector<std::unique_ptr<Layout>> loaded;
    const TitleArtMemory none{Readable, card::Drawable, CountedNoMemory, nullptr};
    tried = 0;
    for (int i = 0; i < 5; ++i) {
        loaded.push_back(std::make_unique<Layout>());
        const Bytes before = loaded.back()->Bytes();
        CHECK(title_art_show(loaded.back()->file(), loaded.back()->Element(kPainting), kCanvas, &none) == TITLE_ART_REFUSED);
        CHECK(loaded.back()->Bytes() == before);
    }
    CHECK(tried == 1);
}
void NeverRead() {
    for (const uint8_t version : {uint8_t(6), uint8_t(7), uint8_t(8)}) {
        Fresh fresh;
        Layout layout(Layers(), version);
        const Bytes before = layout.Bytes();
        REQUIRE(layout.ShowCounted(kCanvas) == TITLE_ART_SHOWN && layout.Bytes() != before);
        Refused(layout, Unread(layout), before, "the graphics card was never given the wider layout");
    }
}
void ReadLate() {
    Fresh fresh;
    Layout layout;
    REQUIRE(Unread(layout, 50) == TITLE_ART_SHOWN);
    Frame(layout);
    CHECK(Unread(layout, 3 * kLongEnough) == TITLE_ART_SHOWN && title_art_report().confirmed);
}
void OwnPictureBack() {
    Fresh fresh;
    Layout layout;
    const Canvas before = Paint(Frame(layout), -1280, 1280);
    REQUIRE(Unread(layout) == TITLE_ART_REFUSED);
    CHECK(Paint(Frame(layout), -1280, 1280).pixels == before.pixels);
}
void NarrowerStillTried() {
    Fresh fresh;
    Layout widest, wide, again;
    const TitleArtMemory none{Readable, card::Drawable, NoMemory, nullptr};
    REQUIRE(title_art_show(widest.file(), widest.Element(kPainting), kWidestCanvas, &none) == TITLE_ART_REFUSED);
    CHECK(wide.Show(kCanvas) == TITLE_ART_SHOWN && again.Show(kWidestCanvas) == TITLE_ART_REFUSED);
}

constexpr fixture::Scenario kScenarios[] = {
    {211, "USA 1.00's own vertex buffers", InTheGamesCode<0>},
    {212, "USA 1.01's own vertex buffers", InTheGamesCode<1>},
    {213, "USA 1.02's own vertex buffers", InTheGamesCode<2>},
    {214, "Europe 1.00's own vertex buffers", InTheGamesCode<3>},
    {215, "Europe 1.01's own vertex buffers", InTheGamesCode<4>},
    {216, "Japan 1.00's own vertex buffers", InTheGamesCode<5>},
    {217, "Japan 1.03's own vertex buffers", InTheGamesCode<6>},
    {218, "Japan 1.04's own vertex buffers", InTheGamesCode<7>},
    {219, "Asia's own vertex buffers", InTheGamesCode<8>},
    {220, "three buffers of six vertices and one draw a sprite", BuffersOfSix},
    {221, "the game reads 16 bits of a position's number", SixteenBits},
    {222, "the last number of a colour and of an area", LastRecords},
    {223, "more records than 16 bits number are refused", TooManyRecords},
    {224, "more sprites than an element counts are refused", TooManyInAnElement},
    {225, "more draws than a frame's commands hold are refused", TooManyDraws},
    {226, "the added tables lie where a card reads", TablesWhereCardsRead},
    {227, "the tables stay inside the memory that was asked for", NothingBesideTheTables},
    {228, "the port's part of the guest's memory", PortMemory},
    {229, "sizes that part does not have", PortMemoryRefused},
    {230, "what the video core asks for is counted", ReadsCounted},
    {231, "the process's heap is not given to a card", HeapIsNotGiven},
    {232, "what is added is drawn under the originals", AddedUnderOriginals},
    {233, "the originals are given as before", OriginalsGivenAsBefore},
    {234, "the real titles in their builds' code", RealTitlesInTheCode},
    {235, "layouts of the three versions", EveryVersion},
    {236, "every width up to 32:9", EveryWidth},
    {237, "the real titles stay far below the limits", FewDraws},
    {238, "a copy taken again is given whole", GivenOnReturn},
    {239, "what is written later is given too", LaterWritesGiven},
    {240, "several threads reading at once", SeveralReaders},
    {241, "the picture of a card at 21:9", PictureWide},
    {242, "the picture of a card at 32:9", PictureWidest},
    {243, "the sides of that picture are natural", QualityGiven},
    {244, "that picture is not black, in the middle or beside it", NotBlack},
    {245, "a fade from black ends", FadeEnds},
    {246, "a long black fade is not taken for a failure", LongBlack},
    {247, "session 088's 34 and 478 of 512 frames", PassesOfSession088},
    {248, "gameplay after the title was given up", GameplayAfterGivingUp},
    {249, "without memory the passes are those of session 085", RefusedAsIn085},
    {250, "without memory the picture is the original", RefusedPicture},
    {251, "a title given up stays at 16:9", KeptAfterGivingUp},
    {252, "OpenGL and Direct3D 11 show the whole target", PresentersAlike},
    {253, "nothing is covered over the title, both sides otherwise", WholeTargetShown},
    {254, "the opening in the game's code", OpeningInTheCode},
    {255, "both of the two frames in turn", BothFrames},
    {256, "comparison: the original", OnlyOriginal},
    {257, "comparison: only Exit Game", OnlyExitGame},
    {258, "comparison: only True Ultrawide, whole and part by part", OnlyUltrawide},
    {259, "comparison: both, in either order", Together},
    {260, "comparison: shown again after Exit Game", InstalledAgain},
    {261, "comparison: back on the title", ReturnedToTitle},
    {262, "comparison: after another language", AnotherLanguage},
    {263, "comparison: after another resolution", AnotherSize},
    {264, "the title as the very first frame, as with Skip Intro", TitleFirst},
    {265, "twenty returns, each read by the card", TwentyReturns},
    {266, "returns take no more memory", MemoryOnce},
    {267, "a refused title costs one look a frame", AskedOnceOnly},
    {268, "Exit Game's labels survive giving up", LabelsComeBackToo},
    {269, "a title loaded again after giving up", ReloadedAfterGivingUp},
    {270, "16:9 after giving up", OffAfterGivingUp},
    {271, "nobody to ask for memory", NobodyToAsk},
    {272, "no memory left", NoneLeft},
    {273, "memory of the heap is refused", HeapRefused},
    {274, "memory of the heap is refused in the hooks", HeapInTheHooks},
    {275, "an address of more than 40 bits is refused", PastFortyBits},
    {276, "one attempt for a session", OneAttempt},
    {277, "a layout no card reads is put back byte for byte", NeverRead},
    {278, "a card that reads late", ReadLate},
    {279, "the picture after giving up is the original", OwnPictureBack},
    {280, "a failure at 32:9 leaves 21:9 its chance", NarrowerStillTried},
};
static_assert(std::size(kScenarios) == 70);

} // namespace

int main(int argc, char** argv) { return fixture::RunIsolated<kScenarios>("ultrawide title, what a card is given", argc, argv); }
