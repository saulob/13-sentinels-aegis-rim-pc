// Report 13S-MQVR5U, the counterproofs: each check first passes over the port's own work, then must fail over the same work
// with one defect put into it. Loops are bounded by the interpreter and draws by their number.
#include "bugreports06_angle.h"

#include "incident_report.h"
#include "report_log.h"

namespace {

using OpenGL::DrawWatch;

/// The cases hold for the emitted text and do not for the spoilt one.
template <typename Spoil> void Detects(const Shape& shape, Spoil spoil) {
    const auto shader = Recompile(shape.code);
    CHECK(ReturnsAll(shader.text, shape.cases));
    const std::string spoilt = spoil(shader.text);
    CHECK(spoilt != shader.text);
    CHECK(!ReturnsAll(spoilt, shape.cases));
}
std::string BeforeLast(const std::string& text, const std::string& part, const std::string& from, const std::string& to) {
    const size_t end = text.find(part), at = text.rfind(from, end);
    REQUIRE(end != std::string::npos && at != std::string::npos);
    return std::string(text).replace(at, from.size(), to);
}
std::string All(std::string text, const std::string& from, const std::string& to) {
    for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    return text;
}

void TestNoUpdate() { Detects(SimpleLoop(), [](const std::string& text) { return Replaced(text, "+0x1u", "+0x0u"); }); }
void TestInvertedExit() { Detects(SimpleLoop(), [](const std::string& text) { return BeforeLast(text, ")break;", "if(", "if(!"); }); }
void TestNoBreak() {
    Detects(SimpleLoop(), [](const std::string& text) { return Replaced(text, ")break;", ");"); });
}
void TestWrongContinue() {
    const Shape right = ContinueBeforeUpdate();
    CHECK(ReturnsAll(Recompile(right.code).text, right.cases));
    const auto wrong = Counted([](Assembler& a) { a.Op(AND, T, I, K(1)).Cmp(EQ_I, T, K(1)).Jump(IF_TRUE, 1).Op(ADD, SUM, SUM, I); }).Return(SUM).Code();
    CHECK(!ReturnsAll(Recompile(wrong).text, right.cases)); // back to the head without the update
}
void TestWrongPhi() {
    Detects(Fibonacci(), [](const std::string& text) {
        // The last value given to a phi in the loop goes to the one before it too.
        const size_t end = text.find("}while("), last = text.rfind("phi", end), before = text.rfind("phi", last - 1);
        const std::string value = text.substr(text.find('=', last), text.find('\n', last) - text.find('=', last));
        const size_t from = text.find('=', before);
        return std::string(text).replace(from, text.find('\n', before) - from, value);
    });
}
void TestInfinite() {
    Detects(SimpleLoop(), AsIn010);
    CHECK(Run(AsIn010(Recompile(SimpleLoop().code).text), Words({3})).endless);
}
void TestSignLost() { Detects(SignedCompare(), [](const std::string& text) { return All(text, "int(", "uint("); }); }
void DetectsBits(const std::vector<u32>& code, const std::vector<Case>& cases, const std::string& from, const std::string& to) {
    Detects({"", code, cases}, [&](const std::string& text) { return Replaced(text, from, to); });
}
void TestWrongLowest() { DetectsBits(Assembler().Op1(19, SUM, S(0)).Return(SUM).Code(), {{{0}, ~0u}, {{8}, 3}, {{0x80000000}, 31}}, "uint n=0u", "uint n=1u"); }
void TestWrongHighest() { DetectsBits(Assembler().Op1(21, SUM, S(0)).Return(SUM).Code(), {{{0}, ~0u}, {{8}, 28}, {{0x80000000}, 0}}, "uint n=31u", "uint n=30u"); }
void TestWrongSigned() {
    DetectsBits(Assembler().Put(0x7E000000 | 5u << 17 | 59u << 9 | S(0)).Out(5, 5, 5, 5).Code(), {{{8}, 28}, {{u32(-9)}, 28}}, "?~v:v", "?v:v");
}
void TestForcedX4029() {
    const auto text = Recompile(ConstantBound().code).text;
    CHECK(!NeverEnds(text, {}) && NeverEnds(AsIn010(text), {}));
    if (!kDirect3D) return NoDirect3D();
    CHECK(Direct3DCompiles(text).compiled && Direct3DCompiles(AsIn010(text)).message.find("X4029") != std::string::npos);
}
void TestLaterFailure() {
    const auto refusals = [](bool old) {
        AngleGame game;
        angle.as_in_010 = old;
        const Scene scene = WithLoop();
        const size_t drawn = game.Draw({&scene}, 4);
        CHECK(OpenGL::render_stats.failed_programs == game.before.failed); // it links either way
        CHECK((drawn == 4) == !old);
        return OpenGL::render_stats.refused - game.before.refused;
    };
    CHECK(refusals(false) == 0);
    CHECK(refusals(true) > 0);
}

/// What a frame's draws may cost: a program is compiled once for its targets, whatever the number of draws.
bool CompilesOnce(bool old) {
    AngleGame game;
    angle.as_in_010 = old;
    const Scene scene = WithLoop();
    game.Draw({&scene}, 30);
    return angle.compilations == 1;
}
void TestCompilesEveryDraw() { CHECK(CompilesOnce(false)); CHECK(!CompilesOnce(true)); }

// Watches with one defect each, over the same draws as the port's.
struct TrustingWatch : DrawWatch { // takes a refusal for a success
    Outcome After(bool) { return DrawWatch::After(false); }
};
struct CoarseWatch : DrawWatch { // one state for all the variants of a program
    bool Before(u32 program, u64) { return DrawWatch::Before(program, 0); }
};
struct NervousWatch : DrawWatch { // asks the driver at every draw
    bool Before(u32 program, u64 targets) {
        DrawWatch::Before(program, targets);
        return true;
    }
};
struct GrowingWatch : DrawWatch { // a new variant for each draw
    u64 draws = 0;
    bool Before(u32 program, u64 targets) { return DrawWatch::Before(program, targets + ++draws); }
};

template <typename Watch> bool CountsRefusals() {
    Watch watch;
    Through(watch, 20, true);
    return watch.Current().refusals == 20;
}
template <typename Watch> bool TellsVariantsApart() {
    Watch watch;
    Through(watch, 10, true, 1, 1);
    Through(watch, 10, false, 1, 2);
    return watch.Before(1, 1) && watch.Current().refusals == 10;
}
template <typename Watch> bool ChecksOnce() {
    Watch watch;
    return Through(watch, 1000, false).checks == 1;
}
template <typename Watch> bool StaysSmall() {
    Watch watch;
    Through(watch, 2000, false);
    return watch.Variants() == 1;
}
void TestIgnoredResult() { CHECK(CountsRefusals<DrawWatch>()); CHECK(!CountsRefusals<TrustingWatch>()); }
void TestContaminated() { CHECK(TellsVariantsApart<DrawWatch>()); CHECK(!TellsVariantsApart<CoarseWatch>()); }
void TestInvalidated() { CHECK(ChecksOnce<DrawWatch>()); CHECK(!ChecksOnce<NervousWatch>()); }
void TestGrowing() { CHECK(StaysSmall<DrawWatch>()); CHECK(!StaysSmall<GrowingWatch>()); }
/// Every draw that is not in the picture is in the totals.
bool Accounted(u64 draws, u64 drawn, u64 refused) { return drawn + refused == draws; }
void TestSilentDrop() {
    AngleGame game;
    angle.as_in_010 = true;
    const Scene good(1), bad = WithLoop(2);
    const auto totals = [&](u32 lost) {
        const Totals before;
        const size_t drawn = game.Draw({&good, &bad}, 40) - lost;
        return Accounted(80, drawn, OpenGL::render_stats.refused - before.refused);
    };
    CHECK(totals(0));
    CHECK(!totals(1));
}
/// Constants and position in, colour out: what a shader that was replaced or cut short cannot keep.
bool FiltersRight(const std::string& text) {
    const auto outcome = Run(text, Descriptors());
    return !outcome.endless && outcome.samples == 126 && Near(outcome.outputs.at("frag0"), TextureLoopByHand(126));
}
std::string Filter() { return Recompile(TextureLoop(126, true), Descriptors()).text; }
void TestConstantOutput() {
    CHECK(FiltersRight(Filter()));
    const std::string text = Filter();
    const size_t main = text.find("void tsr_guest(){");
    CHECK(!FiltersRight(text.substr(0, main) + "void tsr_guest(){\nfrag0=vec4(0);\nreturn;\n}\nvoid main(){tsr_guest();}\n"));
}
void TestDisabledEffect() {
    CHECK(FiltersRight(Filter()));
    CHECK(!FiltersRight(Replaced(Filter(), "0x7eu", "0x1u")));
}
void TestExtraWait() {
    const auto asked = [](bool wait) {
        AngleGame game;
        const Scene scene = WithLoop();
        game.Draw({&scene}, 2);
        static u32 waits;
        waits = 0;
        gl::Finish = [] { ++waits; };
        static const auto usual = gl::DrawArraysInstanced;
        if (wait) {
            gl::DrawArraysInstanced = [](GLenum mode, GLint first, GLsizei count, GLsizei instances) {
                usual(mode, first, count, instances);
                gl::Finish();
            };
        }
        game.Draw({&scene}, 50);
        return waits;
    };
    CHECK(asked(false) == 0);
    CHECK(asked(true) == 50);
}
bool NamesTheCard(const std::string& log) { return tsr::ReadLogDiagnostics(log).gpu == "NVIDIA GeForce RTX 4070 Ti SUPER"; }
bool NamesTheDriver(const std::string& log) { return tsr::ReadLogDiagnostics(log).driver == "32.0.16.2124 (ANGLE 2.1.25748)"; }
void TestNoCard() { CHECK(NamesTheCard(kReportedStart)); CHECK(!NamesTheCard(Replaced(kReportedStart, "Direct3D 11: vendor ", "Direct3D 11: "))); }
void TestNoDriverName() { CHECK(NamesTheDriver(kReportedStart)); CHECK(!NamesTheDriver(Replaced(kReportedStart, "D3D11-32.0.16.2124", "D3D11"))); }
void TestCutLog() {
    std::string log = kReportedStart;
    while (log.size() < 1024 * 1024) log += "Audio: buffer\n";
    const fixture::TempFolder folder;
    const fs::path file = folder.path() / "game.log";
    WriteText(file, log);
    const auto sent = tsr::LogForReport(file, tsr::OutlineLog(file), {});
    REQUIRE(sent.has_value());
    CHECK(sent->text.size() <= tsr::kMostLogBytes && NamesTheCard(sent->text));
    CHECK(!NamesTheCard(tsr::LastBytes(log, tsr::kMostLogBytes))); // the end alone
}
/// A gain counts only with the same picture.
struct Change {
    u64 compilations;
    std::string text;
};
bool Approved(const Change& before, const Change& after) { return after.compilations < before.compilations && FiltersRight(after.text); }
void TestWrongButFast() {
    const Change before{378, AsIn010(Filter())};
    CHECK(Approved(before, {1, Filter()}));
    CHECK(!Approved(before, {1, Replaced(Filter(), "0x7eu", "0x2u")}));
    CHECK(!Approved(before, {378, Filter()}));
}

constexpr fixture::Scenario kScenarios[] = {
    {176, "no update of the counter", TestNoUpdate},
    {177, "an inverted exit", TestInvertedExit},
    {178, "no break", TestNoBreak},
    {179, "a continue to the wrong place", TestWrongContinue},
    {180, "a wrong value for a phi", TestWrongPhi},
    {181, "an infinite loop, as in 0.1.0", TestInfinite},
    {182, "a signed comparison made unsigned", TestSignLost},
    {183, "a wrong lowest bit", TestWrongLowest},
    {184, "a wrong highest bit", TestWrongHighest},
    {185, "a wrong signed highest bit", TestWrongSigned},
    {186, "X4029 forced", TestForcedX4029},
    {187, "a link that succeeds and a later failure", TestLaterFailure},
    {188, "a compilation in every draw", TestCompilesEveryDraw},
    {189, "an ignored result", TestIgnoredResult},
    {190, "one state for all the variants of a program", TestContaminated},
    {191, "a watch that forgets", TestInvalidated},
    {192, "a watch that grows", TestGrowing},
    {193, "a draw dropped in silence", TestSilentDrop},
    {194, "a shader replaced by a constant", TestConstantOutput},
    {195, "an effect cut short", TestDisabledEffect},
    {196, "a wait in every draw", TestExtraWait},
    {197, "no graphics card", TestNoCard},
    {198, "no driver", TestNoDriverName},
    {199, "a log cut at its start", TestCutLog},
    {200, "faster with a wrong picture", TestWrongButFast},
};

} // namespace

int main(int argc, char** argv) { return fixture::RunAnnounced<kScenarios>("counterproofs of report 13S-MQVR5U", argc, argv); }
