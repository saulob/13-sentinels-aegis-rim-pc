// The control flow of guest shaders, one small shader for each form, with results worked out by the same arithmetic in C++.
#pragma once

#include "bugreports06_lab.h"

namespace lab06 {

inline constexpr u32 I = 20, SUM = 21, T = 22, A = 23; // scalar registers of the loops below
inline constexpr u32 kHalf = 240, kOne = 242; // floating point constants

/// for (i = 0; i < s0; ++i) { body }, with labels 1 (head) and 2 (after).
template <typename Body> Assembler Counted(Body body, s32 sum = 0) {
    Assembler a;
    a.Mov(I, K(0)).Mov(SUM, K(sum)).Label(1).Cmp(GE_I, I, S(0)).Jump(IF_TRUE, 2);
    body(a);
    a.Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2);
    return a;
}
template <typename Expected> std::vector<Case> For(std::initializer_list<std::vector<u32>> inputs, Expected expected) {
    std::vector<Case> cases;
    for (const auto& input : inputs) cases.push_back({input, expected(input)});
    return cases;
}

inline Shape SimpleLoop() {
    return {"simple loop", Counted([](Assembler& a) { a.Op(ADD, SUM, SUM, I); }).Return(SUM).Code(),
            For({{0}, {1}, {2}, {5}, {100}}, [](const auto& in) { return in[0] ? in[0] * (in[0] - 1) / 2 : 0; })};
}
inline Shape DoWhile() {
    Assembler a;
    a.Mov(I, K(0)).Mov(SUM, K(0)).Label(1).Op(ADD, SUM, SUM, K(3)).Op(ADD, I, I, K(1)).Cmp(LT_I, I, S(0)).Jump(IF_TRUE, 1).Return(SUM);
    return {"do while", a.Code(), {{{0}, 3}, {{1}, 3}, {{4}, 12}, {{50}, 150}}};
}
inline Shape ConditionalBreak() {
    return {"conditional break", Counted([](Assembler& a) { a.Op(ADD, SUM, SUM, I).Cmp(GT_I, SUM, S(1)).Jump(IF_TRUE, 2); }).Return(SUM).Code(),
            For({{100, 10}, {3, 10}, {100, 0}, {0, 5}}, [](const auto& in) {
                u32 sum = 0;
                for (u32 i = 0; i < in[0]; ++i) if ((sum += i) > in[1]) break;
                return sum;
            })};
}
/// The branch at the end of the marked iteration always leaves.
inline Shape UnconditionalBreak() {
    return {"unconditional break", Counted([](Assembler& a) {
                a.Op(ADD, SUM, SUM, K(1)).Cmp(EQ_I, I, S(1)).Jump(IF_FALSE, 3).Op(ADD, SUM, SUM, K(50)).Jump(ALWAYS, 2).Label(3);
            }).Return(SUM).Code(), {{{5, 99}, 5}, {{5, 2}, 53}, {{5, 0}, 51}, {{0, 0}, 0}}};
}
inline Shape Continue() {
    Assembler a;
    a.Mov(I, K(0)).Mov(SUM, K(0)).Label(1).Op(ADD, I, I, K(1)).Cmp(GT_I, I, S(0)).Jump(IF_TRUE, 2);
    a.Op(AND, T, I, K(1)).Cmp(EQ_I, T, K(1)).Jump(IF_TRUE, 1).Op(ADD, SUM, SUM, I).Jump(ALWAYS, 1).Label(2).Return(SUM);
    return {"continue", a.Code(), {{{0}, 0}, {{1}, 0}, {{6}, 12}, {{7}, 12}, {{20}, 110}}};
}
inline Shape ContinueBeforeUpdate() {
    return {"continue before the update", Counted([](Assembler& a) {
                a.Op(AND, T, I, K(1)).Cmp(EQ_I, T, K(1)).Jump(IF_TRUE, 3).Op(ADD, SUM, SUM, I).Label(3);
            }).Return(SUM).Code(), {{{0}, 0}, {{1}, 0}, {{7}, 12}, {{21}, 110}}};
}
inline Shape Nested() {
    return {"nested", Counted([](Assembler& a) {
                a.Mov(T, K(0)).Label(4).Cmp(GE_I, T, I).Jump(IF_TRUE, 5).Op(ADD, SUM, SUM, T).Op(ADD, SUM, SUM, K(1)).Op(ADD, T, T, K(1)).Jump(ALWAYS, 4).Label(5);
            }).Return(SUM).Code(),
            For({{0}, {1}, {2}, {6}, {15}}, [](const auto& in) {
                u32 sum = 0;
                for (u32 i = 0; i < in[0]; ++i) for (u32 j = 0; j < i; ++j) sum += j + 1;
                return sum;
            })};
}
inline Shape TwoExits() {
    auto a = Counted([](Assembler& b) { b.Cmp(EQ_I, I, S(1)).Jump(IF_TRUE, 3).Op(ADD, SUM, SUM, K(2)); });
    a.Op(ADD, SUM, SUM, K(40)).Jump(ALWAYS, 6).Label(3).Op(ADD, SUM, SUM, K(20)).Label(6).Return(SUM);
    return {"two exits", a.Code(), {{{5, 99}, 50}, {{5, 3}, 26}, {{0, 0}, 40}, {{5, 0}, 20}}};
}
inline Shape ReturnInside() {
    auto a = Counted([](Assembler& b) { b.Cmp(EQ_I, I, S(1)).Jump(IF_TRUE, 3).Op(ADD, SUM, SUM, K(2)); });
    a.Return(SUM).Label(3).Return(I);
    return {"return inside", a.Code(), {{{5, 99}, 10}, {{5, 3}, 3}, {{5, 0}, 0}, {{0, 0}, 0}}};
}
/// Discards when the counter reaches s1 before s0; otherwise returns the sum.
inline Assembler DiscardInside() {
    auto a = Counted([](Assembler& b) {
        b.VMov(4, I).VCmp(5, S(1), 4).Put(2u << 30 | 15u << 23 | kExec << 16 | kVcc << 8 | kExec).Put(0xF8001090).Put(0).Op(ADD, SUM, SUM, I);
    });
    return a.Return(SUM);
}
inline Shape LoopCarried() {
    return {"loop carried value", Counted([](Assembler& a) { a.Op(MUL, SUM, SUM, K(3)).Op(ADD, SUM, SUM, I); }, 1).Return(SUM).Code(),
            For({{0}, {1}, {4}, {30}}, [](const auto& in) {
                u32 sum = 1;
                for (u32 i = 0; i < in[0]; ++i) sum = sum * 3 + i;
                return sum;
            })};
}
inline Shape Fibonacci() {
    Assembler a;
    a.Mov(I, K(0)).Mov(SUM, K(0)).Mov(A, K(1)).Label(1).Cmp(GE_I, I, S(0)).Jump(IF_TRUE, 2);
    a.Op(ADD, T, SUM, A).Mov(SUM, A).Mov(A, T).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Return(SUM);
    return {"two values that need each other", a.Code(), {{{0}, 0}, {{1}, 1}, {{2}, 1}, {{10}, 55}, {{40}, 102334155}}};
}
inline Shape Swap() {
    Assembler a;
    a.Mov(I, K(0)).Mov(SUM, S(1)).Mov(A, S(2)).Label(1).Cmp(GE_I, I, S(0)).Jump(IF_TRUE, 2);
    a.Mov(T, SUM).Mov(SUM, A).Mov(A, T).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Op(MUL, SUM, SUM, K(10)).Op(ADD, SUM, SUM, A).Return(SUM);
    return {"two values that trade places", a.Code(), {{{0, 4, 9}, 49}, {{1, 4, 9}, 94}, {{2, 4, 9}, 49}, {{7, 4, 9}, 94}}};
}
inline Shape UpdateInLatch() {
    Assembler a;
    a.Mov(I, K(0)).Mov(SUM, K(0)).Label(1).Cmp(EQ_U, I, S(1)).Jump(IF_FALSE, 3).Op(ADD, SUM, SUM, K(50));
    a.Label(3).Op(ADD, SUM, SUM, K(1)).Op(ADD, I, I, K(2)).Cmp(LT_U, I, S(0)).Jump(IF_TRUE, 1).Return(SUM);
    return {"update at the end", a.Code(), {{{10, 99}, 5}, {{10, 4}, 55}, {{10, 5}, 5}, {{1, 0}, 51}}};
}
inline Shape SignedCompare() {
    Assembler a;
    a.Mov(I, S(1)).Mov(SUM, K(0)).Label(1).Cmp(GE_I, I, S(0)).Jump(IF_TRUE, 2).Op(ADD, SUM, SUM, K(1)).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Return(SUM);
    return {"signed comparison", a.Code(), {{{3, u32(-5)}, 8}, {{u32(-2), u32(-5)}, 3}, {{u32(-5), 0}, 0}, {{0, u32(-1)}, 1}}};
}
inline Shape UnsignedCompare() {
    Assembler a;
    a.Mov(I, S(1)).Mov(SUM, K(0)).Label(1).Cmp(GE_U, I, S(0)).Jump(IF_TRUE, 2).Op(ADD, SUM, SUM, K(1)).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Return(SUM);
    return {"unsigned comparison", a.Code(), {{{0xFFFFFFFA, 0xFFFFFFF0}, 10}, {{0x80000003, 0x7FFFFFFE}, 5}, {{3, u32(-5)}, 0}, {{u32(-5), u32(-9)}, 4}}};
}
inline Shape Decreasing() {
    Assembler a;
    a.Mov(I, S(0)).Mov(SUM, K(0)).Label(1).Cmp(LE_I, I, K(0)).Jump(IF_TRUE, 2).Op(ADD, SUM, SUM, I).Op(SUB, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Return(SUM);
    return {"decreasing counter", a.Code(), {{{0}, 0}, {{1}, 1}, {{10}, 55}, {{u32(-3)}, 0}}};
}
inline Shape Increasing() {
    Assembler a;
    a.Mov(I, K(0)).Mov(SUM, K(0)).Label(1).Cmp(GE_I, I, S(0)).Jump(IF_TRUE, 2).Op(ADD, SUM, SUM, I).Op(ADD, I, I, S(1)).Jump(ALWAYS, 1).Label(2).Return(SUM);
    return {"increasing by a step", a.Code(), {{{10, 1}, 45}, {{10, 3}, 18}, {{10, 100}, 0}, {{0, 1}, 0}}};
}
inline Shape AtTheLimit() {
    Assembler a;
    a.Mov(I, S(0)).Mov(SUM, K(0)).Label(1).Cmp(EQ_U, I, S(1)).Jump(IF_TRUE, 2).Op(ADD, SUM, SUM, K(1)).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Return(SUM);
    return {"counter past its last value", a.Code(), {{{0xFFFFFFFD, 2}, 5}, {{0x7FFFFFFD, 0x80000001}, 4}, {{0xFFFFFFFF, 0}, 1}, {{6, 6}, 0}}};
}
/// v5 counts only the iterations the execution mask lets through.
inline Shape Masked() {
    Assembler a;
    a.Mov(I, K(0)).VMov(5, K(0)).Label(1).Cmp(GE_I, I, S(0)).Jump(IF_TRUE, 2);
    a.VMov(4, I).VCmp(4, S(1), 4).SaveExec(24).VAdd(5, K(2), 5).ExecFrom(24).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Out(5, 5, 5, 5);
    return {"execution mask", a.Code(), {{{6, 3}, 6}, {{6, 0}, 0}, {{2, 9}, 4}, {{0, 1}, 0}}};
}
/// The loop each pixel leaves on its own.
inline Shape Divergent() {
    Assembler a;
    a.VMov(4, K(0)).VMov(5, K(0)).Op1(4, 26, kExec).Label(1).VCmp(4, S(0), 4).Put(2u << 30 | 15u << 23 | kExec << 16 | kVcc << 8 | kExec);
    a.Jump(IF_EXECZ, 2).VAdd(5, V(4), 5).VAdd(4, K(1), 4).Jump(ALWAYS, 1).Label(2).ExecFrom(26).Out(5, 5, 5, 5);
    return {"divergent condition", a.Code(), {{{0}, 0}, {{1}, 0}, {{5}, 10}, {{20}, 190}}};
}
inline Shape ConstantBound() {
    Assembler a;
    a.Mov(I, K(0)).Mov(SUM, K(0)).Label(1).Op(ADD, SUM, SUM, S(0)).Op(ADD, I, I, K(1)).Load(T, 126).Cmp(LT_I, I, T).Jump(IF_TRUE, 1).Return(SUM);
    return {"constant bound", a.Code(), {{{0}, 0}, {{1}, 126}, {{3}, 378}}};
}
inline Shape DeadCode() {
    return {"dead code", Counted([](Assembler& a) { a.Op(MUL, A, I, I).Op(ADD, SUM, SUM, K(2)); }).Return(SUM).Code(), {{{0}, 0}, {{4}, 8}}};
}
/// The steps of s0 to 1 by halves and triples: no compiler can tell that it ends.
inline Shape NoProvableEnd() {
    Assembler a;
    a.Mov(I, S(0)).Mov(SUM, K(0)).Label(1).Cmp(LE_U, I, K(1)).Jump(IF_TRUE, 2).Op(ADD, SUM, SUM, K(1)).Op(AND, T, I, K(1)).Cmp(EQ_I, T, K(1)).Jump(IF_TRUE, 3);
    a.Op(SHR, I, I, K(1)).Jump(ALWAYS, 1).Label(3).Op(MUL, I, I, K(3)).Op(ADD, I, I, K(1)).Jump(ALWAYS, 1).Label(2).Return(SUM);
    return {"no provable end", a.Code(), {{{1}, 0}, {{6}, 8}, {{27}, 111}, {{97}, 118}}};
}
inline Shape BreakInBranch() {
    return {"break inside a branch", Counted([](Assembler& a) {
                a.Op(AND, T, I, K(1)).Cmp(EQ_I, T, K(1)).Jump(IF_FALSE, 3).Op(ADD, SUM, SUM, K(10)).Cmp(GT_I, I, S(1)).Jump(IF_TRUE, 2).Label(3).Op(ADD, SUM, SUM, K(1));
            }).Return(SUM).Code(), {{{10, 4}, 35}, {{10, 0}, 11}, {{3, 9}, 13}, {{0, 0}, 0}}};
}
inline Shape Named(Shape shape, const char* name, std::vector<Case> cases) {
    shape.name = name;
    shape.cases = std::move(cases);
    return shape;
}

inline std::vector<Shape> AllShapes() {
    return {SimpleLoop(), DoWhile(), ConditionalBreak(), UnconditionalBreak(), Continue(), ContinueBeforeUpdate(), Nested(), TwoExits(), ReturnInside(),
            LoopCarried(), Fibonacci(), Swap(), UpdateInLatch(), SignedCompare(), UnsignedCompare(), Decreasing(), Increasing(), AtTheLimit(), Masked(),
            Divergent(), ConstantBound(), DeadCode(), NoProvableEnd(), BreakInBranch()};
}

// ------------------------------------------------------------- the checks they share ---

inline constexpr std::array kTargets{Target::Gles300, Target::Desktop330};

inline bool CompilesOnDirect3D(const std::string& text) {
    const auto verdict = Direct3DCompiles(text);
    if (verdict.available && !verdict.compiled) std::printf("Direct3D: %s\n", verdict.message.c_str());
    return !kDirect3D || verdict.compiled;
}
inline bool Gives(const Recompiled& shader, const std::vector<Case>& cases) {
    return std::ranges::all_of(cases, [&](const Case& one) {
        const auto outcome = Run(shader, Words(one.user));
        return !outcome.endless && !outcome.unwritten && !outcome.bad_shift && !outcome.discarded && Red(outcome) == one.expected;
    });
}
inline bool Holds(const Shape& shape) {
    bool good = !shape.cases.empty();
    for (const Target target : kTargets) good &= Gives(Recompile(shape.code, {}, {.target = target}), shape.cases);
    return good && CompilesOnDirect3D(Recompile(shape.code).text);
}

// ------------------------------------------------------------- with a texture ---

/// v0, v1 and v2 add up samples along a line, `count` of them; the texture is in s0..s11.
inline std::vector<u32> TextureLoop(u32 count, bool literal) {
    Assembler a;
    a.Mov(I, K(0)).VMov(0, K(0)).VMov(1, K(0)).VMov(2, K(0)).VMov(3, kOne).Label(1).ToFloat(8, I);
    a.Put(0x7E000000 | 9u << 17 | 1u << 9 | kLiteral).Put(std::bit_cast<u32>(0.0078125f));
    a.Put(8u << 25 | 8u << 17 | 9u << 9 | V(8)).VMov(9, kHalf).Sample(4, 8);
    for (u32 c = 0; c < 3; ++c) a.Put(3u << 25 | c << 17 | c << 9 | V(4 + c));
    a.Op(ADD, I, I, K(1));
    if (literal) a.Load(T, count).Cmp(LT_I, I, T);
    else a.Cmp(LT_I, I, S(count));
    return a.Jump(IF_TRUE, 1).Out(0, 1, 2, 3).Code();
}
inline std::array<float, 3> TextureLoopByHand(u32 count) {
    std::array<float, 3> sum{};
    for (u32 i = 0; i < count; ++i) {
        const auto texel = Picture("", glsl::Floats({float(i) * 0.0078125f, 0.5f}));
        for (int c = 0; c < 3; ++c) sum[size_t(c)] += texel.F(c);
    }
    return sum;
}
inline bool Near(const glsl::Value& value, const std::array<float, 3>& expected, float most = 1e-3f) {
    return std::fabs(value.F(0) - expected[0]) <= most && std::fabs(value.F(1) - expected[1]) <= most && std::fabs(value.F(2) - expected[2]) <= most;
}

} // namespace lab06
