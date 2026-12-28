// Runs the fragment shaders the port writes, one pixel at a time and without a driver: the language subset of
// emit_glsl.cpp, with a limit on iterations, so that a loop that never ends is an answer and not a hang.
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace glsl {

struct Value {
    char kind = 'u'; // b, u, i or f
    int size = 1;
    std::array<uint32_t, 4> bits{};

    float F(int at = 0) const { return std::bit_cast<float>(bits[size_t(at)]); }
    int32_t I(int at = 0) const { return int32_t(bits[size_t(at)]); }
};
inline Value Floats(std::initializer_list<float> parts) {
    Value value{'f', int(parts.size()), {}};
    size_t at = 0;
    for (const float part : parts) value.bits[at++] = std::bit_cast<uint32_t>(part);
    return value;
}
inline Value Uints(std::initializer_list<uint32_t> parts) {
    Value value{'u', int(parts.size()), {}};
    size_t at = 0;
    for (const uint32_t part : parts) value.bits[at++] = part;
    return value;
}

struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Node {
    std::string op;
    std::vector<std::unique_ptr<Node>> args{};
    Value value{};
    int slot = -1;
};
using NodePtr = std::unique_ptr<Node>;

struct Variable {
    Value value{};
    bool written = false;
    std::vector<Value> elements{};
};
struct Function {
    std::vector<int> parameters;
    NodePtr body;
};

/// What one run of a shader did.
struct Outcome {
    bool endless = false;   ///< a loop reached the limit
    bool discarded = false;
    bool unwritten = false; ///< a variable was read before anything was written to it
    bool bad_shift = false; ///< by 32 or more, undefined in GLSL
    uint64_t iterations = 0;
    uint64_t samples = 0;
    std::map<std::string, Value> outputs{};
};

class Shader {
public:
    using Sampler = std::function<Value(const std::string& name, const Value& at)>;

    explicit Shader(std::string_view source) { Parse(source); }

    std::vector<uint32_t> ring;                          ///< what tsr_ring holds
    std::map<std::string, std::vector<Value>> uniforms;
    std::map<std::string, Value> inputs;
    Sampler sampler = [](const std::string&, const Value&) { return Floats({0, 0, 0, 1}); };
    uint64_t most_iterations = 20'000;

    Outcome Run() {
        outcome_ = {};
        for (size_t i = 0; i < names_.size(); ++i) {
            Variable& variable = variables_[i];
            variable.written = false;
            if (const auto uniform = uniforms.find(names_[i]); uniform != uniforms.end()) {
                variable.elements = uniform->second;
                variable.value = uniform->second.at(0);
                variable.written = true;
            } else if (const auto input = inputs.find(names_[i]); input != inputs.end()) {
                variable.value = input->second;
                variable.written = true;
            }
        }
        for (const auto& [slot, start] : constants_) {
            variables_[size_t(slot)].value = Evaluate(*start);
            variables_[size_t(slot)].written = true;
        }
        const auto entry = functions_.find("main");
        if (entry == functions_.end()) throw Error("no main");
        const Flow flow = Execute(*entry->second.body);
        outcome_.endless = flow == Flow::Endless;
        outcome_.discarded = flow == Flow::Discard;
        for (const int slot : outputs_) outcome_.outputs[names_[size_t(slot)]] = variables_[size_t(slot)].value;
        return outcome_;
    }

private:
    enum class Flow { Next, Break, Continue, Return, Discard, Endless };

    // ------------------------------------------------------------- reading ---

    struct Token {
        char kind; // n number, w word, p punctuation, e end
        std::string text;
    };

    void Tokenize(std::string_view text) {
        static constexpr std::array<std::string_view, 22> longest{"<<=", ">>=", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "+=",
                                                                  "-=", "*=", "/=", "|=", "&=", "^=", "++", "--", "%=", "##", "//"};
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        for (size_t at = 0; at < text.size();) {
            const char c = text[at];
            if (std::isspace(static_cast<unsigned char>(c))) {
                ++at;
            } else if (c == '#') {
                at = std::min(text.find('\n', at), text.size());
            } else if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && at + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[at + 1])))) {
                size_t end = at + 1;
                while (end < text.size() && (word(text[end]) || text[end] == '.' ||
                                             ((text[end] == '-' || text[end] == '+') && (text[end - 1] == 'e' || text[end - 1] == 'E') && !text.substr(at).starts_with("0x")))) ++end;
                tokens_.push_back({'n', std::string(text.substr(at, end - at))});
                at = end;
            } else if (word(c)) {
                size_t end = at;
                while (end < text.size() && word(text[end])) ++end;
                tokens_.push_back({'w', std::string(text.substr(at, end - at))});
                at = end;
            } else {
                std::string_view found = text.substr(at, 1);
                for (const std::string_view candidate : longest) {
                    if (text.substr(at).starts_with(candidate)) {
                        found = candidate;
                        break;
                    }
                }
                tokens_.push_back({'p', std::string(found)});
                at += found.size();
            }
        }
        tokens_.push_back({'e', ""});
    }
    const std::string& Peek(size_t ahead = 0) const { return tokens_[std::min(at_ + ahead, tokens_.size() - 1)].text; }
    std::string Next() {
        if (tokens_[at_].kind == 'e') throw Error("the source ends early");
        return tokens_[at_++].text;
    }
    bool Accept(std::string_view text) {
        if (tokens_[at_].kind == 'e' || Peek() != text) return false;
        ++at_;
        return true;
    }
    void Expect(std::string_view text) {
        if (!Accept(text)) throw Error("expected '" + std::string(text) + "' and not '" + Peek() + "'");
    }
    static bool TypeOf(const std::string& name, Value& type) {
        static const std::map<std::string, std::pair<char, int>> types{
            {"bool", {'b', 1}}, {"uint", {'u', 1}}, {"int", {'i', 1}}, {"float", {'f', 1}}, {"vec2", {'f', 2}}, {"vec3", {'f', 3}}, {"vec4", {'f', 4}},
            {"uvec2", {'u', 2}}, {"uvec3", {'u', 3}}, {"uvec4", {'u', 4}}, {"ivec2", {'i', 2}}, {"ivec3", {'i', 3}}, {"ivec4", {'i', 4}},
            {"bvec2", {'b', 2}}, {"bvec3", {'b', 3}}, {"bvec4", {'b', 4}}, {"void", {'v', 0}}};
        const auto found = types.find(name);
        if (found == types.end()) return false;
        type = {found->second.first, found->second.second, {}};
        return true;
    }
    int Declare(const std::string& name, const Value& type) {
        names_.push_back(name);
        variables_.push_back({type, false, {}});
        scope_[name] = int(names_.size()) - 1;
        return scope_[name];
    }

    void Parse(std::string_view source) {
        Tokenize(source);
        while (tokens_[at_].kind != 'e') {
            if (Accept("precision")) {
                while (!Accept(";")) Next();
                continue;
            }
            bool is_output = false, is_constant = false;
            for (;;) {
                if (Accept("layout")) {
                    while (!Accept(")")) Next();
                } else if (Accept("out")) {
                    is_output = true;
                } else if (Accept("const")) {
                    is_constant = true;
                } else if (!(Accept("in") || Accept("uniform") || Accept("flat") || Accept("highp") || Accept("centroid") || Accept("noperspective"))) {
                    break;
                }
            }
            Value type;
            const std::string type_name = Next(), name = Next();
            if (!TypeOf(type_name, type) && type_name.find("sampler") == std::string::npos) throw Error("unknown type " + type_name);
            if (Accept("(")) {
                ParseFunction(name);
                continue;
            }
            const int slot = Declare(name, type);
            if (is_output) outputs_.push_back(slot);
            while (Accept("[")) {
                while (!Accept("]")) Next();
            }
            if (Accept("=")) {
                if (!is_constant) throw Error("a global with a value");
                constants_.emplace_back(slot, Expression());
            }
            Expect(";");
        }
    }
    void ParseFunction(const std::string& name) {
        const auto outer = scope_;
        Function function;
        while (!Accept(")")) {
            Value type;
            if (!TypeOf(Next(), type)) throw Error("a parameter of an unknown type");
            function.parameters.push_back(Declare(Next(), type));
            Accept(",");
        }
        function.body = Statement();
        functions_[name] = std::move(function);
        scope_ = outer;
    }

    static NodePtr Make(std::string op, NodePtr a = {}, NodePtr b = {}, NodePtr c = {}, NodePtr d = {}) {
        auto node = std::make_unique<Node>();
        node->op = std::move(op);
        for (NodePtr* arg : {&a, &b, &c, &d}) {
            if (*arg) node->args.push_back(std::move(*arg));
        }
        return node;
    }
    NodePtr Declaration() {
        Value type;
        TypeOf(Next(), type);
        auto block = Make("block");
        do {
            const int slot = Declare(Next(), type);
            if (Accept("=")) {
                auto target = Make("variable");
                target->slot = slot;
                block->args.push_back(Make("=", std::move(target), Expression()));
            } else {
                auto fresh = Make("fresh");
                fresh->slot = slot;
                block->args.push_back(std::move(fresh));
            }
        } while (Accept(","));
        Expect(";");
        return block;
    }
    NodePtr Statement() {
        Value type;
        if (Accept("{")) {
            auto block = Make("block");
            while (!Accept("}")) block->args.push_back(Statement());
            return block;
        }
        if (Accept(";")) return Make("block");
        if (Accept("if")) {
            Expect("(");
            auto condition = Expression();
            Expect(")");
            auto then = Statement();
            return Accept("else") ? Make("if", std::move(condition), std::move(then), Statement()) : Make("if", std::move(condition), std::move(then));
        }
        if (Accept("do")) {
            auto body = Statement();
            Expect("while");
            auto condition = Expression();
            Expect(";");
            return Make("do", std::move(body), std::move(condition));
        }
        if (Accept("while")) {
            Expect("(");
            auto condition = Expression();
            Expect(")");
            return Make("while", std::move(condition), Statement());
        }
        for (const char* jump : {"break", "continue", "discard"}) {
            if (Accept(jump)) {
                Expect(";");
                return Make(jump);
            }
        }
        if (Accept("return")) {
            if (Accept(";")) return Make("return");
            auto node = Make("return", Expression());
            Expect(";");
            return node;
        }
        if (TypeOf(Peek(), type) && tokens_[at_ + 1].kind == 'w') return Declaration();
        auto expression = Expression();
        Expect(";");
        return expression;
    }

    NodePtr Expression() {
        auto left = Conditional();
        for (const char* op : {"=", "+=", "-=", "*=", "/=", "|=", "&=", "^=", "<<=", ">>="}) {
            if (Accept(op)) return Make(op, std::move(left), Expression());
        }
        return left;
    }
    NodePtr Conditional() {
        auto condition = Binary(0);
        if (!Accept("?")) return condition;
        auto yes = Expression();
        Expect(":");
        return Make("?", std::move(condition), std::move(yes), Conditional());
    }
    NodePtr Binary(size_t level) {
        static const std::vector<std::vector<std::string>> levels{{"||"}, {"&&"}, {"|"}, {"^"}, {"&"}, {"==", "!="}, {"<", ">", "<=", ">="},
                                                                  {"<<", ">>"}, {"+", "-"}, {"*", "/", "%"}};
        if (level == levels.size()) return Unary();
        auto left = Binary(level + 1);
        for (bool found = true; found;) {
            found = false;
            for (const std::string& op : levels[level]) {
                if (tokens_[at_].kind == 'p' && Accept(op)) {
                    left = Make(op, std::move(left), Binary(level + 1));
                    found = true;
                    break;
                }
            }
        }
        return left;
    }
    NodePtr Unary() {
        for (const char* op : {"-", "!", "~", "+"}) {
            if (Accept(op)) return Make(std::string("unary") + op, Unary());
        }
        if (Accept("++")) return Make("step+", Unary());
        if (Accept("--")) return Make("step-", Unary());
        return Postfix(Primary());
    }
    NodePtr Postfix(NodePtr node) {
        for (;;) {
            if (Accept("[")) {
                node = Make("[]", std::move(node), Expression());
                Expect("]");
            } else if (Accept(".")) {
                auto field = Make("field", std::move(node));
                const std::string names = Next();
                field->value.size = int(names.size());
                for (size_t i = 0; i < names.size(); ++i) {
                    const size_t part = std::string_view("xyzwrgba").find(names[i]);
                    if (names.size() > 4 || part == std::string_view::npos) throw Error("unknown field " + names);
                    field->value.bits[i] = uint32_t(part % 4);
                }
                node = std::move(field);
            } else {
                return node;
            }
        }
    }
    NodePtr Primary() {
        if (Accept("(")) {
            auto inner = Expression();
            Expect(")");
            return inner;
        }
        const Token token = tokens_[at_];
        Next();
        if (token.kind == 'n') {
            auto node = Make("literal");
            const bool hex = token.text.starts_with("0x");
            if (!hex && token.text.find_first_of(".eE") != std::string::npos) {
                node->value = Floats({std::strtof(token.text.c_str(), nullptr)});
            } else {
                node->value = {token.text.back() == 'u' ? 'u' : 'i', 1, {uint32_t(std::strtoull(token.text.c_str(), nullptr, 0))}};
            }
            return node;
        }
        if (token.text == "true" || token.text == "false") {
            auto node = Make("literal");
            node->value = {'b', 1, {token.text == "true"}};
            return node;
        }
        if (token.kind == 'w' && Accept("(")) {
            auto call = Make("call " + token.text);
            while (!Accept(")")) {
                call->args.push_back(Expression());
                Accept(",");
            }
            return call;
        }
        const auto found = scope_.find(token.text);
        if (found == scope_.end()) throw Error("unknown name '" + token.text + "'");
        auto node = Make("variable");
        node->slot = found->second;
        return node;
    }

    // ------------------------------------------------------------- running ---

    static bool True(const Value& value) { return value.bits[0] != 0; }

    Flow Execute(const Node& node) {
        if (node.op == "block") {
            for (const NodePtr& statement : node.args) {
                if (const Flow flow = Execute(*statement); flow != Flow::Next) return flow;
            }
            return Flow::Next;
        }
        if (node.op == "if") {
            if (True(Evaluate(*node.args[0]))) return Execute(*node.args[1]);
            return node.args.size() > 2 ? Execute(*node.args[2]) : Flow::Next;
        }
        if (node.op == "do" || node.op == "while") {
            const bool first = node.op == "while";
            for (;;) {
                if (first && !True(Evaluate(*node.args[0]))) return Flow::Next;
                if (++outcome_.iterations > most_iterations) return Flow::Endless;
                const Flow flow = Execute(*node.args[first ? 1 : 0]);
                if (flow == Flow::Break) return Flow::Next;
                if (flow != Flow::Next && flow != Flow::Continue) return flow;
                if (!first && !True(Evaluate(*node.args[1]))) return Flow::Next;
            }
        }
        if (node.op == "break") return Flow::Break;
        if (node.op == "continue") return Flow::Continue;
        if (node.op == "discard") return Flow::Discard;
        if (node.op == "return") {
            if (!node.args.empty()) returned_ = Evaluate(*node.args[0]);
            return Flow::Return;
        }
        if (node.op == "fresh") {
            variables_[size_t(node.slot)].written = false;
            return Flow::Next;
        }
        Evaluate(node);
        return std::exchange(pending_, Flow::Next);
    }

    void Store(const Node& target, const Value& value) {
        if (target.op == "variable") {
            Variable& variable = variables_[size_t(target.slot)];
            if (variable.value.kind != value.kind || variable.value.size != value.size) throw Error("a value of another type is assigned to " + names_[size_t(target.slot)]);
            variable.value = value;
            variable.written = true;
            return;
        }
        if (target.op != "[]" && target.op != "field") throw Error("this cannot be assigned to");
        Variable& variable = variables_[size_t(target.args[0]->slot)];
        const uint32_t part = target.op == "[]" ? Evaluate(*target.args[1]).bits[0] : target.value.bits[0];
        variable.value.bits.at(part) = value.bits[0];
        variable.written = true;
    }

    Value Evaluate(const Node& node) {
        const std::string& op = node.op;
        if (op == "literal") return node.value;
        if (op == "variable") {
            const Variable& variable = variables_[size_t(node.slot)];
            outcome_.unwritten |= !variable.written;
            return variable.value;
        }
        if (op == "[]") {
            const uint32_t at = Evaluate(*node.args[1]).bits[0];
            if (node.args[0]->op == "variable") {
                const Variable& variable = variables_[size_t(node.args[0]->slot)];
                if (!variable.elements.empty()) return variable.elements.at(at);
            }
            const Value whole = Evaluate(*node.args[0]);
            if (int(at) >= whole.size) throw Error("an index outside its vector");
            return {whole.kind, 1, {whole.bits[at]}};
        }
        if (op == "field") {
            const Value whole = Evaluate(*node.args[0]);
            Value out{whole.kind, node.value.size, {}};
            for (int i = 0; i < out.size; ++i) out.bits[size_t(i)] = whole.bits.at(node.value.bits[size_t(i)]);
            return out;
        }
        if (op == "?") return Evaluate(*node.args[True(Evaluate(*node.args[0])) ? 1 : 2]);
        if (op == "&&") return {'b', 1, {True(Evaluate(*node.args[0])) && True(Evaluate(*node.args[1]))}};
        if (op == "||") return {'b', 1, {True(Evaluate(*node.args[0])) || True(Evaluate(*node.args[1]))}};
        if (op == "=") {
            const Value value = Evaluate(*node.args[1]);
            Store(*node.args[0], value);
            return value;
        }
        if (op == "step+" || op == "step-") {
            const Value value = Arithmetic(op.substr(4), Evaluate(*node.args[0]), Uints({1}));
            Store(*node.args[0], value);
            return value;
        }
        if (op.starts_with("unary")) return Single(op[5], Evaluate(*node.args[0]));
        if (op.starts_with("call ")) return Call(op.substr(5), node);
        const Value right = Evaluate(*node.args[1]), left = Evaluate(*node.args[0]);
        if (op.size() > 1 && op.back() == '=' && op != "==" && op != "!=" && op != "<=" && op != ">=") {
            const Value value = Arithmetic(op.substr(0, op.size() - 1), left, right);
            Store(*node.args[0], value);
            return value;
        }
        return Arithmetic(op, left, right);
    }

    static Value Single(char op, Value value) {
        for (int i = 0; i < value.size; ++i) {
            uint32_t& bits = value.bits[size_t(i)];
            if (op == '-') bits = value.kind == 'f' ? bits ^ 0x80000000u : 0u - bits;
            if (op == '~') bits = ~bits;
            if (op == '!') bits = !bits;
        }
        return value;
    }
    Value Arithmetic(const std::string& op, const Value& left, const Value& right) {
        const int size = std::max(left.size, right.size);
        if (op == "==" || op == "!=") {
            bool same = true;
            for (int i = 0; i < size; ++i) same &= left.kind == 'f' ? left.F(i) == right.F(i) : left.bits[size_t(i)] == right.bits[size_t(i)];
            return {'b', 1, {same == (op == "==")}};
        }
        const bool compares = op == "<" || op == ">" || op == "<=" || op == ">=";
        Value out{compares ? 'b' : left.kind, compares ? 1 : size, {}};
        for (int i = 0; i < out.size; ++i) {
            const int l = left.size == 1 ? 0 : i, r = right.size == 1 ? 0 : i;
            uint32_t& bits = out.bits[size_t(i)];
            if (left.kind == 'f') {
                const float a = left.F(l), b = right.F(r);
                bits = compares ? uint32_t(op == "<" ? a < b : op == ">" ? a > b : op == "<=" ? a <= b : a >= b)
                                : std::bit_cast<uint32_t>(op == "+" ? a + b : op == "-" ? a - b : op == "*" ? a * b : a / b);
                continue;
            }
            const uint32_t a = left.bits[size_t(l)], b = right.bits[size_t(r)];
            const bool is_signed = left.kind == 'i';
            if (compares) {
                const int64_t x = is_signed ? int64_t(int32_t(a)) : int64_t(a), y = is_signed ? int64_t(int32_t(b)) : int64_t(b);
                bits = op == "<" ? x < y : op == ">" ? x > y : op == "<=" ? x <= y : x >= y;
            } else if (op == "+") {
                bits = a + b;
            } else if (op == "-") {
                bits = a - b;
            } else if (op == "*") {
                bits = a * b;
            } else if (op == "/" || op == "%") {
                if (!b) throw Error("a division by zero");
                const int64_t x = is_signed ? int64_t(int32_t(a)) : int64_t(a), y = is_signed ? int64_t(int32_t(b)) : int64_t(b);
                bits = uint32_t(op == "/" ? x / y : x % y);
            } else if (op == "<<" || op == ">>") {
                outcome_.bad_shift |= b > 31;
                bits = op == "<<" ? a << (b & 31) : is_signed ? uint32_t(int32_t(a) >> (b & 31)) : a >> (b & 31);
            } else if (op == "&") {
                bits = a & b;
            } else if (op == "|") {
                bits = a | b;
            } else if (op == "^") {
                bits = a ^ b;
            } else {
                throw Error("unknown operator " + op);
            }
        }
        return out;
    }

    Value Call(const std::string& name, const Node& node) {
        if (name == "texture" || name == "textureLod" || name == "texelFetch") {
            const Value at = Evaluate(*node.args[1]);
            const std::string& sampler_name = names_[size_t(node.args[0]->slot)];
            if (sampler_name == "tsr_ring") {
                const size_t word = size_t(at.bits[1]) << 12 | at.bits[0];
                return Uints({word < ring.size() ? ring[word] : 0u, 0u, 0u, 1u});
            }
            ++outcome_.samples;
            return sampler(sampler_name, at);
        }
        std::vector<Value> args;
        for (const NodePtr& arg : node.args) args.push_back(Evaluate(*arg));
        if (const auto user = functions_.find(name); user != functions_.end()) {
            for (size_t i = 0; i < args.size(); ++i) {
                variables_[size_t(user->second.parameters.at(i))].value = args[i];
                variables_[size_t(user->second.parameters.at(i))].written = true;
            }
            const Flow flow = Execute(*user->second.body);
            if (flow == Flow::Endless || flow == Flow::Discard) pending_ = flow;
            return returned_;
        }
        Value type;
        if (TypeOf(name, type)) return Construct(type, args);
        return Builtin(name, args);
    }

    static uint32_t Convert(char from, char to, uint32_t bits) {
        if (from == to) return bits;
        if (from == 'f') {
            const float value = std::bit_cast<float>(bits);
            if (to == 'b') return value != 0.0f;
            const double whole = std::isnan(value) ? 0.0 : std::trunc(double(value));
            return to == 'u' ? uint32_t(std::clamp(whole, 0.0, 4294967295.0)) : uint32_t(int32_t(std::clamp(whole, -2147483648.0, 2147483647.0)));
        }
        if (to == 'f') return std::bit_cast<uint32_t>(from == 'i' ? float(int32_t(bits)) : float(bits));
        return to == 'b' ? bits != 0 : bits;
    }
    static Value Construct(Value type, const std::vector<Value>& args) {
        size_t filled = 0;
        for (const Value& arg : args) {
            for (int i = 0; i < arg.size && filled < size_t(type.size); ++i) type.bits[filled++] = Convert(arg.kind, type.kind, arg.bits[size_t(i)]);
        }
        if (args.size() == 1 && args[0].size == 1) {
            for (; filled < size_t(type.size); ++filled) type.bits[filled] = type.bits[0];
        }
        if (filled < size_t(type.size)) throw Error("a constructor with too few values");
        return type;
    }
    static Value Builtin(const std::string& name, const std::vector<Value>& args) {
        Value out = args.at(0);
        const auto recast = [&](char kind) {
            out.kind = kind;
            return out;
        };
        if (name == "uintBitsToFloat" || name == "intBitsToFloat") return recast('f');
        if (name == "floatBitsToUint") return recast('u');
        if (name == "floatBitsToInt") return recast('i');
        if (name == "isnan" || name == "isinf") return {'b', 1, {name == "isnan" ? std::isnan(out.F()) : std::isinf(out.F())}};
        static const std::map<std::string, float (*)(float)> singles{
            {"abs", [](float x) { return std::fabs(x); }}, {"floor", [](float x) { return std::floor(x); }}, {"ceil", [](float x) { return std::ceil(x); }},
            {"fract", [](float x) { return x - std::floor(x); }}, {"sqrt", [](float x) { return std::sqrt(x); }}, {"trunc", [](float x) { return std::trunc(x); }},
            {"inversesqrt", [](float x) { return 1.0f / std::sqrt(x); }}, {"exp2", [](float x) { return std::exp2(x); }}, {"log2", [](float x) { return std::log2(x); }},
            {"sin", [](float x) { return std::sin(x); }}, {"cos", [](float x) { return std::cos(x); }}, {"round", [](float x) { return std::nearbyint(x); }},
            {"roundEven", [](float x) { return std::nearbyint(x); }}};
        const auto part = [&](size_t arg, int i) { return args.at(arg).size == 1 ? 0 : i; };
        for (int i = 0; i < out.size; ++i) {
            uint32_t& bits = out.bits[size_t(i)];
            if (const auto single = singles.find(name); single != singles.end() && out.kind == 'f') {
                bits = std::bit_cast<uint32_t>(single->second(args[0].F(i)));
                continue;
            }
            const auto ordered = [&](auto a, auto b, bool smaller) { return smaller ? (b < a ? b : a) : (a < b ? b : a); };
            const auto pick = [&](uint32_t a, uint32_t b, bool smaller) {
                if (out.kind == 'f') return std::bit_cast<uint32_t>(ordered(std::bit_cast<float>(a), std::bit_cast<float>(b), smaller));
                return out.kind == 'i' ? uint32_t(ordered(int32_t(a), int32_t(b), smaller)) : ordered(a, b, smaller);
            };
            if (name == "min" || name == "max") {
                bits = pick(bits, args.at(1).bits[size_t(part(1, i))], name == "min");
            } else if (name == "clamp") {
                bits = pick(pick(bits, args.at(1).bits[size_t(part(1, i))], false), args.at(2).bits[size_t(part(2, i))], true);
            } else if (name == "pow") {
                bits = std::bit_cast<uint32_t>(std::pow(args[0].F(i), args.at(1).F(part(1, i))));
            } else if (name == "mix") {
                const float a = args[0].F(i), b = args.at(1).F(i), t = args.at(2).F(part(2, i));
                bits = std::bit_cast<uint32_t>(a * (1 - t) + b * t);
            } else {
                throw Error("unknown function " + name);
            }
        }
        return out;
    }

    std::vector<Token> tokens_;
    size_t at_ = 0;
    std::map<std::string, int> scope_;
    std::vector<std::string> names_;
    std::vector<Variable> variables_;
    std::vector<int> outputs_;
    std::vector<std::pair<int, NodePtr>> constants_;
    std::map<std::string, Function> functions_;
    Value returned_{};
    Flow pending_ = Flow::Next; ///< what a called function asked of its caller
    Outcome outcome_{};
};

} // namespace glsl
