// Counterproofs of the wider title: each rule first finds nothing wrong, then the defect it is there for, put into the frame
// the product made, into what it is given, or between the game's code and its hooks. Accesses that must not happen run in a
// process of their own.
#include "title_fixture.h"

#include "announced.h"
#include "title_streams.h"
#include "cheats_window_ultrawide_defects/wide_defects.h"
#include "tsr_picture.h"
#include "video_core/renderer_opengl/gl_post_plan.h"

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace title;

namespace {

constexpr TsrSize kWide{3414, 1440}, kWidest{5120, 1440};

template <typename Ask> void Proves(const char* problem, Ask&& ask) {
    const Problems sound = ask(false), found = ask(true);
    const About about("sound: " + Shown(sound) + "; with the defect: " + Shown(found));
    CHECK(sound.empty() && found.contains(problem));
}

// ------------------------------------------------------------------ 121-133, 146: the frame itself ---

using Change = std::function<void(std::vector<Quad>&)>;
void Picture(const char* problem, const Change& defect) {
    Proves(problem, [&](bool with) {
        Fresh fresh;
        Layout layout;
        Frames frames = FramesAt(layout, kWidest);
        if (with) {
            defect(frames.after);
            frames.made = Paint(frames.after, -frames.half, frames.half);
        }
        return PictureRule(frames);
    });
}
template <typename Select, typename Move> void Each(std::vector<Quad>& quads, Select&& select, Move&& move) {
    for (Quad& quad : quads) {
        if (!select(quad)) continue;
        for (auto& point : quad.at) move(point);
    }
}
bool Every(const Quad&) { return true; }
bool Originals(const Quad& quad) { return quad.element == kPainting && !quad.added; }
bool Copies(const Quad& quad) { return quad.element == kPainting && quad.added; }
// A second quad of the first one that fits, moved across.
template <typename Select> void Duplicate(std::vector<Quad>& quads, Select&& select, float across) {
    const auto found = std::ranges::find_if(quads, select);
    REQUIRE(found != quads.end());
    Quad copy = *found;
    for (auto& point : copy.at) point[0] += across;
    quads.push_back(copy);
}
void UniformZoom() {
    Picture("central changed", [](auto& quads) { Each(quads, Every, [](auto& p) { p[0] *= 1.335f, p[1] *= 1.335f; }); });
}
void CutTop() {
    Picture("central changed", [](auto& quads) { Each(quads, Every, [](auto& p) { p[1] = std::max(p[1], -460.f); }); });
}
void CutBottom() {
    Picture("central changed", [](auto& quads) { Each(quads, Every, [](auto& p) { p[1] = std::min(p[1], 460.f); }); });
}
void Stretched() {
    Picture("robot resized", [](auto& quads) { Each(quads, Originals, [](auto& p) { p[0] *= 1.1f; }); });
}
void Taller() {
    Picture("figure resized", [](auto& quads) { Each(quads, Originals, [](auto& p) { p[1] *= 1.1f; }); });
}
void ProtagonistMoved() {
    Picture("figure moved", [](auto& quads) { Each(quads, Originals, [](auto& p) { p[0] += 8; }); });
}
void LogoMoved() {
    Picture("logo moved", [](auto& quads) { Each(quads, [](const Quad& q) { return q.element == kLettering; }, [](auto& p) { p[1] += 12; }); });
}
void CharacterTwice() {
    Picture("figure duplicated", [](auto& quads) {
        int tile = 0;
        Duplicate(quads, [&](const Quad& q) { return Originals(q) && tile++ == 6; }, -1100);
    });
}
void LogoTwice() {
    Picture("logo duplicated", [](auto& quads) { Duplicate(quads, [](const Quad& q) { return q.element == kLettering; }, 1200); });
}
void Seamed() {
    Picture("seam", [](auto& quads) { Each(quads, Copies, [](auto& p) { p[0] += p[0] < 0 ? -3.f : 3.f; }); });
}
void BarInside() {
    Picture("side uncovered", [](auto& quads) {
        std::erase_if(quads, [](const Quad& q) { return Copies(q) && q.at[0][0] < -1400 && q.at[3][0] < -1400; });
    });
}
void CentreOverwritten() {
    Picture("central changed", [](auto& quads) {
        Duplicate(quads, [](const Quad& q) { return Copies(q) && q.at[0][0] < -960; }, 1400);
    });
}
void AspectChanged() {
    Picture("central changed", [](auto& quads) { Each(quads, Every, [](auto& p) { p[0] *= 1.05f; }); });
}
void ShiftedALine() {
    Picture("central changed", [](auto& quads) { Each(quads, Every, [](auto& p) { p[1] += 4; }); }); // one pixel of the composed frame
}

// ---------------------------------------------------- 134-139, 141, 147-148, 150: through the hooks ---

struct Defective {
    explicit Defective(WideDefect defect) { wide_defect = defect; }
    ~Defective() { wide_defect = WIDE_SOUND; }
};
struct Hooked {
    Fresh fresh;
    WideGame game{WideFormOf("CUSA19610-1.00")};
    Layout layout;
    Shot original = OriginalShot(game);
    explicit Hooked(TsrSize target = kWide) {
        REQUIRE(game.Install(target));
        game.Take(target);
    }
    void Painting() {
        const Placed placed = WaitingTitle()[0];
        const Matrix matrix{placed.sx, 0, 0, 0, 0, placed.sy, 0, 0, 0, 0, 1, 0, placed.tx, placed.ty, 0, 1};
        game.Queue(layout.file(), {layout.Element(kVeil), layout.Element(kPainting), layout.Element(2), layout.Element(3)}, matrix);
    }
    WideComposition Now() const { return wide_view_compositions().now; }
    bool Continued() const { return layout.SpriteCount() > layout.originals(); }
};
// A scene without the title: its sides stay as before and the title's layout is not continued.
void NoExtension(bool world, const std::function<void(Hooked&)>& scene) {
    Proves("layout continued", [&](bool leftover) {
        Hooked hooked;
        Begin(hooked.game, world);
        scene(hooked);
        if (leftover) hooked.Painting();
        const double kept = End(hooked.game, world);
        Problems problems;
        if (hooked.Now() == WIDE_TITLE) problems.insert("title composition");
        if (!world && kept == 0) problems.insert("sides uncovered");
        if (hooked.Continued()) problems.insert("layout continued");
        return problems;
    });
}
const SpriteLayer kHudText{.sprites = {{4}}, .part = "hud", .bounds = {-420, 120, 420, 420}};
const SpriteLayer kFullPicture{.sprites = {{0}, {2}}, .part = "scene"};
void DuringGameplay() { NoExtension(true, [](Hooked& h) { h.game.Queue(kHudText); }); }
void DuringCutscene() {
    NoExtension(false, [](Hooked& h) { h.game.ShowIllustration(WIDE_SITE_ART_0), h.game.Queue(kHudText); });
}
void DuringVideo() { NoExtension(false, [](Hooked& h) { h.game.Queue(kFullPicture); }); }
void DuringPrologue() { NoExtension(false, [](Hooked& h) { h.game.Queue(kFullPicture), h.game.Queue(kHudText); }); }
void DuringRecord() {
    NoExtension(false, [](Hooked& h) { h.game.Queue(kFullPicture), h.game.Queue(kHudText), h.game.Queue(kHudText); });
}
void WithUltrawideOff() {
    Proves("layout continued", [](bool on) {
        Hooked hooked(on ? kWide : TsrSize{1920, 1080});
        Begin(hooked.game, false);
        hooked.Painting();
        End(hooked.game, false);
        Problems problems;
        if (hooked.Continued()) problems.insert("layout continued");
        return problems;
    });
}
void ThroughBlack() {
    const SpriteLayer panel{.sprites = {{0}, {0, true}}, .part = "wipe", .colour = {0, 0, 0, 0xff}, .shade = {0, 0, 0}};
    Proves("sides uncovered behind black", [&](bool open) {
        const Defective with(open ? WIDE_PANEL_OPEN : WIDE_SOUND);
        Hooked hooked;
        Begin(hooked.game, false);
        hooked.Painting();
        hooked.game.Queue(panel);
        const double kept = End(hooked.game, false);
        Problems problems;
        if (std::abs(kept - kOriginal) > 0.001 || hooked.Now() != WIDE_CLOSED) problems.insert("sides uncovered behind black");
        return problems;
    });
}
void OpenGlCovered() {
    Proves("the title's sides covered", [](bool scissored) {
        const Defective with(scissored ? WIDE_SCISSOR_169 : WIDE_SOUND);
        Hooked hooked;
        Begin(hooked.game, false);
        hooked.Painting();
        const float kept = float(End(hooked.game, false));
        const OpenGL::PostPlan plan = OpenGL::PlanPicture(false, false, false, kWide.width, kWide.height, 3440, 1440);
        Problems problems;
        if (plan.width != kWide.width || TsrPicture::Cover(plan.width, plan.height, 3440, 1440, false, kept).any)
            problems.insert("the title's sides covered");
        return problems;
    });
}
void Direct3DLeftOpen() {
    Proves("sides left open after the title", [](bool never) {
        const Defective with(never ? WIDE_NEVER_COVERED : WIDE_SOUND);
        Hooked hooked;
        Begin(hooked.game, false);
        hooked.Painting();
        End(hooked.game, false);
        Begin(hooked.game, false);
        hooked.game.Queue(kFullPicture);
        const float kept = float(End(hooked.game, false));
        Problems problems;
        if (!TsrPicture::Cover(kWide.width, kWide.height, 1920, 1080, false, kept).any) problems.insert("sides left open after the title");
        return problems;
    });
}
void GameplayFraming() {
    Proves("the world's framing changed", [](bool taller) {
        const Defective with(taller ? WIDE_VERTICAL_FOV : WIDE_SOUND);
        Hooked hooked;
        Begin(hooked.game, false);
        hooked.Painting();
        End(hooked.game, false);
        Problems problems;
        if (!WorldRule(hooked.game, hooked.original, kWide).empty()) problems.insert("the world's framing changed");
        return problems;
    });
}

// ------------------------------------------------- 140, 144, 145, 149: the copies and what they are for ---

std::array<std::vector<uint8_t>, 4> Records(const Layout& layout) {
    const auto of = [&](int section, size_t size) {
        return std::vector<uint8_t>(layout.Table(section), layout.Table(section) + layout.originals() * size);
    };
    return {of(0, kColourBytes), of(1, kQuadBytes), of(2, kQuadBytes), of(4, kSpriteBytes)};
}
constexpr int kSections[4] = {0, 1, 2, 4};
// Every table of a continued layout begins with its own records.
Problems OwnRecords(const Layout& layout, const std::array<std::vector<uint8_t>, 4>& own) {
    Problems problems;
    for (int i = 0; i < 4; ++i) {
        if (std::memcmp(layout.Table(kSections[i]), own[i].data(), own[i].size())) problems.insert("another layout's records");
    }
    return problems;
}
void CopiesOfAnother(uint8_t version, size_t element, size_t sprite) {
    Proves("another layout's records", [&](bool shared) {
        Fresh fresh;
        Sprites layers = Layers();
        layers[element][sprite].y0 += 4;
        layers[element][sprite].v1 += 0.01f;
        Layout first, second(layers, version);
        const auto own = Records(second);
        REQUIRE(first.Show(2561) == TITLE_ART_SHOWN && second.Show(2561) == TITLE_ART_SHOWN);
        if (shared) {
            for (const int section : kSections) second.SetTable(section, first.Table(section));
        }
        return OwnRecords(second, own);
    });
}
void AnotherBuildsCopies() { CopiesOfAnother(8, kLeftRubble, 0); }
void AnotherLanguagesCopies() { CopiesOfAnother(7, kLettering, 1); }
void CopiesGoneAfterLeaving() {
    Proves("copies gone", [](bool released) {
        Fresh fresh;
        Layout layout;
        REQUIRE(layout.Show(2561) == TITLE_ART_SHOWN);
        if (released) title_art_reset();
        Problems problems;
        for (const int section : kSections) {
            if (title_art_section(layout.Table(section), nullptr) != section) problems.insert("copies gone");
        }
        return problems;
    });
}
int asked = 0;
int Counted(const void* start, uint64_t size) {
    ++asked;
    return Readable(start, size);
}
void WorkEveryFrame() {
    Proves("work every frame", [](bool rebuilt) {
        Fresh fresh;
        Layout layout;
        const std::vector<uint8_t> original = layout.Bytes();
        REQUIRE(layout.Show(2561) == TITLE_ART_SHOWN);
        Problems problems;
        for (int frame = 0; frame < 5; ++frame) {
            if (rebuilt) {
                title_art_reset();
                std::memcpy(layout.file(), original.data(), original.size());
            }
            asked = 0;
            ShowWith(layout.file(), layout.Element(kPainting), 2561, Counted);
            if (asked > 1) problems.insert("work every frame");
        }
        return problems;
    });
}

// ------------------------------------------------------------------ 142, 143: reads that must not be ---

constexpr int kSurvived = 0, kFaulted = 42, kNotRun = 43;
int Believed(const void*, uint64_t) { return 1; }

void ReadReleasedFile(bool believing) {
    const Walled wall(0, false);
    Layout layout;
    ShowWith(wall.data(), layout.Element(kPainting), 2561, believing ? Believed : Readable);
}
// The sprite table ends two records early, right before a page without access.
void ReadShortTable(bool believing) {
    Layout layout;
    const size_t size = (layout.originals() - 2) * kSpriteBytes;
    const Walled wall(size, false);
    std::memcpy(wall.data(), layout.Table(4), size);
    layout.SetTable(4, wall.data());
    ShowWith(layout.file(), layout.Element(kPainting), 2561, believing ? Believed : Readable);
}
#ifdef _WIN32
LONG CALLBACK OnFault(EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) TerminateProcess(GetCurrentProcess(), kFaulted);
    return EXCEPTION_CONTINUE_SEARCH;
}
#else
void OnFault(int) { _exit(kFaulted); }
#endif
std::string program;
int RunChild(std::string_view name, bool believing) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    AddVectoredExceptionHandler(1, OnFault);
#else
    std::signal(SIGSEGV, OnFault);
#endif
    if (name == "released") ReadReleasedFile(believing);
    else if (name == "short") ReadShortTable(believing);
    else return kNotRun;
    return kSurvived;
}
int Child(const char* name, const char* how) {
#ifdef _WIN32
    const std::string quoted = "\"" + program + "\"";
    return int(_spawnl(_P_WAIT, program.c_str(), quoted.c_str(), "--child", name, how, nullptr));
#else
    std::fflush(stdout);
    const pid_t child = fork();
    if (!child) {
        execl("/proc/self/exe", program.c_str(), "--child", name, how, nullptr);
        _exit(kNotRun);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : kNotRun;
#endif
}
void Faults(const char* name) {
    const int sound = Child(name, "sound"), defective = Child(name, "defect");
    const About about(Text("ends with %d, with the defect with %d", sound, defective));
    CHECK(sound == kSurvived && defective == kFaulted);
}
void InvalidAccess() { Faults("released"); }
void IncompleteAccepted() { Faults("short"); }

// ------------------------------------------------------- 201-210: what the sides are, and how long they are ---

void Natural(const char* problem, const Change& defect) {
    Proves(problem, [&](bool with) {
        Fresh fresh;
        Layout layout;
        Frames frames = FramesAt(layout, kWidest);
        if (with) defect(frames.after);
        return QualityRule(frames);
    });
}
void StretchedSides() {
    Natural("stretched", [](auto& quads) {
        Each(quads, Copies, [](auto& p) {
            const float edge = float(kEdges[p[0] > 0]);
            p[0] = edge + (p[0] - edge) * 1.8f;
        });
    });
}
void ReflectedBuildings() {
    Natural("reflected", [](auto& quads) {
        std::erase_if(quads, Copies);
        const std::vector<Quad> tiles = Of(quads, kPainting);
        for (const Quad& tile : tiles) {
            for (const double edge : kEdges) {
                Quad mirrored = tile;
                for (const auto& [to, from] : {std::pair{0, 3}, std::pair{1, 2}, std::pair{2, 1}, std::pair{3, 0}}) {
                    mirrored.at[to] = {float(2 * edge) - tile.at[from][0], tile.at[from][1]};
                    mirrored.uv[to] = tile.uv[from];
                }
                if (std::abs(mirrored.at[0][0] + mirrored.at[3][0]) / 2 > 966) quads.insert(quads.begin(), mirrored);
            }
        }
    });
}
bool AddedRubble(const Quad& quad) { return quad.added && quad.element != kPainting; }
void StepInTheRubble() {
    Natural("step", [](auto& quads) {
        std::erase_if(quads, [](const Quad& q) { return AddedRubble(q) && q.colour[0][3] != q.colour[3][3]; });
    });
}
void GapInTheRubble() {
    Natural("gap", [](auto& quads) { Each(quads, AddedRubble, [](auto& p) { p[0] += p[0] < 0 ? -6.f : 6.f; }); });
}
void RepeatedPatch() {
    Natural("repeated", [](auto& quads) {
        std::erase_if(quads, [](const Quad& q) { return Copies(q) && q.at[0][0] < 0; });
        constexpr float kFrom = -409, kTo = -300, kWidth = kTo - kFrom;
        for (const int tile : {0, 5, 10}) {
            const auto& t = kTiles[tile];
            const auto u = [&](float x) { return (t[4] + (x - t[0] / 2.f) * 4) / 4096; };
            const float y0 = t[2] / 2.f * kScale, y1 = t[3] / 2.f * kScale, v0 = t[6] / 4096.f, v1 = t[7] / 4096.f;
            for (int n = 0; n < 6; ++n) {
                const float right = float(kEdges[0]) - float(n) * kWidth * kScale, left = right - kWidth * kScale;
                Quad quad{{{{left, y0}, {left, y1}, {right, y1}, {right, y0}}}, {{{u(kFrom), v0}, {u(kFrom), v1}, {u(kTo), v1}, {u(kTo), v0}}}, {}, 0,
                          kPainting, true, true, false};
                for (auto& colour : quad.colour) colour.fill(0xff);
                quads.push_back(quad);
            }
        }
    });
}
void OpaqueCentreChanged() {
    Picture("central changed", [](auto& quads) {
        Each(quads, Copies, [](auto& p) { p[0] += p[0] < 0 ? 60.f : -60.f; });
        std::ranges::stable_partition(quads, [](const Quad& q) { return !Copies(q); });
    });
}
void PetalsAt(const char* problem, const std::function<uint8_t(const Key&)>& opacity) {
    Proves(problem, [&](bool with) {
        Fresh fresh;
        const Paths paths = Petals();
        Layout layout;
        REQUIRE(layout.Show(2561) == TITLE_ART_SHOWN);
        size_t next = 0;
        for (const auto& path : paths) {
            for (const Key& key : path) {
                if (with) layout.Transform(next)[35] = opacity(key);
                ++next;
            }
        }
        Problems problems;
        AskPetals(problems, layout, paths);
        return problems;
    });
}
void PetalsCut() {
    PetalsAt("petal pops", [](const Key& key) { return key.opacity; });
    PetalsAt("petal changed inside", [](const Key& key) { return std::abs(key.x) > 470 ? uint8_t(0) : key.opacity; });
}
void KeptAfterLeaving() {
    Proves("the title's sides kept", [](bool kept_on) {
        const Defective with(kept_on ? WIDE_KEEPS_TITLE : WIDE_SOUND);
        Hooked hooked;
        Begin(hooked.game, false);
        hooked.Painting();
        End(hooked.game, false);
        Begin(hooked.game, false);
        hooked.game.Queue(kFullPicture);
        Problems problems;
        if (End(hooked.game, false) == 0) problems.insert("the title's sides kept");
        return problems;
    });
}
void StaleAfterExitGame() {
    Proves("another layout's records", [](bool stale) {
        Fresh fresh;
        Layout first, second;
        const auto own = Records(second);
        REQUIRE(first.Show(2561) == TITLE_ART_SHOWN);
        uint8_t* const label = first.Table(0) + first.First(kLettering) * kColourBytes;
        *label ^= 0x55; // Exit Game's label, written into the copy
        const uint8_t written = *label;
        REQUIRE(second.Show(2561) == TITLE_ART_SHOWN);
        if (stale) *label = written;
        return OwnRecords(second, own);
    });
}
void MadeEveryFrame() {
    Proves("made again", [](bool again) {
        Hooked hooked;
        const std::vector<uint8_t> original = hooked.layout.Bytes();
        int made = 0;
        for (int frame = 0; frame < 5; ++frame) {
            if (again) {
                made += title_art_cost().made;
                title_art_reset();
                std::memcpy(hooked.layout.file(), original.data(), original.size());
            }
            Begin(hooked.game, false);
            hooked.Painting();
            End(hooked.game, false);
        }
        Problems problems;
        if (made + title_art_cost().made > 1) problems.insert("made again");
        return problems;
    });
}

// ----------------------------------------------- 281-300: what no card shows, though the layout looks right ---

using Defect = std::function<void(Layout&)>;
const Fetch kByAddress = ByAddress;
Problems OnACard(const TitleArtMemory& memory, const Defect& defect, const Fetch& fetch = kByAddress, int shown_for = 2561, TsrSize target = kWide) {
    Fresh fresh;
    Layout layout;
    Frames frames;
    frames.half = CanvasWidth(target) / 2.0;
    frames.before = Frame(layout, WaitingTitle(), fetch);
    REQUIRE(title_art_show(layout.file(), layout.Element(kPainting), shown_for, &memory) == TITLE_ART_SHOWN);
    if (defect) defect(layout);
    frames.after = Frame(layout, WaitingTitle(), fetch);
    frames.original = Paint(frames.before, -frames.half, frames.half);
    frames.made = Paint(frames.after, -frames.half, frames.half);
    return PictureRule(frames);
}
constexpr TitleArtMemory kSound{Readable, card::Drawable, card::Take, nullptr};
void Shows(const char* problem, const Defect& defect) {
    Proves(problem, [&](bool with) { return OnACard(kSound, with ? defect : nullptr); });
}
void Drawn(const char* problem, const Change& defect) { Picture(problem, defect); }

std::vector<std::vector<uint64_t>> heap;
void* FromHeap(uint64_t size) { return heap.emplace_back(size / 8 + 1).data(); }
// As it was built then: tables from calloc, and nobody asked whether a card reads them.
constexpr TitleArtMemory kSession088{Readable, Believed, FromHeap, nullptr};
void Session088() {
    const auto black = [](const Fetch& fetch) {
        for (const char* const problem : {"robot lost", "figure lost", "logo lost", "prompt lost", "side uncovered", "central changed"})
            Proves(problem, [&](bool with) { return OnACard(with ? kSession088 : kSound, nullptr, fetch); });
    };
    black(ByAddress);
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build));
        if (StreamCode* const code = StreamsOf(BuildKey(build))) black(Through(*code));
        else ++missing;
    }
    lab::MissingImages(missing, SupportedBuilds().size());
}
void CountPast16Bits() {
    Shows("robot lost", [](Layout& layout) {
        const uint16_t wrapped = uint16_t(0x10000 + 5);
        std::memcpy(layout.Element(kPainting) + 22, &wrapped, 2);
    });
}
// The painting's own records past the numbers the game reads.
void NumberCutTo16Bits() {
    Shows("central changed", [](Layout& layout) {
        constexpr uint32_t kPast = 0x10000;
        uint64_t held = 0;
        REQUIRE(title_art_section(layout.Table(2), &held) == 2);
        auto* const table = static_cast<uint8_t*>(card::Take((kPast + 15) * kQuadBytes));
        std::memcpy(table, layout.Table(2), held);
        const uint32_t first = layout.First(kPainting) + layout.Count(kPainting) - 15;
        for (uint32_t i = 0; i < 15; ++i) {
            uint8_t* const sprite = layout.SpriteAt(first + i);
            const uint32_t number = kPast + i;
            std::memcpy(table + number * kQuadBytes, layout.Table(2) + Layout::Read<uint32_t>(sprite + 16) * kQuadBytes, kQuadBytes);
            std::memcpy(sprite + 16, &number, 4);
        }
        layout.SetTable(2, table);
    });
}
void WrongReference() {
    Shows("robot lost", [](Layout& layout) {
        const uint16_t outside = 0xfff0;
        for (uint32_t i = layout.First(kPainting); i < layout.First(kPainting) + layout.Count(kPainting); ++i)
            std::memcpy(layout.SpriteAt(i) + 12, &outside, 2);
    });
}
void OldPointer() {
    Shows("robot lost", [](Layout& layout) {
        uint64_t bytes = 0;
        REQUIRE(title_art_section(layout.Table(2), &bytes) == 2);
        std::memset(layout.Table(2), 0, bytes); // the tables moved on, the pointer did not
    });
}
void OutdatedLayout() {
    Proves("side uncovered", [](bool old) { return OnACard(kSound, nullptr, kByAddress, old ? 2561 : 3840, kWidest); });
}
void WrongSequence() {
    Shows("robot lost", [](Layout& layout) {
        const uint32_t other = layout.First(kLeftRubble);
        std::memcpy(layout.Element(kPainting) + 16, &other, 4);
    });
}
const SpriteLayer kFade{.sprites = {{0}, {0, true}}, .part = "wipe", .colour = {0, 0, 0, 0xff}, .shade = {0, 0, 0}};
void BlackForEver() {
    Proves("still black", [](bool stays) {
        Hooked hooked;
        for (int frame = 0; frame < 10; ++frame) {
            Begin(hooked.game, false);
            hooked.Painting();
            if (stays || frame < 5) hooked.game.Queue(kFade);
            End(hooked.game, false);
        }
        Problems problems;
        if (hooked.Now() != WIDE_TITLE) problems.insert("still black");
        return problems;
    });
}
void BlackOverTheEnd() {
    Drawn("robot lost", [](auto& quads) {
        Quad black = quads.front();
        black.at = {{{-1920, -540}, {-1920, 540}, {1920, 540}, {1920, -540}}};
        for (auto& colour : black.colour) colour = {0, 0, 0, 0xff};
        black.solid = true;
        black.light = false;
        quads.push_back(black);
    });
}
void AnotherTarget() {
    Drawn("robot lost", [](auto& quads) { quads.clear(); });
}
void OpenWithoutContent() {
    Proves("open without content", [](bool open) {
        const Defective with(open ? WIDE_NEVER_COVERED : WIDE_SOUND);
        Hooked hooked;
        wide_view_set_card_memory(nullptr, nullptr);
        Begin(hooked.game, false);
        hooked.Painting();
        const double kept = End(hooked.game, false);
        Problems problems;
        if (kept == 0 && !hooked.Continued()) problems.insert("open without content");
        return problems;
    });
}
void OriginalsNotDrawn() {
    Drawn("robot lost", [](auto& quads) { std::erase_if(quads, Originals); });
}
void DrawsDropped() {
    Drawn("robot lost", [](auto& quads) { quads.resize(100); });
}
void LabelInTheOldTable() {
    Proves("label not shown", [](bool old) {
        Fresh fresh;
        Layout layout;
        uint8_t* const own = layout.Table(0);
        REQUIRE(layout.Show(2561) == TITLE_ART_SHOWN);
        std::memset((old ? own : layout.Table(0)) + layout.First(kLettering) * kColourBytes, 0x12, kColourBytes);
        Problems problems;
        if (ByAddress(layout.file(), layout.SpriteAt(layout.First(kLettering))).colours[0] != 0x12) problems.insert("label not shown");
        return problems;
    });
}
void BeforeItIsLoaded() {
    Shows("robot lost", [](Layout& layout) { std::memset(layout.Table(2), 0, layout.originals() * kQuadBytes); });
}
void AfterItIsFreed() {
    Shows("robot lost", [](Layout& layout) {
        const auto [block, size] = card::taken.front();
        const uint32_t sprites = layout.SpriteCount();
        const std::vector<uint8_t> named(layout.Table(4), layout.Table(4) + sprites * kSpriteBytes);
        std::memset(block, 0xcc, size); // somebody else's now
        std::memcpy(layout.Table(4), named.data(), named.size());
    });
}
void HalfPutBack() {
    Proves("partly changed", [](bool half) {
        Fresh fresh;
        Layout layout;
        const std::vector<uint8_t> before = layout.Bytes();
        const TitleArtMemory unread{Readable, card::Drawable, card::Take, runtime_memory_port_reads};
        for (int frame = 0; frame < 100; ++frame) title_art_show(layout.file(), layout.Element(kPainting), 2561, &unread);
        if (half) {
            const uint32_t wrong = layout.originals();
            std::memcpy(layout.Element(kPainting) + 16, &wrong, 4);
        }
        Problems problems;
        if (layout.Bytes() != before) problems.insert("partly changed");
        return problems;
    });
}
void NoWayBack() {
    Proves("robot lost", [](bool without) {
        Fresh fresh;
        Layout layout;
        const Canvas original = Paint(Frame(layout), -1280, 1280);
        TitleArtMemory memory = kSession088;
        memory.reads = without ? nullptr : runtime_memory_port_reads;
        for (int frame = 0; frame < 100; ++frame) title_art_show(layout.file(), layout.Element(kPainting), 2561, &memory);
        Problems problems;
        AskMarkers(problems, original, Paint(Frame(layout), -1280, 1280));
        return problems;
    });
}
void TitleStateInAScene() {
    Proves("a scene left open", [](bool kept_on) {
        const Defective with(kept_on ? WIDE_KEEPS_TITLE : WIDE_SOUND);
        Hooked hooked;
        Begin(hooked.game, false);
        hooked.Painting();
        End(hooked.game, false);
        Begin(hooked.game, true);
        End(hooked.game, true);
        Problems problems;
        for (int frame = 0; frame < 3; ++frame) {
            Begin(hooked.game, false);
            hooked.game.Queue(kFullPicture);
            hooked.game.Queue(kHudText);
            if (End(hooked.game, false) == 0) problems.insert("a scene left open");
        }
        return problems;
    });
}
uint64_t always_more = 0;
void PreparedIsNotShown() {
    Proves("confirmed unread", [](bool believed) {
        Fresh fresh;
        Layout layout;
        TitleArtMemory memory = kSound;
        memory.reads = believed ? +[]() -> uint64_t { return ++always_more; } : runtime_memory_port_reads;
        for (int frame = 0; frame < 5; ++frame) title_art_show(layout.file(), layout.Element(kPainting), 2561, &memory);
        Problems problems;
        if (title_art_report().confirmed) problems.insert("confirmed unread");
        return problems;
    });
}

constexpr fixture::Scenario kScenarios[] = {
    {121, "session 084's uniform zoom", UniformZoom},
    {122, "the top cut off", CutTop},
    {123, "the bottom cut off", CutBottom},
    {124, "the characters stretched across", Stretched},
    {125, "the characters made taller", Taller},
    {126, "the protagonist moved", ProtagonistMoved},
    {127, "the logo moved", LogoMoved},
    {128, "a character shown twice", CharacterTwice},
    {129, "the logo shown twice", LogoTwice},
    {130, "a vertical seam", Seamed},
    {131, "a black bar inside the extension", BarInside},
    {132, "the 16:9 part painted over", CentreOverwritten},
    {133, "the composition's aspect changed", AspectChanged},
    {134, "the title's sides during gameplay", DuringGameplay},
    {135, "the title's sides during a cutscene", DuringCutscene},
    {136, "the title's sides during a video", DuringVideo},
    {137, "the title's sides during the Prologue", DuringPrologue},
    {138, "the title's sides during Record", DuringRecord},
    {139, "the extension with True Ultrawide off", WithUltrawideOff},
    {140, "copies released while the title still names them", CopiesGoneAfterLeaving},
    {141, "the extension through a black panel", ThroughBlack},
    {142, "session 083's invalid access again", InvalidAccess},
    {143, "an incomplete sprite table accepted", IncompleteAccepted},
    {144, "another build's copies", AnotherBuildsCopies},
    {145, "another language's copies", AnotherLanguagesCopies},
    {146, "everything one line lower", ShiftedALine},
    {147, "OpenGL covering the title's sides", OpenGlCovered},
    {148, "Direct3D 11 leaving the sides open after the title", Direct3DLeftOpen},
    {149, "the copies made again every frame", WorkEveryFrame},
    {150, "gameplay framed otherwise than in session 085", GameplayFraming},
    {201, "the sides stretched 1.8 times, as in the first version", StretchedSides},
    {202, "the buildings reflected", ReflectedBuildings},
    {203, "a straight step in the rubble", StepInTheRubble},
    {204, "a gap inside the extension", GapInTheRubble},
    {205, "one patch again and again", RepeatedPatch},
    {206, "opaque pixels of 16:9 painted over at its edges", OpaqueCentreChanged},
    {207, "petals cut off or popping at the old edges", PetalsCut},
    {208, "the extension kept after the title is left", KeptAfterLeaving},
    {209, "a copy taken again with Exit Game's old labels", StaleAfterExitGame},
    {210, "the whole extension made again every frame", MadeEveryFrame},
    {281, "session 088: tables where no card reads", Session088},
    {282, "more sprites than an element's 16 bits", CountPast16Bits},
    {283, "records past the 16 bits the game reads", NumberCutTo16Bits},
    {284, "areas outside their table", WrongReference},
    {285, "a pointer to tables that moved", OldPointer},
    {286, "a 21:9 layout on a 32:9 picture", OutdatedLayout},
    {287, "another element's place in the sequence", WrongSequence},
    {288, "a fade that stays black", BlackForEver},
    {289, "black drawn over the finished picture", BlackOverTheEnd},
    {290, "another render target presented", AnotherTarget},
    {291, "sides opened with nothing in them", OpenWithoutContent},
    {292, "the original draws left out", OriginalsNotDrawn},
    {293, "draws dropped for want of room", DrawsDropped},
    {294, "Exit Game's label in the table no longer used", LabelInTheOldTable},
    {295, "a layout continued before it was loaded", BeforeItIsLoaded},
    {296, "tables used after they were freed", AfterItIsFreed},
    {297, "a layout put back only in part", HalfPutBack},
    {298, "no way back to the original title", NoWayBack},
    {299, "the title's state in a scene after gameplay", TitleStateInAScene},
    {300, "success told before a card read anything", PreparedIsNotShown},
};
static_assert(std::size(kScenarios) == 60);

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    char path[MAX_PATH];
    program = GetModuleFileNameA(nullptr, path, MAX_PATH) ? path : argv[0];
#else
    program = argv[0];
#endif
    if (argc == 4 && std::string_view(argv[1]) == "--child") return RunChild(argv[2], std::string_view(argv[3]) == "defect");
    return fixture::RunAnnounced<kScenarios>("ultrawide title, counterproofs", argc, argv);
}
