// Report 13S-MQVR5U, the shaders: the control flow the port gives to OpenGL and Direct3D 11 does what the guest's does and
// is accepted by the compilers. Each scenario runs the emitted text; on Windows, Direct3D's own compiler judges it too.
#include "bugreports06_link.h"

#include <spirv/unified1/spirv.hpp11>

#include "shader_recompiler/backend/bindings.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "video_core/host_shaders/gl_fsr_easu_frag.h"
#include "video_core/host_shaders/gl_fsr_rcas_frag.h"
#include "video_core/host_shaders/gl_smaa_0_frag.h"
#include "video_core/host_shaders/gl_smaa_1_frag.h"
#include "video_core/host_shaders/gl_smaa_2_frag.h"

extern "C" {
std::uint64_t runtime_disabled_optimizations = 0;
}

namespace {

using namespace lab06;
template <Shape (*shape)()> void TestShape() {
    const Shape one = shape();
    CHECK(Holds(one));
    // The same cases tell the text of 0.1.0 from this one.
    CHECK(!ReturnsAll(AsIn010(Recompile(one.code).text), one.cases));
}
void TestFalseFromTheStart() {
    const auto code = Counted([](Assembler& a) { a.Op(ADD, SUM, SUM, K(5)); }, 33).Return(SUM).Code();
    CHECK(Holds({"", code, {{{0}, 33}, {{u32(-3)}, 33}, {{0x80000000}, 33}}}));
    CHECK(Run(Recompile(code), Words({0})).iterations == 1);
}
void TestOneIteration() {
    const auto code = Counted([](Assembler& a) { a.Op(ADD, SUM, SUM, K(5)); }, 33).Return(SUM).Code();
    CHECK(Holds({"", code, {{{1}, 38}}}));
    CHECK(Run(Recompile(code), Words({1})).iterations == 2); // one through the body and one that leaves
}
void TestManyIterations() {
    CHECK(Holds({"", SimpleLoop().code, {{{1000}, 499500}, {{10000}, 49995000}}}));
}
void TestReturnInLoop() { TestShape<ReturnInside>(); }
void TestDiscardInLoop() {
    const auto shader = Recompile(DiscardInside().Code());
    CHECK(Run(shader, Words({9, 4})).discarded && Run(shader, Words({9, 0})).discarded);
    const auto kept = Run(shader, Words({4, 9}));
    CHECK(!kept.discarded && !kept.endless && Red(kept) == 6);
    CHECK(CompilesOnDirect3D(shader.text));
}
void TestDeadCode() {
    TestShape<DeadCode>();
    CHECK(Recompile(DeadCode().code).text.find(")*") == std::string::npos); // the unused square is gone, the loop is not
}

template <Target target> void TestEveryShape() {
    std::string all;
    for (const Shape& shape : AllShapes()) {
        const auto shader = Recompile(shape.code, {}, {.target = target});
        CHECK(Gives(shader, shape.cases));
        CHECK(GlslangAccepts(shader.text));
        all += shader.text;
    }
    CHECK(all.starts_with(target == Target::Gles300 ? "#version 300 es" : "#version 330"));
}

// ------------------------------------------------------------- bit helpers ---

u32 LowestBit(u32 value) { return value ? u32(std::countr_zero(value)) : ~0u; }
u32 FromTheTop(u32 value) { return value ? u32(std::countl_zero(value)) : ~0u; }
u32 SignBits(u32 value) { return value == 0 || value == ~0u ? ~0u : FromTheTop(s32(value) < 0 ? ~value : value); }

enum class Bits { Lowest, Highest, Signed };
const Recompiled& BitShader(Bits which) {
    static const auto made = [] {
        std::array<Recompiled, 3> out;
        out[0] = Recompile(Assembler().Op1(19, SUM, S(0)).Return(SUM).Code());
        out[1] = Recompile(Assembler().Op1(21, SUM, S(0)).Return(SUM).Code());
        out[2] = Recompile(Assembler().Put(0x7E000000 | 5u << 17 | 59u << 9 | S(0)).Out(5, 5, 5, 5).Code());
        return out;
    }();
    return made[size_t(which)];
}
bool Agrees(Bits which, std::initializer_list<u32> values) {
    const auto oracle = which == Bits::Lowest ? LowestBit : which == Bits::Highest ? FromTheTop : SignBits;
    return std::ranges::all_of(values, [&](u32 value) {
        const auto outcome = Run(BitShader(which), Words({value}));
        return !outcome.endless && !outcome.unwritten && !outcome.bad_shift && Red(outcome) == oracle(value);
    });
}
bool AgreesAtRandom(Bits which) {
    std::mt19937 random(0x13B06);
    bool good = true;
    for (int i = 0; i < 300; ++i) {
        const u32 value = u32(random()) >> (random() % 32);
        good &= Agrees(which, {value, ~value});
    }
    return good;
}
void TestLowestZero() { CHECK(Agrees(Bits::Lowest, {0})); CHECK(CompilesOnDirect3D(BitShader(Bits::Lowest).text)); }
void TestLowestFirst() { CHECK(Agrees(Bits::Lowest, {1, 3, 0xFFFFFFFF})); }
void TestLowestLast() { CHECK(Agrees(Bits::Lowest, {0x80000000, 0xC0000000})); }
void TestLowestRandom() { CHECK(AgreesAtRandom(Bits::Lowest)); }
void TestHighestZero() { CHECK(Agrees(Bits::Highest, {0})); CHECK(CompilesOnDirect3D(BitShader(Bits::Highest).text)); }
void TestHighestFirst() { CHECK(Agrees(Bits::Highest, {1})); }
void TestHighestLast() { CHECK(Agrees(Bits::Highest, {0x80000000, 0xFFFFFFFF})); }
void TestHighestRandom() { CHECK(AgreesAtRandom(Bits::Highest)); }
void TestSignedPositive() { CHECK(Agrees(Bits::Signed, {1, 2, 77, 0x12345678})); CHECK(CompilesOnDirect3D(BitShader(Bits::Signed).text)); }
void TestSignedNegative() { CHECK(Agrees(Bits::Signed, {u32(-2), u32(-77), 0x87654321})); }
void TestSignedZero() { CHECK(Agrees(Bits::Signed, {0})); }
void TestSignedMinusOne() { CHECK(Agrees(Bits::Signed, {0xFFFFFFFF})); }
void TestSignedLimits() { CHECK(Agrees(Bits::Signed, {0x7FFFFFFF, 0x80000000, 0x80000001})); }
void TestAlternatingMasks() {
    for (const Bits which : {Bits::Lowest, Bits::Highest, Bits::Signed}) CHECK(Agrees(which, {0xAAAAAAAA, 0x55555555, 0xF0F0F0F0, 0x0F0F0F0F, 0xFF00FF00}));
}
void TestPowersOfTwo() {
    for (const Bits which : {Bits::Lowest, Bits::Highest, Bits::Signed}) {
        for (u32 bit = 0; bit < 32; ++bit) CHECK(Agrees(which, {1u << bit}));
    }
}
void TestSeveralBits() {
    for (u32 low = 0; low < 31; ++low) CHECK(Agrees(Bits::Lowest, {3u << low}) && Agrees(Bits::Highest, {3u << low}) && Agrees(Bits::Signed, {3u << low}));
}
/// GCN takes a shift modulo 32, GLSL leaves 32 and more undefined.
void TestShiftLimits() {
    const auto left = Recompile(Assembler().Op(SHL, SUM, S(0), S(1)).Return(SUM).Code());
    const auto right = Recompile(Assembler().Op(SHR, SUM, S(0), S(1)).Return(SUM).Code());
    for (const u32 by : {0u, 1u, 31u, 32u, 33u, 0xFFFFFFFFu}) {
        CHECK(Returns(left.text, {{0x80000001, by}, 0x80000001u << (by & 31)}));
        CHECK(Returns(right.text, {{0x80000001, by}, 0x80000001u >> (by & 31)}));
    }
}
void TestVectorForms() {
    const auto lowest = Recompile(Assembler().Put(0x7E000000 | 5u << 17 | 58u << 9 | S(0)).Out(5, 5, 5, 5).Code());
    const auto highest = Recompile(Assembler().Put(0x7E000000 | 5u << 17 | 57u << 9 | S(0)).Out(5, 5, 5, 5).Code());
    for (const u32 value : {0u, 1u, 0x80000000u, 0x00FF0000u, 0xFFFFFFFFu}) {
        CHECK(Returns(lowest.text, {{value}, LowestBit(value)}));
        CHECK(Returns(highest.text, {{value}, FromTheTop(value)}));
    }
}
/// The definition of the instruction, counted bit by bit, agrees with the oracle the other scenarios use.
void TestOracle() {
    std::mt19937 random(7);
    for (int i = 0; i < 1000; ++i) {
        const u32 value = u32(random()) >> (random() % 32);
        u32 lowest = ~0u, top = ~0u;
        for (u32 bit = 32; bit-- > 0;) if (value >> bit & 1) lowest = bit;
        for (u32 bit = 0; bit < 32; ++bit) if (value >> bit & 1) top = 31 - bit;
        CHECK(LowestBit(value) == lowest && FromTheTop(value) == top);
    }
    CHECK(AgreesAtRandom(Bits::Lowest) && AgreesAtRandom(Bits::Highest) && AgreesAtRandom(Bits::Signed));
}
void TestOtherHelpers() {
    const auto count = Recompile(Assembler().Op1(15, SUM, S(0)).Return(SUM).Code());
    for (const u32 value : {0u, 1u, 0xF0F0F0F0u, 0xFFFFFFFFu}) CHECK(Returns(count.text, {{value}, u32(std::popcount(value))}));
    CHECK(CompilesOnDirect3D(count.text));
}

// ------------------------------------------------------------- compilation ---

glsl::Value Colour(const glsl::Outcome& outcome, const char* target = "frag0") { return outcome.outputs.at(target); }
Assembler& Multiply(Assembler& a, u32 to, u32 x, u32 y) { return a.Put(8u << 25 | to << 17 | y << 9 | x); }
Assembler& Add(Assembler& a, u32 to, u32 x, u32 y) { return a.Put(3u << 25 | to << 17 | y << 9 | x); }
bool Accepted(const std::vector<u32>& code, const UserData& user = Descriptors(), Setup setup = {}) {
    bool good = true;
    for (const Target target : kTargets) {
        setup.target = target;
        good &= GlslangAccepts(Recompile(code, user, setup).text);
    }
    setup.target = Target::Gles300;
    return good && CompilesOnDirect3D(Recompile(code, user, setup).text);
}

void TestSimplePixelShader() {
    const auto code = Assembler().VMov(0, S(0)).VMov(1, S(1)).VMov(2, S(2)).VMov(3, kOne).Out(0, 1, 2, 3).Code();
    CHECK(Accepted(code, {}));
    const auto colour = Colour(Run(Recompile(code), Words({std::bit_cast<u32>(0.25f), std::bit_cast<u32>(0.5f), std::bit_cast<u32>(0.75f)})));
    CHECK(colour.F(0) == 0.25f && colour.F(1) == 0.5f && colour.F(2) == 0.75f && colour.F(3) == 1.0f);
}
std::vector<u32> OneTexture() { return Assembler().VMov(8, kHalf).VMov(9, kHalf).Sample(0, 8).Out(0, 1, 2, 3).Code(); }
void TestTexture() {
    CHECK(Accepted(OneTexture()));
    const auto outcome = Run(Recompile(OneTexture(), Descriptors()), Descriptors());
    const auto texel = Picture("", glsl::Floats({0.5f, 0.5f}));
    CHECK(outcome.samples == 1 && Near(Colour(outcome), {texel.F(0), texel.F(1), texel.F(2)}, 0));
}
void TestSeveralTextures() {
    Assembler a;
    a.VMov(8, kHalf).VMov(9, kHalf).Sample(0, 8).VMov(8, kOne).Sample(4, 8).VMov(9, kOne).Sample(12, 8);
    for (u32 c = 0; c < 3; ++c) Add(Add(a, c, V(c), 4 + c), c, V(c), 12 + c);
    const auto code = a.Out(0, 1, 2, 3).Code();
    CHECK(Accepted(code));
    const auto outcome = Run(Recompile(code, Descriptors()), Descriptors());
    const auto one = Picture("", glsl::Floats({0.5f, 0.5f})), two = Picture("", glsl::Floats({1, 0.5f})), three = Picture("", glsl::Floats({1, 1}));
    CHECK(outcome.samples == 3);
    CHECK(Near(Colour(outcome), {one.F(0) + two.F(0) + three.F(0), one.F(1) + two.F(1) + three.F(1), one.F(2) + two.F(2) + three.F(2)}, 1e-6f));
}
void TestBranching() {
    const auto code = Assembler().Cmp(GT_I, S(0), S(1)).Jump(IF_TRUE, 1).Mov(SUM, S(1)).Jump(ALWAYS, 2).Label(1).Mov(SUM, S(0)).Label(2).Return(SUM).Code();
    CHECK(Accepted(code, {}));
    for (const auto& [a, b] : {std::pair{3u, 9u}, {9u, 3u}, {u32(-4), 2u}}) CHECK(Returns(Recompile(code).text, {{a, b}, u32(std::max(s32(a), s32(b)))}));
}
bool AddsUp(const std::vector<u32>& code, u32 count) {
    auto user = Descriptors();
    user[12] = count;
    const auto outcome = Run(Recompile(code, user), user);
    return !outcome.endless && !outcome.unwritten && outcome.samples == count && Near(Colour(outcome), TextureLoopByHand(count));
}
void TestTextureLoop() {
    CHECK(Accepted(TextureLoop(126, true)));
    CHECK(AddsUp(TextureLoop(126, true), 126));
}
void TestDynamicTextureLoop() {
    const auto code = TextureLoop(12, false); // as many samples as s12 says
    CHECK(Accepted(code));
    CHECK(AddsUp(code, 1) && AddsUp(code, 9) && AddsUp(code, 126));
}
/// Colour of `count` lights: each adds max(0, facing) of a direction that turns with its number.
std::vector<u32> Lights() {
    Assembler a;
    a.Mov(I, K(0)).VMov(0, K(0)).Label(1).Cmp(GE_I, I, S(0)).Jump(IF_TRUE, 2).ToFloat(4, I);
    a.Put(4u << 25 | 4u << 17 | 4u << 9 | S(1)); // v_sub_f32 v4, s1, v4
    a.Put(16u << 25 | 4u << 17 | 4u << 9 | K(0)); // v_max_f32 v4, 0, v4
    Add(a, 0, V(0), 4);
    return a.Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Out(0, 0, 0, 0).Code();
}
void TestLighting() {
    CHECK(Accepted(Lights(), {}));
    for (const u32 count : {0u, 1u, 4u, 9u}) {
        float expected = 0;
        for (u32 i = 0; i < count; ++i) expected += std::max(0.0f, 2.5f - float(i));
        CHECK(Returns(Recompile(Lights()).text, {{count, std::bit_cast<u32>(2.5f)}, std::bit_cast<u32>(expected)}));
    }
}
void TestTransparency() {
    Assembler a;
    a.VMov(8, kHalf).VMov(9, kHalf).Sample(0, 8).VMov(3, kHalf);
    for (u32 c = 0; c < 3; ++c) Multiply(a, c, V(3), c);
    const auto code = a.Out(0, 1, 2, 3).Code();
    CHECK(Accepted(code));
    const auto colour = Colour(Run(Recompile(code, Descriptors()), Descriptors()));
    const auto texel = Picture("", glsl::Floats({0.5f, 0.5f}));
    CHECK(Near(colour, {texel.F(0) / 2, texel.F(1) / 2, texel.F(2) / 2}, 0) && colour.F(3) == 0.5f);
}
void TestDiscard() {
    // Kept where s0 < s1.
    const auto code = Assembler().VMov(4, S(1)).VCmp(1, S(0), 4).Put(2u << 30 | 15u << 23 | kExec << 16 | kVcc << 8 | kExec).Put(0xF8001090).Put(0).Return(S(0)).Code();
    CHECK(Accepted(code, {}));
    CHECK(Run(Recompile(code), Words({5, 2})).discarded && !Run(Recompile(code), Words({2, 5})).discarded);
}
/// Outside a loop the driver chooses the level from the neighbours; the text must leave that to it.
void TestGradient() {
    const auto text = Recompile(OneTexture(), Descriptors()).text;
    CHECK(text.find("texture(") != std::string::npos && text.find("textureLod(") == std::string::npos);
    CHECK(CompilesOnDirect3D(text));
}
void TestSeveralTargets() {
    const auto code = Assembler().VMov(0, S(0)).VMov(1, S(1)).Out(0, 0, 0, 0, 0, false).Out(1, 1, 1, 1, 1).Code();
    CHECK(Accepted(code, {}, {.targets = 2}));
    const auto outcome = Run(Recompile(code, {}, {.targets = 2}), Words({11, 22}));
    CHECK(Colour(outcome).bits[0] == 11 && Colour(outcome, "frag1").bits[0] == 22);
}
Shader::Backend::GLSL::Sources WithoutPixels(Target target) {
    Shader::Backend::GLSL::Stage vertex;
    vertex.target = target;
    vertex.main = "void tsr_guest(){gl_Position=vec4(0.0);}\n";
    return Shader::Backend::GLSL::LinkStages(vertex, nullptr, PrimitiveExpansion::None);
}
void TestDepthOnly() {
    for (const Target target : kTargets) {
        const auto sources = WithoutPixels(target);
        CHECK(sources.geometry.empty());
        CHECK(sources.fragment.empty() || GlslangAccepts(sources.fragment));
    }
}
/// The compiler's own link of the two stages, and the rules every driver applies to them, over what the port gives it.
template <typename Change> std::vector<std::string> LinkedWith(Target target, Change change) {
    auto stages = Stages(ReadsParameters({0, 1, 2}), 3, target);
    change(stages);
    return LinkProblems(stages.vertex, stages.fragment);
}
void TestLinkedStages() {
    for (const Target target : kTargets) {
        // As many parameters as the pixels read, more, fewer, and none.
        for (const auto& [reads, written] : {std::pair{std::vector<u32>{0, 1, 2}, 3u}, {{1}, 4}, {{0, 3}, 2}, {{}, 1}}) {
            const auto stages = Stages(ReadsParameters(reads), written, target);
            CHECK(LinkProblems(stages.vertex, stages.fragment).empty());
            CHECK(GlslangAccepts(stages.vertex, ".vert") && GlslangAccepts(stages.fragment) && GlslangLinks(stages.vertex, stages.fragment));
            CHECK(InterfaceOf(stages.vertex).out.size() == written);
        }
        const auto good = [](LinkedPair&) {};
        CHECK(LinkedWith(target, good).empty());
        CHECK(!LinkedWith(target, [](LinkedPair& pair) { pair.vertex = Replaced(pair.vertex, "out vec4 tsr_p1", "out vec3 tsr_p1"); }).empty()); // components
        CHECK(!LinkedWith(target, [](LinkedPair& pair) { pair.vertex = Replaced(pair.vertex, "out vec4 tsr_p2", "out uvec4 tsr_p2"); }).empty()); // type
        CHECK(!LinkedWith(target, [](LinkedPair& pair) { pair.vertex = Replaced(pair.vertex, "out vec4 tsr_p0", "out vec4 other"); }).empty()); // name
        CHECK(!LinkedWith(target, [](LinkedPair& pair) { pair.vertex = Replaced(pair.vertex, "out vec4 tsr_p0", "flat out vec4 tsr_p0"); }).empty()); // interpolation
        CHECK(!LinkedWith(target, [](LinkedPair& pair) { pair.vertex = Replaced(pair.vertex, "out vec4 tsr_p0", "layout(location=5) out vec4 tsr_p0"); }).empty()); // location
    }
    // A loop keeps its results whatever the vertex stage writes.
    for (const Target target : kTargets) CHECK(ReturnsAll(Stages(SimpleLoop().code, 3, target).fragment, SimpleLoop().cases));
}
void TestLinkKeepsTheLoop() {
    // What the vertex stage writes changes declarations only, never the loop.
    const auto body = [](const std::string& text) { return text.substr(std::min(text.find("void tsr_guest"), text.find("void main"))); };
    for (const Target target : kTargets) CHECK(body(Stages(SimpleLoop().code, 0, target).fragment) == body(Stages(SimpleLoop().code, 8, target).fragment));
}
void TestTwoPermutations(AmdGpu::NumberFormat number) {
    for (const Target target : kTargets) {
        const auto shader = Recompile(SimpleLoop().code, {}, {.target = target, .number = number});
        CHECK(GlslangAccepts(shader.text));
        const auto outcome = Run(shader, Words({5}));
        CHECK(!outcome.endless && !outcome.unwritten);
        CHECK(outcome.iterations == 6 && Red(outcome) == 10);
    }
    CHECK(CompilesOnDirect3D(Recompile(SimpleLoop().code, {}, {.number = number}).text));
}
void TestOriginalPermutation() { TestTwoPermutations(AmdGpu::NumberFormat::Float); }
void TestSpecializedPermutation() {
    TestTwoPermutations(AmdGpu::NumberFormat::Uint);
    CHECK(Recompile(SimpleLoop().code).text != Recompile(SimpleLoop().code, {}, {.number = AmdGpu::NumberFormat::Uint}).text);
}
void TestFailsAtOnce() {
    const std::string broken = Replaced(Recompile(SimpleLoop().code).text, "phi3=", "missing=");
    CHECK(!GlslangAccepts(broken));
    if (kDirect3D) CHECK(!CompileHlsl("float4 main() : SV_Target { return missing; }").compiled);
}
/// ANGLE tries a refused shader three times, with other flags each time: none of them accepts the text of 0.1.0.
template <Flags flags> void TestFlags() {
    const auto shader = Recompile(TextureLoop(126, true), Descriptors());
    CHECK(Run(AsIn010(shader.text), Descriptors()).endless && !Run(shader, Descriptors()).endless);
    if (!kDirect3D) return NoDirect3D();
    const auto before = Direct3DCompiles(AsIn010(shader.text), flags), now = Direct3DCompiles(shader.text, flags);
    CHECK(!before.compiled && before.message.find("X4029") != std::string::npos);
    CHECK(now.compiled && now.message.empty());
}
template <Target target> void TestOffline() {
    for (const auto& code : {TextureLoop(126, true), TextureLoop(12, false), Lights(), OneTexture(), DiscardInside().Code()}) {
        CHECK(GlslangAccepts(Recompile(code, Descriptors(), {.target = target}).text));
    }
    for (const Build& build : {kBuilds[0], kBuilds[2]}) {
        if (!ImageHere(build)) continue;
        for (const auto& shader : LoopShaders(build.key)) CHECK(GlslangAccepts(Recompile(shader.code, Descriptors(), {.target = target}).text));
    }
}
void TestHlslOffline() {
    if (!kDirect3D) NoDirect3D();
    for (const Shape& shape : AllShapes()) CHECK(CompilesOnDirect3D(Recompile(shape.code).text));
}

// ------------------------------------------------------------- every build ---

/// Every loop of the game's own pixel shaders ends, reads nothing unwritten and is accepted.
template <size_t index> void TestBuild() {
    const Build& build = kBuilds[index];
    if (!ImageHere(build)) return;
    u32 refused_before = 0;
    for (const auto& shader : LoopShaders(build.key)) {
        auto constants = FilterConstants(9);
        constants[0] = constants[0x201]; // where one of them keeps its number of samples
        const auto es = Recompile(shader.code, Descriptors(), {}, shader.hash), desktop = Recompile(shader.code, Descriptors(), {.target = Target::Desktop330}, shader.hash);
        const auto outcome = Run(es, Descriptors(), constants), other = Run(desktop, Descriptors(), constants);
        CHECK(!outcome.endless && !outcome.unwritten && !outcome.bad_shift);
        CHECK(outcome.iterations > 1 && outcome.samples > 0);
        CHECK(outcome.outputs.at("frag0").bits == other.outputs.at("frag0").bits);
        CHECK(Run(AsIn010(es.text), Descriptors(), constants).endless);
        CHECK(CompilesOnDirect3D(es.text));
        if (kDirect3D) refused_before += Direct3DCompiles(AsIn010(es.text)).message.find("X4029") != std::string::npos;
    }
    if (!kDirect3D) return NoDirect3D();
    std::printf("note: %s: %zu pixel shaders with a loop; %u were refused with X4029 as 0.1.0 wrote them\n", build.label, LoopShaders(build.key).size(), refused_before);
    CHECK(refused_before > 0);
}
void TestCanonicalVariant() {
    std::map<u32, std::vector<u32>> known;
    size_t shared = 0;
    for (const Build& build : kBuilds) {
        if (!ImageHere(build)) return;
        for (const auto& shader : LoopShaders(build.key)) {
            const auto [at, added] = known.try_emplace(shader.hash, shader.code);
            CHECK(at->second == shader.code); // a hash means the same code in every build
            shared += !added;
        }
    }
    std::printf("note: %zu different shaders with loops in the nine builds, found again %zu times\n", known.size(), shared);
    CHECK(shared > 0);
}
void TestOtherPackaging() {
    if (!ImageHere(kBuilds[0])) return;
    // The same code at other addresses, as another package of the same build leaves it.
    std::string moved = std::string(4096, '\x5A') + ReadImage(kBuilds[0].key);
    auto shaders = ShadersIn(moved);
    std::erase_if(shaders, [](const GameShader& shader) { return !shader.jumps_back; });
    const auto& usual = LoopShaders(kBuilds[0].key);
    REQUIRE(shaders.size() == usual.size());
    for (size_t i = 0; i < shaders.size(); ++i) CHECK(Recompile(shaders[i].code, Descriptors()).text == Recompile(usual[i].code, Descriptors()).text);
}

/// One number for all the text a target gets: Windows and Linux must write the same.
u64 TextOf(Target target) {
    u64 hash = 0xCBF29CE484222325;
    for (const Shape& shape : AllShapes()) {
        for (const char letter : Recompile(shape.code, {}, {.target = target}).text) hash = (hash ^ u8(letter)) * 0x100000001B3;
    }
    return hash;
}
constexpr u64 kTextGles = 0x23cb9e5817e1f139, kTextDesktop = 0x97ab4f8da7f4f471;
void TestTextOnWindows() {
    const u64 hash = TextOf(Target::Gles300);
    std::printf("note: text for Direct3D 11 %#llx\n", static_cast<unsigned long long>(hash));
    CHECK(hash == kTextGles);
}
void TestTextOnLinux() {
    const u64 hash = TextOf(Target::Desktop330);
    std::printf("note: text for OpenGL %#llx\n", static_cast<unsigned long long>(hash));
    CHECK(hash == kTextDesktop);
}
void TestSteamDeck() {
    // The Deck runs the Linux program with OpenGL 4.6 of Mesa, which takes the desktop text.
    for (const auto& shape : {ConstantBound(), Nested(), NoProvableEnd()}) {
        const auto shader = Recompile(shape.code, {}, {.target = Target::Desktop330});
        CHECK(shader.text.starts_with("#version 330") && GlslangAccepts(shader.text) && Gives(shader, shape.cases));
    }
}
/// In SPIR-V a loop's phis are in the block that OpLoopMerge ends, so Vulkan never had this defect.
bool PhisInsideLoops(const std::vector<u32>& code) {
    Shader::Profile profile{};
    profile.max_viewport_width = profile.max_viewport_height = 16384;
    profile.subgroup_size = 64;
    auto runtime = FragmentRuntime(code, {});
    Shader::Pools pools;
    const auto user = Descriptors();
    Shader::Info info{Shader::HwStage::Fragment, Shader::SwStage::Fragment, Shader::ShaderParams{.user_data = user, .code = code, .hash = 1}};
    const auto program = Shader::TranslateProgram(code, pools, info, runtime, profile);
    Shader::Backend::Bindings binding{};
    const auto words = Shader::Backend::SPIRV::EmitSPIRV(profile, runtime, program, binding);
    bool phi = false, ended = true, good = true;
    u32 loops = 0;
    for (size_t at = 5; at < words.size() && words[at] >> 16; at += words[at] >> 16) {
        const auto op = spv::Op(words[at] & 0xFFFF);
        if (op == spv::Op::OpLabel) {
            good &= ended; // the block before it was closed
            phi = ended = false;
        }
        phi |= op == spv::Op::OpPhi;
        if (op == spv::Op::OpLoopMerge) {
            good &= phi;
            ++loops;
        }
        const bool leaves = op == spv::Op::OpBranch || op == spv::Op::OpBranchConditional || op == spv::Op::OpReturn || op == spv::Op::OpUnreachable || op == spv::Op::OpKill;
        good &= !(leaves && ended && loops); // a branch outside any block
        ended |= leaves;
    }
    return good && loops > 0;
}
void TestVulkanPreserved() {
    for (const auto& shape : AllShapes()) CHECK(PhisInsideLoops(shape.code));
    if (!ImageHere(kBuilds[0])) return;
    for (const auto& shader : LoopShaders(kBuilds[0].key)) CHECK(PhisInsideLoops(shader.code));
}
template <Target target> void TestReported() {
    const auto* reported = Reported();
    if (!reported) return;
    const auto shader = Recompile(reported->code, Descriptors(), {.target = target}, reported->hash);
    CHECK(MatchesReported(shader.text));
    CHECK(!MatchesReported(AsIn010(shader.text)));
    CHECK(GlslangAccepts(shader.text));
}
void TestReportedOnDirect3D() {
    const auto* reported = Reported();
    if (!reported) return;
    const auto shader = Recompile(reported->code, Descriptors(), {}, reported->hash);
    CHECK(MatchesReported(shader.text) && Run(AsIn010(shader.text), Descriptors(), FilterConstants(1)).endless);
    if (!kDirect3D) return NoDirect3D();
    double milliseconds = 0;
    for (const Flags flags : {Flags::Default, Flags::SkipValidation, Flags::SkipOptimization}) {
        const auto before = Direct3DCompiles(AsIn010(shader.text), flags);
        CHECK(!before.compiled && before.message.find("X4029") != std::string::npos);
        milliseconds += before.milliseconds;
        CHECK(Direct3DCompiles(shader.text, flags).compiled);
    }
    std::printf("note: a refused draw of the reported shader cost %.0f ms of compilation here, each time\n", milliseconds);
}
/// The reported pass at the pixels of a picture: the same as by hand, whatever its size and shape.
void MatchesAt(std::initializer_list<std::pair<int, int>> sizes) {
    const auto* reported = Reported();
    if (!reported) return;
    const auto shader = Recompile(reported->code, Descriptors());
    const auto constants = FilterConstants(1);
    for (const auto& [width, height] : sizes) {
        for (const auto& [px, py] : {std::pair{width / 2, height / 2}, {width / 9, height - height / 7}, {width - width / 11, height / 5}}) {
            const float x = (float(px) + 0.5f) / float(width), y = (float(py) + 0.5f) / float(height);
            const auto outcome = Run(shader, Descriptors(), constants, x, y);
            CHECK(!outcome.endless && Near(Colour(outcome), ReportedByHand(constants, x, y), 1e-5f));
        }
    }
}
void TestResolutions() { MatchesAt({{1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}, {7680, 4320}}); }
void TestUltrawide() { MatchesAt({{2560, 1080}, {3440, 1440}, {5120, 1440}}); }
void TestAspectRatios() { MatchesAt({{1440, 1080}, {1920, 1200}, {1280, 800}}); }

void TestPictureShader(std::initializer_list<const char*> bodies) {
    for (const char* body : bodies) {
        const std::string text = std::string("#version 300 es\nprecision highp float;\nprecision highp int;\n") + body;
        CHECK(GlslangAccepts(text));
        CHECK(CompilesOnDirect3D(text));
    }
    if (!kDirect3D) NoDirect3D();
}
void TestSmaaShaders() { TestPictureShader({GL_SMAA_0_FRAG, GL_SMAA_1_FRAG, GL_SMAA_2_FRAG}); }
void TestFsrShaders() { TestPictureShader({GL_FSR_EASU_FRAG, GL_FSR_RCAS_FRAG}); }

// ------------------------------------------------------------- found while testing ---

/// Two loops that share their end: the second break was written before its condition, on every renderer.
void TestBreakAfterLoop() {
    for (const Shape& shape : {Continue(), NoProvableEnd()}) {
        const auto text = Recompile(shape.code).text;
        for (const Case& one : shape.cases) CHECK(!Run(text, Words(one.user)).unwritten);
        CHECK(PhisInsideLoops(shape.code));
    }
}
/// A value that is one register or another by a branch: the simplifier took the registers' names for values.
void TestChosenRegister() {
    const auto code = Assembler().Mov(SUM, S(1)).Cmp(EQ_I, S(0), K(0)).Jump(IF_TRUE, 1).Mov(SUM, S(2)).Label(1).Return(SUM).Code();
    CHECK(Holds({"", code, {{{0, 7, 9}, 7}, {{1, 7, 9}, 9}}}));
}

constexpr fixture::Scenario kScenarios[] = {
    {16, "a simple loop", TestShape<SimpleLoop>},
    {17, "a loop whose condition is false from the start", TestFalseFromTheStart},
    {18, "a loop with one iteration", TestOneIteration},
    {19, "a loop with many iterations", TestManyIterations},
    {20, "a loop that tests at its end", TestShape<DoWhile>},
    {21, "a conditional break", TestShape<ConditionalBreak>},
    {22, "an unconditional break", TestShape<UnconditionalBreak>},
    {23, "a continue", TestShape<Continue>},
    {24, "a continue before the counter's update", TestShape<ContinueBeforeUpdate>},
    {25, "nested loops", TestShape<Nested>},
    {26, "a loop with two exits", TestShape<TwoExits>},
    {27, "a return inside a loop", TestReturnInLoop},
    {28, "a discard inside a loop", TestDiscardInLoop},
    {29, "a value carried from one iteration to the next", TestShape<LoopCarried>},
    {30, "two values that need each other", TestShape<Fibonacci>},
    {31, "two values that trade places", TestShape<Swap>},
    {32, "an update at the end of the loop", TestShape<UpdateInLatch>},
    {33, "a signed comparison", TestShape<SignedCompare>},
    {34, "an unsigned comparison", TestShape<UnsignedCompare>},
    {35, "a decreasing counter", TestShape<Decreasing>},
    {36, "an increasing counter with a step", TestShape<Increasing>},
    {37, "a counter past the last value of its type", TestShape<AtTheLimit>},
    {38, "the execution mask", TestShape<Masked>},
    {39, "a condition each pixel decides", TestShape<Divergent>},
    {40, "a constant bound, as in the report", TestShape<ConstantBound>},
    {41, "code whose result nobody reads", TestDeadCode},
    {42, "a loop no compiler can prove to end", TestShape<NoProvableEnd>},
    {43, "a break inside a branch", TestShape<BreakInBranch>},
    {44, "every loop as desktop OpenGL 3.30", TestEveryShape<Target::Desktop330>},
    {45, "every loop as OpenGL ES 3.00", TestEveryShape<Target::Gles300>},
    {46, "lowest bit of zero", TestLowestZero},
    {47, "lowest bit is the first", TestLowestFirst},
    {48, "lowest bit is the last", TestLowestLast},
    {49, "lowest bit of random values", TestLowestRandom},
    {50, "highest bit of zero", TestHighestZero},
    {51, "highest bit is the first", TestHighestFirst},
    {52, "highest bit is the last", TestHighestLast},
    {53, "highest bit of random values", TestHighestRandom},
    {54, "signed highest bit of positive values", TestSignedPositive},
    {55, "signed highest bit of negative values", TestSignedNegative},
    {56, "signed highest bit of zero", TestSignedZero},
    {57, "signed highest bit of minus one", TestSignedMinusOne},
    {58, "signed highest bit of the limits", TestSignedLimits},
    {59, "alternating masks", TestAlternatingMasks},
    {60, "powers of two", TestPowersOfTwo},
    {61, "values with several bits", TestSeveralBits},
    {62, "shifts by the limits", TestShiftLimits},
    {63, "the vector instructions", TestVectorForms},
    {64, "agreement with an oracle written another way", TestOracle},
    {65, "other helpers unchanged", TestOtherHelpers},
    {66, "a simple pixel shader", TestSimplePixelShader},
    {67, "a texture", TestTexture},
    {68, "several samples", TestSeveralTextures},
    {69, "branches", TestBranching},
    {70, "a loop of samples with a constant bound", TestTextureLoop},
    {71, "a loop of samples with a dynamic bound", TestDynamicTextureLoop},
    {72, "lights in a loop", TestLighting},
    {73, "transparency", TestTransparency},
    {74, "discard", TestDiscard},
    {75, "a level chosen from gradients", TestGradient},
    {76, "two render targets", TestSeveralTargets},
    {77, "depth only", TestDepthOnly},
    {78, "both stages together", TestLinkedStages},
    {79, "linking keeps the loop", TestLinkKeepsTheLoop},
    {80, "the original permutation", TestOriginalPermutation},
    {81, "a specialized permutation", TestSpecializedPermutation},
    {82, "a shader refused at once", TestFailsAtOnce},
    {85, "X4029 with the default flags, and not any more", TestFlags<Flags::Default>},
    {86, "X4029 without validation, and not any more", TestFlags<Flags::SkipValidation>},
    {87, "X4029 without optimization, and not any more", TestFlags<Flags::SkipOptimization>},
    {88, "desktop GLSL offline", TestOffline<Target::Desktop330>},
    {89, "GLSL ES offline", TestOffline<Target::Gles300>},
    {90, "ps_5_0 offline", TestHlslOffline},
    {136, "USA 1.00", TestBuild<0>},
    {137, "USA 1.01", TestBuild<1>},
    {138, "USA 1.02", TestBuild<2>},
    {139, "Europe 1.00", TestBuild<3>},
    {140, "Europe 1.01", TestBuild<4>},
    {141, "Japan 1.00", TestBuild<5>},
    {142, "Japan 1.03", TestBuild<6>},
    {143, "Japan 1.04", TestBuild<7>},
    {144, "Asia VERSION 01.01", TestBuild<8>},
    {145, "one shader, one code in every build", TestCanonicalVariant},
    {146, "the same build in another package", TestOtherPackaging},
    {147, "the same text for Direct3D 11 on both platforms", TestTextOnWindows},
    {148, "the same text for OpenGL on both platforms", TestTextOnLinux},
    {149, "Steam Deck, simulated", TestSteamDeck},
    {150, "Vulkan's loops", TestVulkanPreserved},
    {151, "the reported shader on desktop OpenGL", TestReported<Target::Desktop330>},
    {152, "the reported shader on OpenGL ES 3.0", TestReported<Target::Gles300>},
    {153, "the reported shader on Direct3D 11", TestReportedOnDirect3D},
    {154, "the reported pass at every resolution", TestResolutions},
    {155, "the reported pass in ultrawide", TestUltrawide},
    {156, "the reported pass in other aspect ratios", TestAspectRatios},
    {157, "the SMAA shaders", TestSmaaShaders},
    {158, "the FSR 1 and sharpening shaders", TestFsrShaders},
    {201, "a break right after a loop has its condition", TestBreakAfterLoop},
    {202, "a value taken from one register or another", TestChosenRegister},
};

} // namespace

int main(int argc, char** argv) { return fixture::RunAnnounced<kScenarios>("shaders of report 13S-MQVR5U", argc, argv); }
