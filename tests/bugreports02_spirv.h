// Report 13S-V7K86M: runs a vertex shader's SPIR-V on the processor, so that a test compares the numbers the shader
// delivers and not its hash. As much of SPIR-V as the renderer and glslang write for the vertex stages of the tests.
#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include <fmt/format.h>
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp11>

#include "common/types.h"

namespace spirv {

using Vec4 = std::array<u32, 4>; // the bits of a vec4, uvec4 or ivec4

struct Input {
    Vec4 bits{};
    char type = 'f'; // of the host format: f, u or i
};
struct Outputs {
    Vec4 position{};
    std::map<u32, Vec4> parameters;      // by location
    std::map<std::string, Vec4> named;   // by name
    std::vector<std::string> mismatches; // inputs declared with another type than their format has
};

class Shader {
public:
    explicit Shader(std::span<const u32> code) {
        if (code.size() < 5 || code[0] != spv::MagicNumber) {
            throw std::runtime_error("not a SPIR-V module");
        }
        for (size_t at = 5; at < code.size();) {
            const u32 words = code[at] >> 16;
            if (!words || at + words > code.size()) {
                throw std::runtime_error("a cut SPIR-V module");
            }
            Declare({spv::Op(code[at] & 0xFFFF), {code.begin() + at + 1, code.begin() + at + words}});
            at += words;
        }
    }

    Outputs Run(const std::map<u32, Input>& inputs, u32 vertex = 0) {
        Outputs out;
        memory_.clear();
        for (const auto& [id, variable] : variables_) {
            auto& words = memory_[id];
            words.assign(types_.at(variable.type).words, 0);
            const auto& decoration = decorations_[id];
            if (variable.initializer) {
                words = values_.at(variable.initializer).words;
            }
            if (variable.storage != spv::StorageClass::Input) {
                continue;
            }
            if (decoration.builtin == u32(spv::BuiltIn::VertexIndex) || decoration.builtin == u32(spv::BuiltIn::VertexId)) {
                words[0] = vertex;
            } else if (const auto input = inputs.find(decoration.location); input != inputs.end()) {
                std::copy_n(input->second.bits.begin(), std::min<size_t>(4, words.size()), words.begin());
                if (const char type = Scalar(variable.type); type != input->second.type) {
                    out.mismatches.push_back(fmt::format("location {} is read as {} and its format is {}", decoration.location, type, input->second.type));
                }
            }
        }
        const auto constants = values_;
        Call(entry_, {});
        values_ = constants;
        for (const auto& [id, variable] : variables_) {
            if (variable.storage != spv::StorageClass::Output) {
                continue;
            }
            const auto& words = memory_[id];
            const auto& decoration = decorations_[id];
            const auto copy = [&](u32 offset) {
                Vec4 value{};
                std::copy_n(words.begin() + offset, std::min<size_t>(4, words.size() - offset), value.begin());
                return value;
            };
            if (const auto name = names_.find(id); name != names_.end()) {
                out.named[name->second] = copy(0);
            }
            if (decoration.builtin == u32(spv::BuiltIn::Position)) {
                out.position = copy(0);
            } else if (decoration.location != kNone) {
                out.parameters[decoration.location] = copy(0);
            } else if (types_.at(variable.type).op == spv::Op::OpTypeStruct) {
                u32 offset = 0;
                for (u32 i = 0; i < types_.at(variable.type).members.size(); ++i) {
                    if (member_builtins_[{variable.type, i}] == u32(spv::BuiltIn::Position)) {
                        out.position = copy(offset);
                    }
                    offset += types_.at(types_.at(variable.type).members[i]).words;
                }
            }
        }
        return out;
    }
    /// How often the module uses this operation.
    u32 Count(spv::Op op) const {
        u32 count = 0;
        for (const auto& [id, function] : functions_) {
            for (const auto& instruction : function.code) {
                count += instruction.op == op;
            }
        }
        return count;
    }

private:
    static constexpr u32 kNone = ~0u;
    struct Instruction {
        spv::Op op;
        std::vector<u32> args;
    };
    struct Type {
        spv::Op op{};
        u32 words = 1;
        std::vector<u32> members{}; // or the one element or pointed type
        bool is_signed = false;
    };
    struct Variable {
        u32 type;
        spv::StorageClass storage;
        u32 initializer = 0;
    };
    struct Decoration {
        u32 location = kNone, builtin = kNone;
    };
    struct Function {
        std::vector<u32> parameters;
        std::vector<Instruction> code;
        std::map<u32, size_t> labels;
    };
    struct Value {
        std::vector<u32> words{};
        u32 type = 0; // of the words, or of what a pointer points to
        u32 variable = 0, offset = 0;
    };

    void Declare(Instruction in) {
        const auto& a = in.args;
        switch (in.op) {
        case spv::Op::OpFunction:
            current_ = &functions_[a[1]];
            return;
        case spv::Op::OpFunctionEnd:
            current_ = nullptr;
            return;
        case spv::Op::OpFunctionParameter:
            current_->parameters.push_back(a[1]);
            return;
        default:
            break;
        }
        if (current_) {
            if (in.op == spv::Op::OpLabel) {
                current_->labels[a[0]] = current_->code.size();
            }
            current_->code.push_back(std::move(in));
            return;
        }
        switch (in.op) {
        case spv::Op::OpEntryPoint: entry_ = a[1]; break;
        case spv::Op::OpName: names_[a[0]] = reinterpret_cast<const char*>(a.data() + 1); break;
        case spv::Op::OpDecorate:
            if (a[1] == u32(spv::Decoration::Location)) {
                decorations_[a[0]].location = a[2];
            } else if (a[1] == u32(spv::Decoration::BuiltIn)) {
                decorations_[a[0]].builtin = a[2];
            }
            break;
        case spv::Op::OpMemberDecorate:
            if (a[2] == u32(spv::Decoration::BuiltIn)) {
                member_builtins_[{a[0], a[1]}] = a[3];
            }
            break;
        case spv::Op::OpTypeVoid: case spv::Op::OpTypeFunction: case spv::Op::OpTypeImage: case spv::Op::OpTypeSampler:
        case spv::Op::OpTypeSampledImage: case spv::Op::OpTypeBool:
            types_[a[0]] = {.op = in.op};
            break;
        case spv::Op::OpTypeInt: types_[a[0]] = {.op = in.op, .words = (a[1] + 31) / 32, .is_signed = a[2] != 0}; break;
        case spv::Op::OpTypeFloat: types_[a[0]] = {.op = in.op, .words = (a[1] + 31) / 32}; break;
        case spv::Op::OpTypeVector: case spv::Op::OpTypeMatrix:
            types_[a[0]] = {.op = in.op, .words = types_.at(a[1]).words * a[2], .members = {a[1]}};
            break;
        case spv::Op::OpTypeArray: types_[a[0]] = {.op = in.op, .words = types_.at(a[1]).words * values_.at(a[2]).words[0], .members = {a[1]}}; break;
        case spv::Op::OpTypeRuntimeArray: types_[a[0]] = {.op = in.op, .words = 0, .members = {a[1]}}; break;
        case spv::Op::OpTypeStruct: {
            Type type{.op = in.op, .words = 0, .members = {a.begin() + 1, a.end()}};
            for (const u32 member : type.members) {
                type.words += types_.at(member).words;
            }
            types_[a[0]] = type;
            break;
        }
        case spv::Op::OpTypePointer: types_[a[0]] = {.op = in.op, .members = {a[2]}}; break;
        case spv::Op::OpConstant: case spv::Op::OpSpecConstant: values_[a[1]] = {.words = {a.begin() + 2, a.end()}, .type = a[0]}; break;
        case spv::Op::OpConstantTrue: case spv::Op::OpSpecConstantTrue: values_[a[1]].words = {1}; break;
        case spv::Op::OpConstantFalse: case spv::Op::OpSpecConstantFalse: values_[a[1]].words = {0}; break;
        case spv::Op::OpConstantNull: case spv::Op::OpUndef: values_[a[1]] = {.words = std::vector<u32>(types_.at(a[0]).words), .type = a[0]}; break;
        case spv::Op::OpConstantComposite: values_[a[1]] = {.words = Join(std::span(a).subspan(2)), .type = a[0]}; break;
        case spv::Op::OpVariable: variables_[a[1]] = {types_.at(a[0]).members[0], spv::StorageClass(a[2]), a.size() > 3 ? a[3] : 0}; break;
        default: break; // names, capabilities and modes change no number
        }
    }
    std::vector<u32> Join(std::span<const u32> ids) const {
        std::vector<u32> words;
        for (const u32 id : ids) {
            const auto& part = values_.at(id).words;
            words.insert(words.end(), part.begin(), part.end());
        }
        return words;
    }
    char Scalar(u32 type) const {
        const auto& info = types_.at(type);
        return info.op == spv::Op::OpTypeInt ? (info.is_signed ? 'i' : 'u') : info.op == spv::Op::OpTypeFloat ? 'f' : Scalar(info.members.at(0));
    }
    // Moves `offset` to the member and gives its type.
    u32 Step(u32 type, u32 index, u32& offset) const {
        const auto& info = types_.at(type);
        if (info.op == spv::Op::OpTypeStruct) {
            for (u32 i = 0; i < index; ++i) {
                offset += types_.at(info.members.at(i)).words;
            }
            return info.members.at(index);
        }
        offset += index * types_.at(info.members.at(0)).words;
        return info.members.at(0);
    }

    std::vector<u32> Call(u32 id, const std::vector<Value>& arguments) {
        const auto& function = functions_.at(id);
        for (size_t i = 0; i < arguments.size(); ++i) {
            values_[function.parameters[i]] = arguments[i];
        }
        u32 block = 0, previous = 0, steps = 0;
        for (size_t at = 0; at < function.code.size(); ++at) {
            if (++steps > 100'000) {
                throw std::runtime_error("an endless shader");
            }
            const auto& [op, a] = function.code[at];
            const auto jump = [&](u32 label) { at = function.labels.at(label) - 1; };
            switch (op) {
            case spv::Op::OpLabel: previous = block, block = a[0]; break;
            case spv::Op::OpBranch: jump(a[0]); break;
            case spv::Op::OpBranchConditional: jump(values_.at(a[0]).words[0] ? a[1] : a[2]); break;
            case spv::Op::OpSwitch: {
                u32 label = a[1];
                for (size_t i = 2; i + 1 < a.size(); i += 2) {
                    label = a[i] == values_.at(a[0]).words[0] ? a[i + 1] : label;
                }
                jump(label);
                break;
            }
            case spv::Op::OpPhi:
                for (size_t i = 2; i + 1 < a.size(); i += 2) {
                    if (a[i + 1] == previous) {
                        values_[a[1]] = values_.at(a[i]);
                    }
                }
                break;
            case spv::Op::OpReturn: case spv::Op::OpKill: return {};
            case spv::Op::OpReturnValue: return values_.at(a[0]).words;
            case spv::Op::OpSelectionMerge: case spv::Op::OpLoopMerge: case spv::Op::OpNop: case spv::Op::OpLine: case spv::Op::OpNoLine: break;
            case spv::Op::OpVariable: {
                const u32 type = types_.at(a[0]).members[0];
                memory_[a[1]].assign(types_.at(type).words, 0);
                if (a.size() > 3) {
                    memory_[a[1]] = values_.at(a[3]).words;
                }
                values_[a[1]] = {.type = type, .variable = a[1]};
                break;
            }
            case spv::Op::OpFunctionCall: {
                std::vector<Value> passed;
                for (size_t i = 3; i < a.size(); ++i) {
                    passed.push_back(Pointer(a[i]));
                }
                auto result = Call(a[2], passed);
                values_[a[1]] = {.words = std::move(result), .type = a[0]};
                break;
            }
            case spv::Op::OpAccessChain: case spv::Op::OpInBoundsAccessChain: {
                Value pointer = Pointer(a[2]);
                for (size_t i = 3; i < a.size(); ++i) {
                    pointer.type = Step(pointer.type, values_.at(a[i]).words[0], pointer.offset);
                }
                values_[a[1]] = pointer;
                break;
            }
            case spv::Op::OpLoad: {
                const Value from = Pointer(a[2]);
                const auto& words = memory_[from.variable];
                std::vector<u32> to(types_.at(a[0]).words);
                for (size_t i = 0; i < to.size() && from.offset + i < words.size(); ++i) {
                    to[i] = words[from.offset + i]; // memory nothing was given for reads as zero
                }
                values_[a[1]] = {.words = std::move(to), .type = a[0]};
                break;
            }
            case spv::Op::OpStore: {
                const Value to = Pointer(a[0]);
                const auto& words = values_.at(a[1]).words;
                auto& memory = memory_[to.variable];
                for (size_t i = 0; i < words.size() && to.offset + i < memory.size(); ++i) {
                    memory[to.offset + i] = words[i];
                }
                break;
            }
            default: values_[a.at(1)] = {.words = Compute(op, a), .type = a[0]}; break;
            }
        }
        return {};
    }
    Value Pointer(u32 id) const {
        if (const auto variable = variables_.find(id); variable != variables_.end()) {
            return {.type = variable->second.type, .variable = id};
        }
        return values_.at(id);
    }

    static float F(u32 bits) { return std::bit_cast<float>(bits); }
    static u32 U(float value) { return std::bit_cast<u32>(value); }
    static s32 S(u32 bits) { return static_cast<s32>(bits); }

    std::vector<u32> Compute(spv::Op op, const std::vector<u32>& a) const {
        const u32 size = types_.at(a[0]).words;
        std::vector<u32> out(size);
        const auto arg = [&](size_t i) -> const std::vector<u32>& { return values_.at(a.at(i)).words; };
        const auto each = [&](auto&& compute) {
            for (u32 i = 0; i < size; ++i) {
                out[i] = compute(i);
            }
            return out;
        };
        const auto one = [&](auto&& compute) { return each([&](u32 i) { return u32(compute(arg(2)[i])); }); };
        const auto two = [&](auto&& compute) { return each([&](u32 i) { return u32(compute(arg(2)[i], arg(3)[i])); }); };
        switch (op) {
        case spv::Op::OpUndef: return out;
        case spv::Op::OpCopyObject: case spv::Op::OpBitcast: case spv::Op::OpCopyLogical: return arg(2);
        case spv::Op::OpCompositeConstruct: return Join(std::span(a).subspan(2));
        case spv::Op::OpCompositeExtract: {
            u32 offset = 0, type = values_.at(a[2]).type;
            for (size_t i = 3; i < a.size(); ++i) {
                type = Step(type, a[i], offset);
            }
            return each([&](u32 i) { return arg(2)[offset + i]; });
        }
        case spv::Op::OpCompositeInsert: {
            out = arg(3);
            u32 offset = 0, type = a[0];
            for (size_t i = 4; i < a.size(); ++i) {
                type = Step(type, a[i], offset);
            }
            std::ranges::copy(arg(2), out.begin() + offset);
            return out;
        }
        case spv::Op::OpVectorShuffle: {
            const auto joined = Join(std::array{a[2], a[3]});
            return each([&](u32 i) { return a[4 + i] == kNone ? 0 : joined.at(a[4 + i]); });
        }
        case spv::Op::OpVectorExtractDynamic: return {arg(2).at(arg(3)[0])};
        case spv::Op::OpSelect: return each([&](u32 i) { return arg(2)[arg(2).size() == size ? i : 0] ? arg(3)[i] : arg(4)[i]; });
        case spv::Op::OpConvertUToF: return one([](u32 x) { return U(float(x)); });
        case spv::Op::OpConvertSToF: return one([](u32 x) { return U(float(S(x))); });
        case spv::Op::OpConvertFToU: return one([](u32 x) { return F(x) <= 0 || std::isnan(F(x)) ? 0u : F(x) >= 4294967296.f ? ~0u : u32(F(x)); });
        case spv::Op::OpConvertFToS: return one([](u32 x) { return std::isnan(F(x)) ? 0 : F(x) >= 2147483648.f ? 0x7FFFFFFF : F(x) <= -2147483648.f ? s32(0x80000000) : s32(F(x)); });
        case spv::Op::OpFNegate: return one([](u32 x) { return x ^ 0x80000000; });
        case spv::Op::OpSNegate: return one([](u32 x) { return 0u - x; });
        case spv::Op::OpNot: return one([](u32 x) { return ~x; });
        case spv::Op::OpLogicalNot: return one([](u32 x) { return !x; });
        case spv::Op::OpIsNan: return one([](u32 x) { return std::isnan(F(x)); });
        case spv::Op::OpIsInf: return one([](u32 x) { return std::isinf(F(x)); });
        case spv::Op::OpFAdd: return two([](u32 x, u32 y) { return U(F(x) + F(y)); });
        case spv::Op::OpFSub: return two([](u32 x, u32 y) { return U(F(x) - F(y)); });
        case spv::Op::OpFMul: return two([](u32 x, u32 y) { return U(F(x) * F(y)); });
        case spv::Op::OpFDiv: return two([](u32 x, u32 y) { return U(F(x) / F(y)); });
        case spv::Op::OpVectorTimesScalar: return each([&](u32 i) { return U(F(arg(2)[i]) * F(arg(3)[0])); });
        case spv::Op::OpIAdd: return two([](u32 x, u32 y) { return x + y; });
        case spv::Op::OpISub: return two([](u32 x, u32 y) { return x - y; });
        case spv::Op::OpIMul: return two([](u32 x, u32 y) { return x * y; });
        case spv::Op::OpUDiv: return two([](u32 x, u32 y) { return y ? x / y : 0; });
        case spv::Op::OpUMod: return two([](u32 x, u32 y) { return y ? x % y : 0; });
        case spv::Op::OpShiftLeftLogical: return two([](u32 x, u32 y) { return x << (y & 31); });
        case spv::Op::OpShiftRightLogical: return two([](u32 x, u32 y) { return x >> (y & 31); });
        case spv::Op::OpShiftRightArithmetic: return two([](u32 x, u32 y) { return S(x) >> (y & 31); });
        case spv::Op::OpBitwiseAnd: case spv::Op::OpLogicalAnd: return two([](u32 x, u32 y) { return x & y; });
        case spv::Op::OpBitwiseOr: case spv::Op::OpLogicalOr: return two([](u32 x, u32 y) { return x | y; });
        case spv::Op::OpBitwiseXor: case spv::Op::OpLogicalNotEqual: return two([](u32 x, u32 y) { return x ^ y; });
        case spv::Op::OpIEqual: case spv::Op::OpLogicalEqual: return two([](u32 x, u32 y) { return x == y; });
        case spv::Op::OpINotEqual: return two([](u32 x, u32 y) { return x != y; });
        case spv::Op::OpULessThan: return two([](u32 x, u32 y) { return x < y; });
        case spv::Op::OpUGreaterThanEqual: return two([](u32 x, u32 y) { return x >= y; });
        case spv::Op::OpUGreaterThan: return two([](u32 x, u32 y) { return x > y; });
        case spv::Op::OpSLessThan: return two([](u32 x, u32 y) { return S(x) < S(y); });
        case spv::Op::OpSGreaterThan: return two([](u32 x, u32 y) { return S(x) > S(y); });
        case spv::Op::OpFOrdEqual: return two([](u32 x, u32 y) { return F(x) == F(y); });
        case spv::Op::OpFUnordNotEqual: return two([](u32 x, u32 y) { return F(x) != F(y); });
        case spv::Op::OpFOrdLessThan: return two([](u32 x, u32 y) { return F(x) < F(y); });
        case spv::Op::OpFOrdGreaterThan: return two([](u32 x, u32 y) { return F(x) > F(y); });
        case spv::Op::OpBitFieldUExtract:
            return each([&](u32 i) { return u32((u64(arg(2)[i]) >> arg(3)[0]) & ((u64{1} << arg(4)[0]) - 1)); });
        case spv::Op::OpExtInst: return Extended(a, out);
        default: throw std::runtime_error(fmt::format("the SPIR-V operation {} is not known here", u32(op)));
        }
    }
    std::vector<u32> Extended(const std::vector<u32>& a, std::vector<u32> out) const {
        const auto arg = [&](size_t i, u32 c) { return F(values_.at(a.at(4 + i)).words[c]); };
        for (u32 c = 0; c < out.size(); ++c) {
            switch (GLSLstd450(a[3])) {
            case GLSLstd450FAbs: out[c] = U(std::fabs(arg(0, c))); break;
            case GLSLstd450Floor: out[c] = U(std::floor(arg(0, c))); break;
            case GLSLstd450FMin: case GLSLstd450NMin: out[c] = U(std::fmin(arg(0, c), arg(1, c))); break;
            case GLSLstd450FMax: case GLSLstd450NMax: out[c] = U(std::fmax(arg(0, c), arg(1, c))); break;
            case GLSLstd450FClamp: case GLSLstd450NClamp: out[c] = U(std::fmin(std::fmax(arg(0, c), arg(1, c)), arg(2, c))); break;
            case GLSLstd450Fma: out[c] = U(std::fma(arg(0, c), arg(1, c), arg(2, c))); break;
            default: throw std::runtime_error(fmt::format("the GLSL.std.450 operation {} is not known here", a[3]));
            }
        }
        return out;
    }

    u32 entry_ = 0;
    Function* current_ = nullptr;
    std::map<u32, Type> types_;
    std::map<u32, Value> values_;
    std::map<u32, Variable> variables_;
    std::map<u32, Decoration> decorations_;
    std::map<u32, std::string> names_;
    std::map<std::pair<u32, u32>, u32> member_builtins_{};
    std::map<u32, Function> functions_;
    std::map<u32, std::vector<u32>> memory_;
};

} // namespace spirv
