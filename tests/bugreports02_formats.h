// Report 13S-V7K86M: the numbers a guest shader reads from each vertex format, computed from the shader and the vertex
// input the renderer gave the simulated driver, beside the ones the PS4's fetch defines. Part of bugreports02_tests.cpp.
#pragma once

#include "bugreports02_spirv.h"

#ifndef TSR_GLSLANG
#error "the tests need the GLSL compiler the build uses"
#endif

using spirv::Vec4;
using AmdGpu::DataFormat;
using AmdGpu::NumberClass;
using AmdGpu::NumberConversion;
using AmdGpu::NumberFormat;

// The formats of a V#, as the PS4 numbers them.
enum : u32 { k8 = 1, k16 = 2, k8_8 = 3, k32 = 4, k16_16 = 5, k10_11_11 = 6, k2_10_10_10 = 9, k8x4 = 10, k32x2 = 11, k16x4 = 12, k32x3 = 13, k32x4 = 14 };
enum : u32 { kUnorm = 0, kSnorm = 1, kUscaled = 2, kSscaled = 3, kUint = 4, kSint = 5, kSnormNz = 6, kFloat = 7 };
constexpr const char* kNumberNames[] = {"Unorm", "Snorm", "Uscaled", "Sscaled", "Uint", "Sint", "SnormNz", "Float"};

struct GuestFormat {
    u32 data = k32x4, number = kFloat;
    bool operator==(const GuestFormat&) const = default;
};
std::vector<u32> ComponentBits(u32 data_format) {
    switch (data_format) {
    case k8: return {8};
    case k16: return {16};
    case k8_8: return {8, 8};
    case k32: return {32};
    case k16_16: return {16, 16};
    case k10_11_11: return {11, 11, 10};
    case k2_10_10_10: return {10, 10, 10, 2};
    case k8x4: return {8, 8, 8, 8};
    case k32x2: return {32, 32};
    case k16x4: return {16, 16, 16, 16};
    case k32x3: return {32, 32, 32};
    default: return {32, 32, 32, 32};
    }
}
u32 ElementBytes(GuestFormat format) {
    u32 bits = 0;
    for (const u32 width : ComponentBits(format.data)) {
        bits += width;
    }
    return bits / 8;
}
std::string NameOf(GuestFormat format) {
    std::string name;
    for (const u32 width : ComponentBits(format.data)) {
        name += fmt::format("{}{}", name.empty() ? "" : "_", width);
    }
    return name + " " + kNumberNames[format.number];
}
/// Every vertex format the renderer accepts from a V#.
std::vector<GuestFormat> EveryVertexFormat() {
    std::vector<GuestFormat> formats;
    for (const u32 data : {k8, k16, k8_8, k32, k16_16, k10_11_11, k2_10_10_10, k8x4, k32x2, k16x4, k32x3, k32x4}) {
        for (u32 number = kUnorm; number <= kFloat; ++number) {
            auto sharp = Vsharp(data, number);
            Checks::CheckVertexBuffer(sharp, 0xF0, 0);
            if (sharp) {
                formats.push_back({data, number});
            }
        }
    }
    Checks::Reset();
    return formats;
}

// ---------------------------------------------------------------- numbers ---

u32 BitsOf(float value) { return std::bit_cast<u32>(value); }
float FloatOf(u32 bits) { return std::bit_cast<float>(bits); }
u32 RawComponent(const std::vector<u32>& widths, const u8* element, u32 component) {
    u32 at = 0;
    for (u32 i = 0; i < component; ++i) {
        at += widths[i];
    }
    u64 word = 0;
    std::memcpy(&word, element + at / 8, std::min<size_t>(5, (at % 8 + widths[component] + 7) / 8));
    return u32((word >> (at % 8)) & ((u64{1} << widths[component]) - 1));
}
s32 Signed(u32 raw, u32 width) { return s32(raw << (32 - width)) >> (32 - width); }
// Floats of 16, 11 and 10 bits: a five bit exponent, and a sign only with 16.
float SmallFloat(u32 raw, u32 width) {
    const u32 mantissa_bits = width == 16 ? 10 : width - 5;
    const u32 mantissa = raw & ((1u << mantissa_bits) - 1), exponent = (raw >> mantissa_bits) & 31;
    const float sign = width == 16 && raw >> 15 ? -1.0f : 1.0f;
    if (exponent == 31) {
        return mantissa ? std::numeric_limits<float>::quiet_NaN() : sign * std::numeric_limits<float>::infinity();
    }
    return sign * std::ldexp(exponent ? 1.0f + std::ldexp(float(mantissa), -int(mantissa_bits)) : std::ldexp(float(mantissa), 1 - int(mantissa_bits)),
                             int(exponent) - 15);
}
/// What the PS4's fetch gives the shader for one component: the bits of a float, or an integer.
u32 Meaning(u32 number, u32 raw, u32 width) {
    const double most = std::ldexp(1.0, int(width)) - 1, most_signed = std::ldexp(1.0, int(width) - 1) - 1;
    switch (number) {
    case kUnorm: return BitsOf(float(raw / most));
    case kSnorm: return BitsOf(float(std::max(Signed(raw, width) / most_signed, -1.0)));
    case kUscaled: return BitsOf(float(raw));
    case kSscaled: return BitsOf(float(Signed(raw, width)));
    case kSint: return u32(Signed(raw, width));
    case kSnormNz: return BitsOf(float((2.0 * Signed(raw, width) + 1) / most));
    case kFloat: return width == 32 || width == 8 ? raw : BitsOf(SmallFloat(raw, width));
    default: return raw;
    }
}
/// The components the format has; the others come from the V#'s constant selectors.
std::vector<u32> Meaning(GuestFormat format, const u8* element) {
    std::vector<u32> values;
    const auto widths = ComponentBits(format.data);
    for (u32 i = 0; i < widths.size(); ++i) {
        values.push_back(Meaning(format.number, RawComponent(widths, element, i), widths[i]));
    }
    return values;
}
bool IsIntegerNumber(GuestFormat format) { return format.number == kUint || format.number == kSint || (format.data == k8 && format.number == kFloat); }
/// Integers and unconverted floats to the bit, converted ones to the rounding of one operation.
bool SameNumber(GuestFormat format, u32 received, u32 expected) {
    const float a = FloatOf(received), b = FloatOf(expected);
    if (received == expected || (!IsIntegerNumber(format) && std::isnan(a) && std::isnan(b))) {
        return true;
    }
    const bool divided = format.number == kUnorm || format.number == kSnorm || format.number == kSnormNz;
    return divided && std::fabs(a - b) <= std::fabs(b) * 2.4e-7f;
}

// What the host's fixed function input makes of the bytes: the counterpart of Meaning on the other side of the renderer.
struct HostFormat {
    std::vector<u32> widths;
    u32 number; // kUnorm, kSnorm, kUint, kSint or kFloat
};
HostFormat HostOf(u32 vk_format) {
    switch (vk_format) {
#define HOST(name, count, bits)                                                                                                             \
    case VK_FORMAT_##name##_UNORM: return {std::vector<u32>(count, bits), kUnorm};                                                          \
    case VK_FORMAT_##name##_SNORM: return {std::vector<u32>(count, bits), kSnorm};                                                          \
    case VK_FORMAT_##name##_UINT: return {std::vector<u32>(count, bits), kUint};                                                            \
    case VK_FORMAT_##name##_SINT: return {std::vector<u32>(count, bits), kSint};
#define HOST_WIDE(name, count)                                                                                                              \
    case VK_FORMAT_##name##_UINT: return {std::vector<u32>(count, 32), kUint};                                                              \
    case VK_FORMAT_##name##_SINT: return {std::vector<u32>(count, 32), kSint};                                                              \
    case VK_FORMAT_##name##_SFLOAT: return {std::vector<u32>(count, 32), kFloat};
        HOST(R8, 1, 8) HOST(R8G8, 2, 8) HOST(R8G8B8A8, 4, 8) HOST(R16, 1, 16) HOST(R16G16, 2, 16) HOST(R16G16B16A16, 4, 16)
        HOST_WIDE(R32, 1) HOST_WIDE(R32G32, 2) HOST_WIDE(R32G32B32, 3) HOST_WIDE(R32G32B32A32, 4)
#undef HOST
#undef HOST_WIDE
    case VK_FORMAT_R16_SFLOAT: return {{16}, kFloat};
    case VK_FORMAT_R16G16_SFLOAT: return {{16, 16}, kFloat};
    case VK_FORMAT_R16G16B16A16_SFLOAT: return {{16, 16, 16, 16}, kFloat};
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32: return {{11, 11, 10}, kFloat};
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return {{10, 10, 10, 2}, kUnorm};
    case VK_FORMAT_A2B10G10R10_SNORM_PACK32: return {{10, 10, 10, 2}, kSnorm};
    case VK_FORMAT_A2B10G10R10_UINT_PACK32: return {{10, 10, 10, 2}, kUint};
    case VK_FORMAT_A2B10G10R10_SINT_PACK32: return {{10, 10, 10, 2}, kSint};
    default: throw std::runtime_error(fmt::format("the vertex format {} is not known here", vk_format));
    }
}
HostFormat HostOf(const GlAttribute& attribute) {
    const auto number = [&](u32 normalized, u32 integer) {
        if (attribute.integer) {
            return integer;
        }
        return attribute.normalized ? normalized : throw std::runtime_error("OpenGL converts integers itself, which no guest format asks for");
    };
    const auto widths = [&](u32 bits) { return std::vector<u32>(size_t(attribute.size), bits); };
    switch (attribute.type) {
    case GL_UNSIGNED_BYTE: return {widths(8), number(kUnorm, kUint)};
    case GL_BYTE: return {widths(8), number(kSnorm, kSint)};
    case GL_UNSIGNED_SHORT: return {widths(16), number(kUnorm, kUint)};
    case GL_SHORT: return {widths(16), number(kSnorm, kSint)};
    case GL_UNSIGNED_INT: return {widths(32), number(kUnorm, kUint)};
    case GL_INT: return {widths(32), number(kSnorm, kSint)};
    case GL_HALF_FLOAT: return {widths(16), kFloat};
    case GL_FLOAT: return {widths(32), kFloat};
    case GL_UNSIGNED_INT_2_10_10_10_REV: return {{10, 10, 10, 2}, number(kUnorm, kUint)};
    case GL_INT_2_10_10_10_REV: return {{10, 10, 10, 2}, number(kSnorm, kSint)};
    default: throw std::runtime_error(fmt::format("the OpenGL vertex type {:#x} is not known here", attribute.type));
    }
}
spirv::Input Fetched(const HostFormat& host, std::span<const u8> element, bool null = false) {
    const bool integer = host.number == kUint || host.number == kSint;
    spirv::Input input{.type = host.number == kUint ? 'u' : host.number == kSint ? 'i' : 'f'};
    if (null) {
        return input;
    }
    input.bits[3] = integer ? 1 : BitsOf(1.0f);
    for (u32 i = 0; i < host.widths.size(); ++i) {
        input.bits[i] = Meaning(host.number, RawComponent(host.widths, element.data(), i), host.widths[i]);
    }
    return input;
}

// --------------------------------------------------------------- the draws ---

/// The vertex stage's parameter `input` (all but the position) at each vertex, and what identifies the shader.
struct Shown {
    std::vector<Vec4> values{};
    std::vector<std::string> mismatches{};
    u64 shader = 0, pipeline = 0;
    const char* backend = "";
    bool dropped = false; // the attribute is not in the draw
};
/// OpenGL sets these up nowhere: it has no integer 10_10_10_2 attribute, and OpenGL ES no 11_11_10 one.
bool OpenGlHas(GuestFormat format) { return format.data != k10_11_11 && (format.data != k2_10_10_10 || format.number == kUnorm || format.number == kSnorm); }
bool HasFormat(const Shown& shown, GuestFormat format) { return shown.backend[0] == 'V' || OpenGlHas(format); }
Shown Show(const RecordedDraw& draw, u32 input) {
    Shown shown{.shader = draw.vertex_module, .pipeline = draw.pipeline, .backend = "Vulkan"};
    REQUIRE(draw.vertex_code);
    spirv::Shader shader(*draw.vertex_code);
    for (u32 vertex = 0; vertex < draw.count; ++vertex) {
        std::map<u32, spirv::Input> inputs;
        for (const auto& stream : draw.streams) {
            REQUIRE(!stream.elements.empty());
            const auto& element = stream.elements[stream.per_instance ? 0 : vertex];
            inputs[stream.location] = Fetched(HostOf(stream.format), element, stream.null);
        }
        const auto out = shader.Run(inputs, vertex);
        REQUIRE(out.parameters.contains(input - 1));
        shown.values.push_back(out.parameters.at(input - 1));
        shown.mismatches.insert(shown.mismatches.end(), out.mismatches.begin(), out.mismatches.end());
    }
    return shown;
}

/// The renderer's GLSL as SPIR-V, by the compiler the build itself uses.
const std::vector<u32>& CompileGlsl(const std::string& source) {
    static std::map<std::string, std::vector<u32>> compiled;
    const auto [entry, added] = compiled.try_emplace(source);
    if (!added) {
        return entry->second;
    }
    std::string text = source;
    if (const size_t es = text.find("#version 300 es"); es != std::string::npos) {
        text.replace(es, 15, "#version 310 es"); // SPIR-V starts at 3.10, which takes every 3.00 shader
    }
    const fixture::TempFolder folder;
    const fs::path glsl = folder.path() / "stage.vert", binary = folder.path() / "stage.spv", log = folder.path() / "log.txt";
    std::ofstream(glsl, std::ios::binary) << text;
    std::string command = fmt::format("\"{}\" -G --aml --amb -S vert -o \"{}\" \"{}\" > \"{}\" 2>&1", TSR_GLSLANG, binary.string(), glsl.string(), log.string());
#ifdef _WIN32
    command = "\"" + command + "\"";
#endif
    std::fflush(stdout);
    if (std::system(command.c_str()) != 0) {
        std::ifstream why(log);
        throw std::runtime_error("the emitted GLSL does not compile: " + std::string(std::istreambuf_iterator<char>(why), {}) + "\n" + text);
    }
    std::ifstream file(binary, std::ios::binary);
    const std::string bytes(std::istreambuf_iterator<char>(file), {});
    entry->second.resize(bytes.size() / 4);
    std::memcpy(entry->second.data(), bytes.data(), entry->second.size() * 4);
    return entry->second;
}
Shown Show(const GlDraw& draw, u32 input) {
    Shown shown{.shader = draw.program, .pipeline = draw.program, .backend = draw.vertex_source.find("300 es") != std::string::npos ? "OpenGL ES" : "OpenGL"};
    spirv::Shader shader(CompileGlsl(draw.vertex_source));
    const std::string name = fmt::format("tsr_p{}", input - 1);
    shown.dropped = !draw.attributes.contains(input);
    for (GLsizei vertex = 0; vertex < draw.count; ++vertex) {
        std::map<u32, spirv::Input> inputs;
        for (const auto& [location, attribute] : draw.attributes) {
            inputs[location] = Fetched(HostOf(attribute), attribute.elements.at(attribute.divisor ? 0 : size_t(vertex)));
        }
        const auto out = shader.Run(inputs, u32(vertex));
        REQUIRE(out.named.contains(name));
        shown.values.push_back(out.named.at(name));
        shown.mismatches.insert(shown.mismatches.end(), out.mismatches.begin(), out.mismatches.end());
    }
    return shown;
}

// The raw components of the reference vectors: zero, one, the largest, the sign bit, the largest positive, a small number;
// then others in the second set. Floats: fractions, a subnormal, infinities, NaN, the largest, minus zero.
u32 Sample(GuestFormat format, u32 width, u32 vertex, u32 set) {
    if (format.number == kFloat && width == 32) {
        constexpr u32 values[2][6] = {{0, 0x3F800000, 0xC0200000, 0x00000001, 0x7F800000, 0x7FC00001}, {0x7F7FFFFF, 0x80000000, 0x3DCCCCCD, 0x47F12065, 0xFF800000, 0x80000001}};
        return values[set % 2][vertex % 6];
    }
    if (format.number == kFloat && width == 16) {
        constexpr u32 values[2][6] = {{0, 0x3C00, 0xC100, 0x0001, 0x7C00, 0x7E01}, {0x7BFF, 0x8000, 0x2E66, 0x5640, 0xFC00, 0x83FF}};
        return values[set % 2][vertex % 6];
    }
    const u32 most = u32((u64{1} << width) - 1), sign = 1u << (width - 1);
    const u32 values[2][6] = {{0, 1, most, sign, sign - 1, 5 & most}, {most - 1, sign + 1, (most / 3) * 2, most / 3, 0x01000001 & most, 0xFEDCBA97 & most}};
    return values[set % 2][vertex % 6];
}
/// Guest memory with `value(width, vertex, component)` in this format.
template <typename Raw> u8* Pack(GuestFormat format, const Raw& value) {
    const auto widths = ComponentBits(format.data);
    const u32 size = ElementBytes(format);
    u8* const memory = GuestMemory::Take<u8>(u64(size) * Scene::kVertices);
    for (u32 vertex = 0; vertex < Scene::kVertices; ++vertex) {
        u32 at = 0;
        for (u32 i = 0; i < widths.size(); ++i) {
            const u64 raw = u64(value(widths[i], vertex, i)) << (at % 8);
            for (u32 byte = 0; byte < (at % 8 + widths[i] + 7) / 8; ++byte) {
                memory[vertex * size + at / 8 + byte] |= u8(raw >> (byte * 8));
            }
            at += widths[i];
        }
    }
    return memory;
}
/// Guest memory with the reference vectors in this format.
u8* Samples(GuestFormat format, u32 set = 0) {
    return Pack(format, [&](u32 width, u32 vertex, u32 component) { return Sample(format, width, vertex + component, set); });
}
using Selectors = std::array<u32, 4>; // of a V#: 0, 1, or 4 to 7 for its components
Selectors UsualSelectors(GuestFormat format) {
    const size_t components = ComponentBits(format.data).size();
    return {4, components > 1 ? 5u : 0, components > 2 ? 6u : 0, components > 3 ? 7u : 1};
}
void Select(AmdGpu::Buffer& sharp, const Selectors& select) {
    sharp.dst_sel_x = select[0], sharp.dst_sel_y = select[1], sharp.dst_sel_z = select[2], sharp.dst_sel_w = select[3];
}
/// The V# the game would make: constants where the format has no component.
AmdGpu::Buffer StreamOf(GuestFormat format, const void* data) {
    auto sharp = Sharp(data, format.data, format.number, ElementBytes(format), Scene::kVertices);
    Select(sharp, UsualSelectors(format));
    return sharp;
}
/// What a failure has to name beside the numbers.
std::string g_store = "no store of an earlier session"; // the state of the pipeline store
u64 g_restored_until = 0;                               // the last handle the warm-up made
std::string Explain(const Shown& shown, GuestFormat format, const Selectors& select) {
    const auto sharp = Vsharp(format.data, format.number);
    const auto& build = Common::ElfInfo::Instance();
    const bool vulkan = shown.backend[0] == 'V';
#ifdef _WIN32
    const char* platform = "Windows";
#else
    const char* platform = "Linux";
#endif
    return fmt::format("{}, {} {}, backend {}, GPU {}, format {} (data_format {}, num_format {}), remapped to num_format {}, class {}, conversion {}, "
                       "specialization {}/{}/{}{}{}{}, shader {:016x}, pipeline {:x} {}, cache: {}",
                       platform, build.GameSerial(), build.AppVer(), shown.backend, vulkan ? driver.gpu.name : "none", NameOf(format), format.data, format.number,
                       u32(sharp.GetNumberFmt()), u32(AmdGpu::GetNumberClass(sharp.GetNumberFmt())), u32(sharp.GetNumberConversion()),
                       u32(AmdGpu::GetNumberClass(sharp.GetNumberFmt())), u32(sharp.GetNumberConversion()), select[0], select[1], select[2], select[3], shown.shader,
                       shown.pipeline, vulkan && shown.pipeline <= g_restored_until ? "from the store" : "of this session", g_store);
}
/// The first vertex and component whose number is not the PS4's; empty when all are right.
std::string WrongNumber(const Shown& shown, GuestFormat format, const u8* data, const Selectors& select) {
    if (!shown.mismatches.empty()) {
        return Explain(shown, format, select) + "; " + shown.mismatches[0];
    }
    if (!HasFormat(shown, format)) {
        return shown.dropped ? "" : Explain(shown, format, select) + "; it is set up as another format and has to be dropped";
    }
    for (u32 vertex = 0; vertex < shown.values.size(); ++vertex) {
        const auto components = Meaning(format, data + vertex * ElementBytes(format));
        for (u32 i = 0; i < 4; ++i) {
            const bool constant = select[i] < 4;
            const u32 right = constant ? BitsOf(float(select[i])) : components.at(select[i] - 4);
            const u32 received = shown.values[vertex][i];
            if (constant ? received != right : !SameNumber(format, received, right)) {
                return fmt::format("{}; vertex {} component {}: received {:08x} ({:g}), expected {:08x} ({:g})", Explain(shown, format, select), vertex, i, received,
                                   FloatOf(received), right, FloatOf(right));
            }
        }
    }
    return {};
}
constexpr char kNumbersRight[] = "the shader reads the PS4's numbers";
void CheckNumbers(const Shown& shown, GuestFormat format, const u8* data, const Selectors& select) {
    const std::string wrong = WrongNumber(shown, format, data, select);
    IS(wrong.empty(), wrong.empty() ? kNumbersRight : kNumbersRight + (": " + wrong));
}
template <typename Recorded> void CheckNumbers(const Recorded& draw, u32 input, GuestFormat format, const u8* data) {
    CheckNumbers(Show(draw, input), format, data, UsualSelectors(format));
}

/// A scene whose stream 1 takes any format, all through one guest shader.
struct FormatScene : Scene {
    explicit FormatScene(u64 id = 1, u32 inputs = 2) : Scene(id, std::vector<FetchInput>(inputs)) { count = kVertices; }
    const u8* Use(GuestFormat format, u32 input = 1, u32 set = 0) {
        const u8* data = Samples(format, set);
        table[input] = StreamOf(format, data);
        return data;
    }
};
/// Draws the formats in turn through one guest shader and checks what it reads each time.
template <typename Game> std::vector<Shown> DrawInTurn(Game& game, FormatScene& scene, const std::vector<GuestFormat>& formats, u32 set = 0) {
    std::vector<Shown> all;
    for (const GuestFormat format : formats) {
        const u8* data = scene.Use(format, 1, set);
        const auto draws = game.Draw(scene);
        REQUIRE(draws.size() == 1);
        all.push_back(Show(draws[0], 1));
        CheckNumbers(all.back(), format, data, UsualSelectors(format));
    }
    return all;
}
/// One game after another on every way a draw can take: dynamic and static vertex inputs, OpenGL, and the OpenGL ES that
/// ANGLE runs on Direct3D 11.
template <typename Run> void OnEveryBackend(const Run& run) {
    const auto on = [&](auto&& game) {
        run(game);
        NoMisuse();
    };
    GuestMemory::Clear();
    on(VulkanGame(kRx6600));
    GuestMemory::Clear();
    on(VulkanGame(kRx580));
    GuestMemory::Clear();
    on(GlGame(false));
    GuestMemory::Clear();
    on(GlGame(true));
}
size_t Different(const std::vector<Shown>& shown) {
    std::set<u64> shaders;
    for (const auto& one : shown) {
        shaders.insert(one.shader);
    }
    return shaders.size();
}

constexpr GuestFormat kFloats{k32x4, kFloat}, kUscaled16{k16x4, kUscaled}, kUint16{k16x4, kUint}, kSscaled16{k16x4, kSscaled}, kSint16{k16x4, kSint},
    kSnormNz16{k16x4, kSnormNz}, kSnormNz8{k8x4, kSnormNz}, kUnorm32{k32x4, kUnorm}, kFloat8{k8, kFloat}, kUscaled8{k8, kUscaled};
/// One format for each piece of code a four component fetch can need.
const std::vector<GuestFormat> kEveryConversion{kFloats, kUint16, kUscaled16, kSint16, kSscaled16, kSnormNz16, kSnormNz8, kUnorm32};
/// Pairs with one NumberClass and one swizzle that need different code: they had one shader before.
constexpr std::pair<GuestFormat, GuestFormat> kOnceShared[] = {
    {kFloat8, kUscaled8},      {kUint16, kUscaled16},         {{k32x4, kUint}, kUnorm32},     {kUscaled16, kUnorm32},     {kSint16, kSscaled16},
    {kSint16, kSnormNz16},     {{k8x4, kSint}, kSnormNz8},    {kSnormNz8, kSnormNz16},        {kSnormNz16, kSscaled16},
};

// ----------------------------------------------- the defect and its variations ---

void SharedByMistake() {
    OnEveryBackend([](auto& game) {
        u64 id = 0;
        for (const auto& [one, other] : kOnceShared) {
            for (const auto& [first, second] : {std::pair{one, other}, std::pair{other, one}}) {
                FormatScene scene(++id); // a guest shader the session has not seen
                const auto shown = DrawInTurn(game, scene, {first, second});
                CHECK(shown[0].shader != shown[1].shader);
            }
        }
    });
}
template <u32... order> void FloatAndUscaled() {
    OnEveryBackend([](auto& game) {
        u64 id = 0;
        for (const auto& [floats, uscaled] : {std::pair{kFloats, kUscaled16}, std::pair{kFloat8, kUscaled8}}) {
            FormatScene scene(++id);
            const auto shown = DrawInTurn(game, scene, {(order ? uscaled : floats)...});
            CHECK_IS(Different(shown), 2);
            if (shown.size() == 3) {
                CHECK(shown[0].shader == shown[2].shader && shown[0].pipeline == shown[2].pipeline); // reused, and still right
            }
        }
    });
}
void DifferentConversions() {
    OnEveryBackend([](auto& game) {
        FormatScene scene;
        CHECK_IS(Different(DrawInTurn(game, scene, kEveryConversion)), kEveryConversion.size());
        CHECK_IS(Different(DrawInTurn(game, scene, kEveryConversion, 1)), kEveryConversion.size());
    });
}
void EquivalentConversions() {
    const std::vector<GuestFormat> plain{{k8x4, kUnorm}, {k8x4, kSnorm}, {k16x4, kUnorm}, {k16x4, kSnorm}, {k16x4, kFloat}, kFloats, {k2_10_10_10, kUnorm}};
    const std::vector<GuestFormat> uscaled{{k8x4, kUscaled}, kUscaled16, {k2_10_10_10, kUscaled}}, sscaled{{k8x4, kSscaled}, kSscaled16};
    OnEveryBackend([&](auto& game) {
        FormatScene scene;
        for (const auto& formats : {plain, uscaled, sscaled}) {
            CHECK_IS(Different(DrawInTurn(game, scene, formats)), 1);
        }
    });
}
/// Inputs 1 to 3 with these formats in one draw.
template <typename Game> Shown DrawTogether(Game& game, FormatScene& scene, const std::array<GuestFormat, 3>& formats, u32 set = 0) {
    std::array<const u8*, 3> data;
    for (u32 i = 0; i < 3; ++i) {
        data[i] = scene.Use(formats[i], i + 1, set);
    }
    const auto draws = game.Draw(scene);
    REQUIRE(draws.size() == 1);
    for (u32 i = 0; i < 3; ++i) {
        CheckNumbers(draws[0], i + 1, formats[i], data[i]);
    }
    return Show(draws[0], 1);
}
void OneAttributeChanged() {
    OnEveryBackend([](auto& game) {
        FormatScene scene(1, 4);
        for (u32 changed = 0; changed < 3; ++changed) {
            std::array<GuestFormat, 3> formats{kUint16, kUint16, kUint16};
            const u64 before = DrawTogether(game, scene, formats).shader;
            formats[changed] = kUscaled16;
            CHECK(DrawTogether(game, scene, formats).shader != before);
            formats[changed] = kUint16;
            CHECK(DrawTogether(game, scene, formats).shader == before);
        }
    });
}
void ManyAttributes() {
    OnEveryBackend([](auto& game) {
        FormatScene scene(1, 4);
        std::vector<Shown> shown;
        for (size_t i = 0; i < kEveryConversion.size(); ++i) {
            const auto at = [&](size_t offset) { return kEveryConversion[(i + offset) % kEveryConversion.size()]; };
            shown.push_back(DrawTogether(game, scene, {at(0), at(1), at(2)}, u32(i)));
        }
        CHECK_IS(Different(shown), kEveryConversion.size());
    });
}

// ----------------------------------------------------------- numeric meaning ---

template <typename Chosen> std::vector<GuestFormat> FormatsWhere(const Chosen& chosen) {
    auto formats = EveryVertexFormat();
    std::erase_if(formats, [&](GuestFormat format) { return !chosen(format); });
    REQUIRE(!formats.empty());
    return formats;
}
void DrawEach(const std::vector<GuestFormat>& formats) {
    OnEveryBackend([&](auto& game) {
        FormatScene scene;
        DrawInTurn(game, scene, formats, 0);
        DrawInTurn(game, scene, formats, 1);
    });
}
template <u32 number> void Numbers() {
    DrawEach(FormatsWhere([](GuestFormat format) { return format.number == number; }));
}
template <u32 width> void Widths() {
    // In an order that puts the number formats of one layout side by side.
    DrawEach(FormatsWhere([](GuestFormat format) { return std::ranges::all_of(ComponentBits(format.data), [](u32 bits) { return bits == width; }); }));
}
void Packed() {
    DrawEach(FormatsWhere([](GuestFormat format) { return format.data == k10_11_11 || format.data == k2_10_10_10; }));
}
void SpecialConversions() {
    DrawEach(FormatsWhere([](GuestFormat format) { return u32(Vsharp(format.data, format.number).GetNumberConversion()) > 2; }));
}
/// One raw component and the number it must become, written down and not computed.
struct Literal {
    GuestFormat format;
    u32 raw, bits;
};
void CheckLiterals(const std::vector<Literal>& literals) {
    for (const auto& [format, raw, bits] : literals) {
        IS(SameNumber(format, Meaning(format.number, raw, ComponentBits(format.data)[0]), bits), "the reference decoder agrees with " + NameOf(format));
    }
    OnEveryBackend([&](auto& game) {
        FormatScene scene;
        for (const auto& [format, raw, bits] : literals) {
            const u8* data = Pack(format, [&](u32, u32, u32 component) { return component ? 0u : raw; });
            scene.table[1] = StreamOf(format, data);
            const auto draws = game.Draw(scene);
            REQUIRE(draws.size() == 1);
            const auto shown = Show(draws[0], 1);
            IS(HasFormat(shown, format) ? shown.mismatches.empty() && SameNumber(format, shown.values[0][0], bits) : shown.dropped,
               fmt::format("{}; raw {:x}: received {:08x} ({:g}), expected {:08x} ({:g})", Explain(shown, format, UsualSelectors(format)), raw, shown.values[0][0],
                           FloatOf(shown.values[0][0]), bits, FloatOf(bits)));
        }
    });
}
u32 F(double value) { return BitsOf(float(value)); }
void Limits() {
    CheckLiterals({{kUscaled16, 0, F(0)},          {kUscaled16, 0xFFFF, F(65535)},     {kUscaled8, 0xFF, F(255)},            {kSscaled16, 0x7FFF, F(32767)},
                   {kSscaled16, 0x8000, F(-32768)}, {{k8x4, kSscaled}, 0x80, F(-128)},  {{k8x4, kUnorm}, 0xFF, F(1)},          {{k16x4, kUnorm}, 0xFFFF, F(1)},
                   {{k16x4, kSnorm}, 0x7FFF, F(1)}, {{k16x4, kSnorm}, 0x8000, F(-1)},   {{k8x4, kSnorm}, 0x80, F(-1)},         {kSnormNz16, 0x7FFF, F(1)},
                   {kSnormNz16, 0x8000, F(-1)},     {kSnormNz8, 0x7F, F(1)},            {kSnormNz8, 0x80, F(-1)},              {kUnorm32, 0xFFFFFFFF, F(1)},
                   {kUint16, 0xFFFF, 0xFFFF},       {kSint16, 0x8000, 0xFFFF8000},      {{k32x4, kUint}, 0xFFFFFFFF, 0xFFFFFFFF}, {{k32x4, kSint}, 0x80000000, 0x80000000}});
}
void SignedValues() {
    CheckLiterals({{kSscaled16, 0xFFFF, F(-1)},           {kSscaled16, 0xFFFE, F(-2)},        {{k8x4, kSscaled}, 0xFF, F(-1)}, {{k16x4, kSnorm}, 0xFFFF, F(-1.0 / 32767)},
                   {{k8x4, kSnorm}, 0xFF, F(-1.0 / 127)}, {kSnormNz16, 0xFFFF, F(-1.0 / 65535)}, {kSnormNz16, 0, F(1.0 / 65535)},  {kSnormNz8, 0xFF, F(-1.0 / 255)},
                   {kSnormNz8, 0, F(1.0 / 255)},          {kSint16, 0xFFFF, 0xFFFFFFFF},      {{k8x4, kSint}, 0xFE, 0xFFFFFFFE}, {kFloats, 0xBF800000, F(-1)}});
}
void Fractions() {
    CheckLiterals({{kFloats, 0x3DCCCCCD, F(0.1)},                {{k16x4, kFloat}, 0x3800, F(0.5)},          {{k16x4, kFloat}, 0x3555, F(0.333251953125)}, {{k8x4, kUnorm}, 128, F(128 / 255.0)},
                   {{k16x4, kUnorm}, 1, F(1 / 65535.0)},         {{k8x4, kSnorm}, 64, F(64 / 127.0)},        {{k10_11_11, kFloat}, 0x380, F(0.5)},         {{k2_10_10_10, kUnorm}, 341, F(1 / 3.0)},
                   {{k2_10_10_10, kSnorm}, 256, F(256 / 511.0)}, {kSnormNz16, 0x3FFF, F(32767 / 65535.0)}});
}
void Rounding() {
    std::vector<Literal> literals{{kUnorm32, 0x80000000, F(0.5)}, {kUnorm32, 1, F(1 / 4294967295.0)}, {{k32x4, kUint}, 16777217, 16777217}, {{k32x4, kSint}, 0xFEFFFFFF, 0xFEFFFFFF}};
    if (std::ranges::count(EveryVertexFormat(), GuestFormat{k32x4, kUscaled})) { // more digits than a float has
        literals.insert(literals.end(), {{{k32x4, kUscaled}, 16777217, F(16777216)}, {{k32x4, kUscaled}, 16777219, F(16777220)}, {{k32x4, kUscaled}, 0xFFFFFFFF, F(4294967296.0)},
                                         {{k32x4, kSscaled}, 0xFEFFFFFF, F(-16777216)}, {{k32x4, kSscaled}, 0x80000000, F(-2147483648.0)}});
    }
    CheckLiterals(literals);
}
void SpecialFloats() {
    CheckLiterals({{kFloats, 0x7F800000, 0x7F800000},          {kFloats, 0xFF800000, 0xFF800000},          {kFloats, 0x7FC00001, 0x7FC00001}, {kFloats, 0x00000001, 0x00000001},
                   {kFloats, 0x80000000, 0x80000000},          {{k16x4, kFloat}, 0x7C00, 0x7F800000},      {{k16x4, kFloat}, 0xFC00, 0xFF800000}, {{k16x4, kFloat}, 0x7E00, 0x7FC00000},
                   {{k16x4, kFloat}, 0x0001, F(5.9604644775390625e-8)}, {{k16x4, kFloat}, 0x8000, 0x80000000}, {{k10_11_11, kFloat}, 0x7C0, 0x7F800000}, {{k10_11_11, kFloat}, 1, F(9.5367431640625e-7)}});
}
template <typename Game> u64 DrawSelected(Game& game, FormatScene& scene, GuestFormat format, const Selectors& select) {
    const u8* data = scene.Use(format);
    Select(scene.table[1], select);
    const auto draws = game.Draw(scene);
    REQUIRE(draws.size() == 1);
    const auto shown = Show(draws[0], 1);
    CheckNumbers(shown, format, data, select);
    return shown.shader;
}
void Swizzles() {
    OnEveryBackend([](auto& game) {
        FormatScene scene;
        for (const Selectors& select : {Selectors{7, 6, 5, 4}, Selectors{0, 7, 1, 5}, Selectors{4, 4, 4, 1}}) {
            for (const auto format : {kFloats, kUint16, kUscaled16, kSscaled16, kUnorm32}) {
                DrawSelected(game, scene, format, select);
            }
        }
    });
}
void ConstantAttributes() {
    OnEveryBackend([](auto& game) {
        FormatScene scene;
        for (const Selectors& select : {Selectors{0, 0, 0, 1}, Selectors{1, 0, 1, 0}}) {
            for (const auto format : {kUint16, kUscaled16, kFloats, kSscaled16}) {
                DrawSelected(game, scene, format, select); // the memory is there and must not show
            }
        }
    });
}
void AbsentAttributes() {
    // No records: every component is zero but for the constants the V# selects, in any order of the draws.
    const auto selected = [](auto& game, FormatScene& scene, u32 last, GuestFormat format) {
        scene.Use(format);
        scene.table[1].num_records = 0;
        scene.table[1].dst_sel_w = last;
        const auto draws = game.Draw(scene);
        REQUIRE(draws.size() == 1);
        const auto shown = Show(draws[0], 1);
        IS(shown.values[0][3] == (last == 1 ? BitsOf(1.0f) : 0), fmt::format("an absent {} with selector {}: {:08x}", NameOf(format), last, shown.values[0][3]));
    };
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        FormatScene scene;
        for (const u32 last : {7u, 1u, 0u, 1u}) {
            selected(game, scene, last, kFloats);
            selected(game, scene, last, kUscaled16);
            DrawInTurn(game, scene, {kUscaled16, kFloats}); // and what is there stays right
        }
        NoMisuse();
    }
    // Fetched and never used by the shader: its format changes nothing.
    OnEveryBackend([](auto& game) {
        FormatScene scene(1, 2);
        scene.fetch = WriteFetch(std::vector<FetchInput>(3));
        for (const auto unused : {kFloats, kUscaled16, kSint16}) {
            scene.Use(unused, 2);
            DrawInTurn(game, scene, {kUint16, kUscaled16});
        }
    });
}

// ----------------------------------------------------------------- Vulkan ---

u32 HostFormatOf(GuestFormat format) { return Format(Vsharp(format.data, format.number)); }
template <const Gpu& gpu, u32 number> void VertexInput() {
    const auto formats = FormatsWhere([](GuestFormat format) { return format.number == number; });
    VulkanGame game(gpu);
    FormatScene scene;
    std::set<std::pair<u64, u32>> variants; // of code and, with static vertex inputs, of host format
    for (const auto format : formats) {
        const u8* data = scene.Use(format);
        const auto draw = game.Draw(scene).at(0);
        CheckNumbers(draw, 1, format, data);
        CHECK_IS(draw.streams.at(1).format, HostFormatOf(format));
        CHECK_IS(draw.streams.at(1).stride, ElementBytes(format));
        variants.emplace(draw.vertex_module, gpu.dynamic_inputs ? 0 : draw.streams[1].format);
    }
    CHECK_IS(PipelinesMade(), variants.size());
    NoMisuse();
}
void VertexInputsOfThePipeline() {
    const auto formats = EveryVertexFormat();
    Session session(kRx6600);
    std::vector<AmdGpu::Buffer> sharps;
    for (u32 first = 0; first < formats.size(); first += 8) {
        sharps.clear();
        for (u32 i = first; i < std::min<size_t>(first + 8, formats.size()); ++i) {
            sharps.push_back(Vsharp(formats[i].data, formats[i].number, 16 + i, 4, 0x10'0000'1000 + i * 256));
        }
        Vertex vertex(sharps, 0xABCD0100 + first);
        const auto* pipeline = session.Draw(first + 1, vertex, u32(sharps.size()));
        REQUIRE(pipeline);
        const Resolved inputs = Resolve(*pipeline);
        REQUIRE(inputs.attributes.size() == sharps.size());
        for (u32 i = 0; i < sharps.size(); ++i) {
            CHECK_IS(u32(inputs.attributes[i].format), HostFormatOf(formats[first + i]));
            CHECK_IS(inputs.bindings[i].stride, sharps[i].stride);
            CHECK(Same(inputs.buffers[i], sharps[i]));
        }
    }
    CHECK(PublishedOnlyDefinedFormats());
}
void VertexBuffersOfTheDraw() {
    // Streams inside one buffer, in every order: each binding gets its own bytes and the numbers of its own format.
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        FormatScene scene(1, 4);
        const std::array<GuestFormat, 3> formats{kUscaled16, {k8x4, kUnorm}, kSscaled16};
        constexpr u32 kStride = 20;
        std::array<u32, 3> order{0, 1, 2};
        do {
            u8* const shared = GuestMemory::Take<u8>(kStride * Scene::kVertices);
            std::array<const u8*, 3> alone;
            u32 at = 0;
            for (const u32 i : order) {
                const u32 size = ElementBytes(formats[i]);
                alone[i] = Samples(formats[i]);
                for (u32 vertex = 0; vertex < Scene::kVertices; ++vertex) {
                    std::memcpy(shared + vertex * kStride + at, alone[i] + vertex * size, size);
                }
                scene.table[i + 1] = StreamOf(formats[i], shared + at);
                scene.table[i + 1].stride = kStride;
                at += size;
            }
            const auto draw = game.Draw(scene).at(0);
            for (u32 i = 0; i < 3; ++i) {
                CheckNumbers(draw, i + 1, formats[i], alone[i]);
            }
        } while (std::ranges::next_permutation(order).found);
        NoMisuse();
    }
}
/// Prepared from `before`, drawn from `after`: the numbers are those of `after`.
void DrawPreparedFormats(VulkanGame& game, FormatScene& scene, GuestFormat before, GuestFormat after) {
    const auto early = StreamOf(before, Samples(before));
    const u8* data = Samples(after, 1);
    const auto draws = DrawPrepared(game, scene, early, StreamOf(after, data));
    REQUIRE(draws.size() == 1);
    CheckNumbers(draws[0], 1, after, data);
}
void PreparedDraws() {
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        game.Prepare(2);
        FormatScene scene;
        DrawInTurn(game, scene, kEveryConversion); // workers never compile
        for (size_t i = 0; i < kEveryConversion.size(); ++i) {
            const auto format = kEveryConversion[i], next = kEveryConversion[(i + 1) % kEveryConversion.size()];
            DrawPreparedFormats(game, scene, format, format);
            DrawPreparedFormats(game, scene, format, next);
        }
        NoMisuse();
    }
}
/// Instanced and indexed draws, of the thread that draws alone.
template <typename Game> void DirectDrawsOf(Game& game) {
    FormatScene scene;
    scene.instances = 2;
    DrawInTurn(game, scene, {kUint16, kUscaled16, kFloats});
    scene.indices = {5, 0, 3, 3, 1, 2};
    for (const auto format : {kUscaled16, kSint16, kSscaled16}) {
        const u8* data = scene.Use(format);
        const auto draws = game.Draw(scene);
        REQUIRE(draws.size() == 1);
        const auto shown = Show(draws[0], 1);
        std::vector<u8> drawn;
        for (const u16 index : scene.indices) {
            drawn.insert(drawn.end(), data + index * ElementBytes(format), data + (index + 1) * ElementBytes(format));
        }
        CheckNumbers(shown, format, drawn.data(), UsualSelectors(format));
    }
}
void DirectDraws() {
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        CHECK(!game.rasterizer->DrawPreparationOrNull()->Enabled());
        DirectDrawsOf(game);
        NoMisuse();
    }
}
/// The conversions in a vertex shader of these tests, from unsigned and from signed integers.
struct Operations {
    u32 from_unsigned, from_signed;
    bool operator==(const Operations&) const = default;
};
Operations OperationsOf(std::span<const u32> code) {
    const spirv::Shader shader(code);
    return {shader.Count(spv::Op::OpConvertUToF), shader.Count(spv::Op::OpConvertSToF)};
}
Operations OperationsFor(NumberConversion conversion) {
    switch (conversion) {
    case NumberConversion::None: return {0, 0};
    case NumberConversion::UintToUscaled:
    case NumberConversion::Uint32ToUnorm: return {4, 0};
    default: return {0, 4};
    }
}
Operations OperationsFor(GuestFormat format) { return OperationsFor(Vsharp(format.data, format.number).GetNumberConversion()); }
void PipelineHasItsShader() {
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        FormatScene scene;
        for (const auto format : kEveryConversion) {
            scene.Use(format);
            const auto draw = game.Draw(scene).at(0);
            std::scoped_lock lock{driver.mutex};
            const auto& pipeline = driver.pipeline_states.at(draw.pipeline);
            IS(OperationsOf(*driver.module_code.at(pipeline.vertex_module)) == OperationsFor(format), "the pipeline's own module converts " + NameOf(format));
            if (!gpu.dynamic_inputs) {
                CHECK_IS(pipeline.streams.at(1).format, HostFormatOf(format));
            }
        }
    }
}
void PipelineOfEquivalentFormats() {
    VulkanGame game;
    FormatScene scene;
    const auto first = DrawInTurn(game, scene, {{k8x4, kUscaled}, {k8x4, kUnorm}});
    const size_t made = PipelinesMade();
    const auto second = DrawInTurn(game, scene, {kUscaled16, {k16x4, kFloat}, {k2_10_10_10, kUscaled}, {k8x4, kSnorm}}, 1);
    CHECK_IS(PipelinesMade(), made);
    CHECK(second[0].pipeline == first[0].pipeline && second[2].pipeline == first[0].pipeline);
    CHECK(second[1].pipeline == first[1].pipeline && second[3].pipeline == first[1].pipeline);
}
void IncompatiblePipelineRefused() {
    // One host format, two conversions: with static vertex inputs only the shader tells the pipelines apart.
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        u64 id = 0;
        for (const auto& [one, other] : kOnceShared) {
            FormatScene scene(++id);
            const auto shown = DrawInTurn(game, scene, {one, other, one});
            CHECK(shown[0].pipeline != shown[1].pipeline && shown[2].pipeline == shown[0].pipeline);
        }
    }
    // Stored vertex inputs of another format than the key's are not taken for it.
    Shader::Gcn::FetchShaderData fetch{.attributes = {Vertex::Attr(0)}};
    Vulkan::GraphicsPipelineKey key{};
    key.vertex_buffer_formats[0] = vk::Format::eR16G16B16A16Uint;
    Vulkan::GraphicsPipeline::SerializationSupport stored{};
    stored.vertex_attributes.push_back({.location = 0, .binding = 0, .format = vk::Format::eR16G16B16A16Uint});
    stored.vertex_bindings.push_back({.binding = 0});
    CHECK(Vulkan::StoredInputsFit(fetch, false, key, stored));
    stored.vertex_attributes[0].format = vk::Format::eR16G16B16A16Sint;
    CHECK(!Vulkan::StoredInputsFit(fetch, false, key, stored));
}
void GeneratedOperations() {
    VulkanGame game;
    FormatScene scene;
    for (const auto format : EveryVertexFormat()) {
        scene.Use(format);
        Select(scene.table[1], {4, 5, 6, 7});
        const auto draw = game.Draw(scene).at(0);
        IS(OperationsOf(*draw.vertex_code) == OperationsFor(format), "the code converts as the format asks: " + NameOf(format));
    }
}
void AfterInvalidDescriptor() {
    OnEveryBackend([](auto& game) {
        FormatScene scene;
        for (const auto format : {kUscaled16, kFloats, kSscaled16}) {
            const u64 before = DrawInTurn(game, scene, {format})[0].shader;
            scene.table[1] = Broken(scene.table[1]);
            const auto draws = game.Draw(scene);
            REQUIRE(draws.size() == 1);
            CHECK(ReadsZero(draws[0], 1));
            CHECK(DrawInTurn(game, scene, {format}, 1)[0].shader == before);
        }
    });
    CHECK(Checks::Rejections(Kind::VertexBuffer) > 0);
}
void NextDrawKeepsItsFormat() {
    // Three draws of one command buffer with different formats, the one between them impossible.
    for (const Gpu& gpu : {kRx6600, kRx580}) {
        GuestMemory::Clear();
        VulkanGame game(gpu);
        FormatScene first(1), broken(1), last(1);
        const u8* first_data = first.Use(kUint16);
        broken.Use(kUint16);
        broken.table[1] = Broken(broken.table[1]);
        const u8* last_data = last.Use(kUscaled16);
        CommandBuffer commands;
        for (const Scene* scene : {static_cast<const Scene*>(&first), static_cast<const Scene*>(&broken), static_cast<const Scene*>(&last)}) {
            commands.Draw(*scene);
        }
        game.Submit(commands);
        game.Finish();
        const auto draws = game.Drawn();
        REQUIRE(draws.size() == 3);
        CheckNumbers(draws[0], 1, kUint16, first_data);
        CHECK(ReadsZero(draws[1], 1));
        CheckNumbers(draws[2], 1, kUscaled16, last_data);
        NoMisuse();
    }
}

// ----------------------------------------------- OpenGL and the way to Direct3D 11 ---

template <bool gles, u32... numbers> void OnGl() {
    GlGame game(gles);
    FormatScene scene;
    const auto formats = FormatsWhere([](GuestFormat format) { return ((format.number == numbers) || ...); });
    for (const u32 set : {0u, 1u}) {
        DrawInTurn(game, scene, formats, set);
    }
    NoMisuse();
}
void GlAlternating() {
    GlGame game(false);
    FormatScene scene;
    for (u32 round = 0; round < 4; ++round) {
        DrawInTurn(game, scene, {kFloats, kUscaled16, kUint16, kUscaled16, kSint16, kSscaled16, kUnorm32, kFloats}, round);
    }
    NoMisuse();
}
size_t GlVertexShaders() {
    return size_t(std::ranges::count_if(gl_driver.shader_types, [](const auto& shader) { return shader.second == GL_VERTEX_SHADER; }));
}
void GlShaderCache() {
    for (const bool gles : {false, true}) {
        GuestMemory::Clear();
        GlGame game(gles);
        FormatScene scene;
        const auto first = DrawInTurn(game, scene, kEveryConversion);
        CHECK_IS(GlVertexShaders(), kEveryConversion.size()); // one for each piece of code
        const auto second = DrawInTurn(game, scene, kEveryConversion, 1);
        CHECK_IS(GlVertexShaders(), kEveryConversion.size());
        for (size_t i = 0; i < first.size(); ++i) {
            CHECK(first[i].shader == second[i].shader);
        }
    }
}
void GlRasterizer() {
    for (const bool gles : {false, true}) {
        GuestMemory::Clear();
        GlGame game(gles);
        FormatScene scene;
        scene.instances = 3;
        DrawInTurn(game, scene, {kUint16, kUscaled16, kFloats});
        FormatScene several(2, 4);
        DrawTogether(game, several, {kUscaled16, kUint16, {k8x4, kUnorm}});
        DrawTogether(game, several, {kUint16, kUscaled16, kSscaled16});
        NoMisuse();
    }
}
void GlAttributes() {
    struct Setup {
        GuestFormat format;
        GLint size;
        GLenum type;
        bool integer, normalized;
    };
    constexpr Setup setups[] = {{kFloats, 4, GL_FLOAT, false, false},         {kUscaled16, 4, GL_UNSIGNED_SHORT, true, false}, {kUint16, 4, GL_UNSIGNED_SHORT, true, false},
                                {kSscaled16, 4, GL_SHORT, true, false},       {kSnormNz16, 4, GL_SHORT, true, false},          {{k8x4, kUnorm}, 4, GL_UNSIGNED_BYTE, false, true},
                                {{k8x4, kUscaled}, 4, GL_UNSIGNED_BYTE, true, false}, {kSnormNz8, 4, GL_BYTE, true, false},    {{k16x4, kSnorm}, 4, GL_SHORT, false, true},
                                {{k16x4, kFloat}, 4, GL_HALF_FLOAT, false, false},    {kUnorm32, 4, GL_UNSIGNED_INT, true, false}, {{k32x2, kFloat}, 2, GL_FLOAT, false, false}};
    for (const bool gles : {false, true}) {
        GuestMemory::Clear();
        GlGame game(gles);
        FormatScene scene;
        for (const auto& [format, size, type, integer, normalized] : setups) {
            const u8* data = scene.Use(format);
            const auto draws = game.Draw(scene);
            REQUIRE(draws.size() == 1 && draws[0].attributes.contains(1));
            const auto& attribute = draws[0].attributes.at(1);
            IS(attribute.size == size && attribute.type == type && attribute.integer == integer && attribute.normalized == normalized &&
                   attribute.stride == GLsizei(ElementBytes(format)),
               fmt::format("{} is set up as size {}, type {:#x}, integer {}, normalized {}", NameOf(format), attribute.size, attribute.type, attribute.integer, attribute.normalized));
            CheckNumbers(draws[0], 1, format, data);
        }
        NoMisuse();
    }
}
constexpr char kSameNumbers[] = "the backends deliver the same numbers";
void SameOnEveryBackend(const std::vector<GuestFormat>& formats) {
    std::vector<std::vector<Shown>> all;
    OnEveryBackend([&](auto& game) {
        FormatScene scene;
        auto& shown = all.emplace_back();
        for (const auto format : formats) {
            scene.Use(format);
            const auto draws = game.Draw(scene);
            REQUIRE(draws.size() == 1);
            shown.push_back(Show(draws[0], 1));
        }
    });
    for (size_t i = 0; i < formats.size(); ++i) {
        for (size_t backend = 1; backend < all.size(); ++backend) {
            const auto &one = all[0][i], &other = all[backend][i];
            if (!HasFormat(other, formats[i])) {
                IS(other.dropped, NameOf(formats[i]) + " is dropped by " + other.backend);
                continue;
            }
            bool same = one.values.size() == other.values.size();
            for (size_t vertex = 0; same && vertex < one.values.size(); ++vertex) {
                for (u32 c = 0; c < 4; ++c) {
                    same = same && SameNumber(formats[i], other.values[vertex][c], one.values[vertex][c]);
                }
            }
            IS(same, std::string(kSameNumbers) + ": " + Explain(other, formats[i], UsualSelectors(formats[i])));
        }
    }
}
void BackendParity() { SameOnEveryBackend(EveryVertexFormat()); }
void GlReuse() {
    GlGame game(false);
    FormatScene scene;
    const auto first = DrawInTurn(game, scene, {kUint16, kUscaled16});
    const GLuint programs = GLuint(gl_driver.programs.size());
    for (u32 i = 0; i < 20; ++i) {
        const auto shown = DrawInTurn(game, scene, {kUscaled16, kUint16}, i);
        CHECK(shown[0].shader == first[1].shader && shown[1].shader == first[0].shader);
    }
    CHECK_IS(gl_driver.programs.size(), programs);
}
