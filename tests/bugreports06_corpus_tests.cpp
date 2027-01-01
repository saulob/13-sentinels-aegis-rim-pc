// Report 13S-MQVR5U, the nine builds: the corrections of the recompiler are shared with Vulkan, so every vertex, pixel and
// compute shader of every build is translated with and without them and compared, and its GLSL is given to the compilers.
#include "bugreports06_corpus.h"

#include <set>

extern "C" {
std::uint64_t runtime_disabled_optimizations = 0;
}

namespace {

using namespace lab06;

const Results* Here() {
    const auto& results = Processed();
    if (!results.Here()) {
        fixture::Skip("a real boot image of the nine builds is not here (cache\\test-images or TSR_TEST_IMAGES)");
        return nullptr;
    }
    return &results;
}

// ------------------------------------------------------------- each build ---

struct Expected {
    size_t vertex, pixel, compute, loops; ///< `loops` of the pixel shaders
};
constexpr std::array<Expected, kBuilds.size()> kExpected{
    {{555, 625, 3, 6}, {555, 625, 3, 6}, {383, 457, 3, 8}, {555, 625, 3, 6}, {555, 625, 3, 6}, {555, 624, 3, 6}, {555, 625, 3, 6}, {383, 457, 3, 8}, {555, 624, 3, 6}}};

template <size_t index> void TestBuild() {
    const auto* results = Here();
    if (!results) return;
    std::map<u32, size_t> kinds;
    size_t loops = 0, translated = 0, same = 0, corrected = 0, wrong = 0;
    std::set<size_t> different;
    for (const auto& [hash, shader] : results->corpus.builds[index]) {
        const auto& what = results->corpus.shaders[shader];
        const auto& judged = results->shaders[shader];
        ++kinds[what.kind];
        loops += what.kind == Pixel && what.loops;
        different.insert(shader);
        if (!judged.done) continue;
        ++translated;
        same += judged.compared.now == judged.compared.before;
        corrected += judged.compared.now != judged.compared.before && judged.compared.Preserved();
        if (judged.compared.Preserved()) continue;
        ++wrong;
        std::printf("  shader %#x of kind %u is another program without a reason\n", hash, what.kind);
    }
    const auto& all = results->corpus.builds[index];
    const auto& expected = kExpected[index];
    CHECK(kinds[Vertex] == expected.vertex && kinds[Pixel] == expected.pixel && kinds[Compute] == expected.compute && loops == expected.loops);
    CHECK(wrong == 0);
    CHECK(translated * 100 >= all.size() * 95);
    std::printf("note: %s: %zu shaders, %zu different, %zu translated both ways: %zu the same program, %zu corrected\n", kBuilds[index].label, all.size(), different.size(),
                translated, same, corrected);
    if (translated == all.size()) std::printf("coverage: Shaders for Vulkan | %s\n", kBuilds[index].key);
    else std::printf("not covered: %zu shaders of %s that were not translated\n", all.size() - translated, kBuilds[index].key);
}
// Names the builds each of whose shaders of these kinds is accepted.
void TellBuilds(const Results& results, const char* renderer, bool (*accepted)(const CorpusShader& shader, const Judged& judged)) {
    for (size_t index = 0; index < std::size(kBuilds); ++index) {
        const auto& all = results.corpus.builds[index];
        const size_t good = size_t(std::ranges::count_if(all, [&](const auto& entry) { return accepted(results.corpus.shaders[entry.shader], results.shaders[entry.shader]); }));
        if (!all.empty() && good == all.size()) std::printf("coverage: Shaders for %s | %s\n", renderer, kBuilds[index].key);
        else std::printf("not covered: %zu of %zu shaders of %s for %s\n", all.size() - good, all.size(), kBuilds[index].key, renderer);
    }
}

// ------------------------------------------------------------- each renderer ---

void TestSpirv() {
    const auto* results = Here();
    if (!results) return;
    size_t compared = 0;
    for (size_t i = 0; i < results->shaders.size(); ++i) {
        const auto& judged = results->shaders[i];
        if (!judged.done) continue;
        CHECK(judged.compared.Preserved());
        if (!results->corpus.shaders[i].loops || results->corpus.shaders[i].kind != Pixel) continue;
        ++compared;
        CHECK(judged.compared.spirv_now != 0 && judged.compared.spirv_now == judged.compared.spirv_before);
    }
    CHECK(compared == 10); // every different pixel shader with a loop
    std::printf("note: SPIR-V written both ways and equal for %zu shaders with loops; the others are the same program before SPIR-V\n", compared);
}
template <size_t target> void TestGlsl() {
    const auto* results = Here();
    if (!results) return;
    size_t written = 0, asked = 0;
    for (size_t i = 0; i < results->shaders.size(); ++i) {
        const auto& judged = results->shaders[i];
        if (!judged.done || results->corpus.shaders[i].kind == Compute) continue;
        ++asked;
        written += judged.written[target];
        if (judged.written[target] && !judged.accepted[target]) std::printf("  refused: shader %#x of kind %u\n", results->corpus.shaders[i].hash, results->corpus.shaders[i].kind);
        CHECK(!judged.written[target] || judged.accepted[target]);
    }
    CHECK(written == asked && asked > 1300);
    std::printf("note: %zu of %zu different vertex and pixel shaders written and accepted\n", written, asked);
    if (target) TellBuilds(*results, "OpenGL", [](const auto& shader, const auto& judged) { return shader.kind == Compute || (judged.done && judged.accepted[target]); });
}
void TestDirect3D() {
    const auto* results = Here();
    if (!results) return;
    std::map<Hlsl, size_t> verdicts;
    size_t loops = 0;
    for (size_t i = 0; i < results->shaders.size(); ++i) {
        const auto& judged = results->shaders[i];
        ++verdicts[judged.hlsl];
        CHECK(judged.hlsl != Hlsl::EndlessLoop);
        if (judged.hlsl == Hlsl::OtherError || judged.hlsl == Hlsl::NotConverted) {
            std::printf("  shader %#x: %s\n", results->corpus.shaders[i].hash, judged.hlsl == Hlsl::OtherError ? "refused for another reason" : "SPIRV-Cross did not convert it");
        }
        loops += judged.hlsl == Hlsl::Accepted && results->corpus.shaders[i].loops;
    }
    if (!kDirect3D) return NoDirect3D();
    CHECK(loops == 10 && verdicts[Hlsl::OtherError] == 0);
    TellBuilds(*results, "Direct3D 11, with loops", [](const auto& shader, const auto& judged) { return shader.kind != Pixel || !shader.loops || judged.hlsl == Hlsl::Accepted; });
    std::printf("note: ps_5_0 accepted %zu pixel shaders, among them the %zu with loops; %zu not converted\n", verdicts[Hlsl::Accepted], loops, verdicts[Hlsl::NotConverted]);
}

// ------------------------------------------------------------- the same shader elsewhere ---

void TestCanonicalVariants() {
    const auto* results = Here();
    if (!results) return;
    std::map<std::pair<u32, u32>, size_t> known;
    std::map<size_t, std::set<u32>> names;
    size_t occurrences = 0, loops = 0;
    for (const auto& build : results->corpus.builds) {
        for (const auto& [hash, shader] : build) {
            const auto& what = results->corpus.shaders[shader];
            CHECK(known.try_emplace({what.kind, hash}, shader).first->second == shader); // a name means one shader in every build
            if (what.kind == Pixel && what.loops) {
                names[shader].insert(hash);
                ++loops;
            }
            ++occurrences;
        }
    }
    size_t named = 0;
    for (const auto& [shader, hashes] : names) named += hashes.size();
    CHECK(loops == 58 && named == 20 && names.size() == 10);
    std::printf("note: %zu shaders in the nine builds, %zu different; with loops: %zu, under %zu names, %zu different\n", occurrences, results->corpus.shaders.size(), loops, named, names.size());
}
void TestOtherPackagings() {
    if (!Here()) return;
    for (const size_t index : {size_t{0}, size_t{4}, size_t{5}, size_t{8}}) {
        const std::string image = ReadImage(kBuilds[index].key);
        const auto usual = AllIn(image);
        CHECK(!usual.empty());
        CHECK(AllIn(std::string(4096 + 4, '\x5A') + image + std::string(512, '\0')) == usual); // the same files at other places
    }
}

// ------------------------------------------------------------- counterproofs ---

CorpusShader Made(const std::vector<u32>& code) {
    return {.kind = Pixel, .hash = 0xB06, .code = code, .slots = {}, .loops = true};
}
/// The comparison sees both old defects, and a SPIR-V that is another without a reason.
void TestSpirvRegression() {
    const auto compared = Compare(Made(SimpleLoop().code), {});
    CHECK(compared.Preserved() && compared.spirv_now != 0 && compared.now == compared.before);
    for (const Shape& shape : {Continue(), NoProvableEnd()}) {
        const auto old = Compare(Made(shape.code), {});
        CHECK(old.wrong_now == 0 && old.wrong_before > 0 && old.now != old.before && old.Preserved());
    }
    const auto chosen = Assembler().Mov(SUM, S(1)).Cmp(EQ_I, S(0), K(0)).Jump(IF_TRUE, 1).Mov(SUM, S(2)).Label(1).Return(SUM).Code();
    CHECK(Compare(Made(chosen), {}).wrong_now == 0 && Compare(Made(chosen), {}).now != Compare(Made(chosen), {}).before);

    const UserData user{};
    Translation right(Made(SimpleLoop().code), user, Recompiler::Now);
    auto words = right.Spirv();
    REQUIRE(words.size() > 100);
    auto broken = compared;
    words[words.size() / 2] ^= 1;
    broken.spirv_now = Fingerprint(words);
    CHECK(!broken.Preserved());
    auto worse = compared;
    worse.wrong_now = 1; // a correction that breaks what was right
    CHECK(!worse.Preserved());
}
/// Two builds give the same program for a shader they share, and one changed instruction is seen.
void TestDivergence() {
    CorpusShader shader = Made(ConstantBound().code);
    const auto* results = Here();
    if (results) shader = *std::ranges::find_if(results->corpus.shaders, [](const CorpusShader& one) { return one.kind == Pixel && one.loops; });
    const GuestInputs inputs(shader);
    const auto program = [&](const CorpusShader& one) { return Fingerprint(Translation(one, inputs.user, Recompiler::Now).Program()); };
    const u64 here = program(shader);
    CHECK(program(shader) == here);
    auto other = shader;
    const auto changed = std::ranges::find_if(other.code, [](u32 word) { return (word & 0xFE800000) == 2u << 30; }); // s_add_u32, s_add_i32
    REQUIRE(changed != other.code.end());
    *changed |= u32(SUB) << 23; // a counter that goes down in one build only
    CHECK(ContentOf(other) != ContentOf(shader) && program(other) != here);
}

constexpr fixture::Scenario kScenarios[] = {
    {251, "every shader of USA 1.00", TestBuild<0>},
    {252, "every shader of USA 1.01", TestBuild<1>},
    {253, "every shader of USA 1.02", TestBuild<2>},
    {254, "every shader of Europe 1.00", TestBuild<3>},
    {255, "every shader of Europe 1.01", TestBuild<4>},
    {256, "every shader of Japan 1.00", TestBuild<5>},
    {257, "every shader of Japan 1.03", TestBuild<6>},
    {258, "every shader of Japan 1.04", TestBuild<7>},
    {259, "every shader of Asia VERSION 01.01", TestBuild<8>},
    {260, "Vulkan: the same programs and the same SPIR-V", TestSpirv},
    {261, "desktop OpenGL 3.3: every shader accepted", TestGlsl<1>},
    {262, "OpenGL ES 3.0: every shader accepted", TestGlsl<0>},
    {263, "Direct3D's compiler offline", TestDirect3D},
    {264, "one name, one shader in every build", TestCanonicalVariants},
    {265, "other packagings of four builds", TestOtherPackagings},
    {289, "a SPIR-V regression", TestSpirvRegression},
    {290, "a build that diverges", TestDivergence},
};

} // namespace

int main(int argc, char** argv) {
    if (argc == 5 && std::string_view(argv[1]) == "--corpus") return CorpusChild(argv + 2);
    g_corpus_program = argv[0];
    return fixture::RunAnnounced<kScenarios>("the shaders of the nine builds, report 13S-MQVR5U", argc, argv);
}
