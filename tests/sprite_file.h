// The game's own sprite files laid out by its own code: what each layer holds, where it is and in which part.
#ifndef TSR_TESTS_SPRITE_FILE_H
#define TSR_TESTS_SPRITE_FILE_H

#include "official_sprites.h"
#include "ultrawide_scene_rules.h"

namespace scene {

// A sprite file as the game has it in memory: its table of offsets made into addresses.
class SpriteFile {
public:
    struct Shown {
        const uint8_t* element;
        Matrix matrix; // without a turn
        std::string part;
        uint8_t opacity; // the alpha of the keyframe's colour
        std::array<uint8_t, 3> shade; // and the rest of it
    };

    explicit SpriteFile(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {
        fixture::Require(bytes_.size() > 0x200 && !std::memcmp(bytes_.data(), "FMBS", 4) && bytes_[0x12] >= 6 && bytes_[0x12] <= 8, __LINE__, "a sprite file of a known form");
        for (size_t i = 0; i < tables_.size(); ++i) {
            std::memcpy(&tables_[i], &bytes_[0xb0 + 8 * i], 8);
            const uint64_t address = tables_[i] + reinterpret_cast<uint64_t>(bytes_.data());
            std::memcpy(&bytes_[0xb0 + 8 * i], &address, 8);
        }
    }
    SpriteFile(const SpriteFile&) = delete;
    SpriteFile& operator=(const SpriteFile&) = delete;

    const uint8_t* file() const { return bytes_.data(); }
    // What the port takes for granted when it reads a layer's sprites: 24 bytes a colour, every index inside its table and
    // every part's name ended.
    Problems Tables() const {
        const size_t colours = tables_[1] - tables_[0], sprites = (tables_[5] - tables_[4]) / 20;
        Problems problems;
        if (colours % 24) problems.insert("a colour is not 24 bytes");
        for (size_t at = tables_[6]; at + 28 <= tables_[7]; at += 28) {
            const size_t first = Value<uint32_t>(at + 16), count = Value<uint16_t>(at + 22);
            if (first + count > sprites) {
                problems.insert("sprites outside their table");
                continue;
            }
            for (size_t i = first; i < first + count; ++i) {
                if (size_t(Value<uint16_t>(tables_[4] + 20 * i + 14)) * 24 >= colours) problems.insert("a colour outside its table");
            }
        }
        for (size_t part = tables_[9]; part + 48 <= tables_[10]; part += 48) {
            if (strnlen(reinterpret_cast<const char*>(&bytes_.at(part + 16)), 24) == 24) problems.insert("a part name without an end");
        }
        return problems;
    }
    // An element with its neighbours as keyframes, as the game interpolates between them.
    Keyframes Around(const uint8_t* element) const {
        const auto neighbour = [&](int step) {
            const uint8_t* const at = element + 28 * step;
            return at >= &bytes_[tables_[6]] && at + 28 <= &bytes_[tables_[7]] ? at : element;
        };
        return {neighbour(-1), element, neighbour(1), neighbour(2)};
    }
    // The first moments of every layer of the parts whose name begins so, `scale` times as large.
    std::vector<Shown> Layers(std::string_view name, float scale, size_t moments) const {
        constexpr size_t kElements = 6, kTransforms = 7, kKeyframes = 8, kParts = 9, kLayers = 10;
        std::vector<Shown> layers;
        for (size_t part = tables_[kParts]; part + 48 <= tables_[kLayers]; part += 48) {
            const std::string called(reinterpret_cast<const char*>(&bytes_.at(part + 16)), strnlen(reinterpret_cast<const char*>(&bytes_.at(part + 16)), 24));
            if (!called.starts_with(name)) {
                continue;
            }
            const size_t first = Value<uint16_t>(part + 40);
            for (size_t layer = first; layer < first + bytes_[part + 42]; ++layer) {
                const size_t frame = Value<uint16_t>(tables_[kLayers] + 24 * layer), count = Value<uint16_t>(tables_[kLayers] + 24 * layer + 2);
                for (size_t i = 0; i < std::min(count, moments); ++i) {
                    const size_t at = tables_[kKeyframes] + 32 * (frame + i), element = tables_[kElements] + 28 * size_t(Value<uint32_t>(at));
                    const size_t transform = tables_[kTransforms] + 36 * size_t(Value<uint16_t>(at + 4));
                    Matrix matrix = SpriteLayer().matrix;
                    matrix[0] = scale * Value<float>(transform + 24);
                    matrix[5] = scale * Value<float>(transform + 28);
                    matrix[12] = scale * Value<float>(transform);
                    matrix[13] = scale * Value<float>(transform + 4);
                    fixture::Require(element + 28 <= bytes_.size(), __LINE__, "the element is in the file");
                    layers.push_back({&bytes_[element], matrix, called, Value<uint8_t>(transform + 35), Value<std::array<uint8_t, 3>>(transform + 32)});
                }
            }
        }
        return layers;
    }
    struct Content {
        std::set<int> textures;
        size_t plain = 0, all = 0;
    };
    Content ContentOf(const uint8_t* element) const {
        const uint8_t* sprites; // where the game reads them now: the wider title moves them to a copy
        std::memcpy(&sprites, &bytes_[0xb0 + 8 * 4], sizeof(sprites));
        uint32_t first;
        uint16_t count;
        std::memcpy(&first, element + 16, 4);
        std::memcpy(&count, element + 22, 2);
        Content content{{}, 0, count};
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* const sprite = sprites + 20 * (size_t(first) + i);
            if (sprite[5] & 4) {
                ++content.plain;
            } else {
                content.textures.insert(sprite[7]);
            }
        }
        return content;
    }
    static std::array<double, 4> Extent(const uint8_t* element, const Matrix& matrix) {
        std::array<float, 4> bounds;
        std::memcpy(bounds.data(), element, 16);
        const double x0 = bounds[0] * matrix[0] + matrix[12], x1 = bounds[2] * matrix[0] + matrix[12], y0 = bounds[1] * matrix[5] + matrix[13], y1 = bounds[3] * matrix[5] + matrix[13];
        return {std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)};
    }

private:
    template <typename T> T Value(size_t at) const {
        fixture::Require(at + sizeof(T) <= bytes_.size(), __LINE__, "the record is in the file");
        T value;
        std::memcpy(&value, &bytes_[at], sizeof(T));
        return value;
    }
    std::vector<uint8_t> bytes_;
    std::array<uint64_t, 11> tables_{};
};

inline void WithSprites(std::string_view name, const std::function<void(WideGame& game, const SpriteFile& sprites)>& run) {
    std::string missing;
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build);
        std::string why;
        std::vector<uint8_t> bytes = official::File(build, name, why);
        if (bytes.empty()) {
            missing += (missing.empty() ? "" : "; ") + key + ": " + why;
            continue;
        }
        const About about(key);
        const auto sprites = std::make_unique<SpriteFile>(std::move(bytes));
        const std::string boot = BootOf(key); // with it the game's own code makes and reads the commands
        if (boot.empty()) {
            missing += (missing.empty() ? "" : "; ") + key + ": only a made-up image read it, its boot image is not here";
        }
        WideGame game(WideFormOf(CodeBuildKey(build)), boot.empty() ? nullptr : &boot);
        run(game, *sprites);
    }
    if (!missing.empty()) {
        Skip(std::string(name) + " with the game's own code: " + missing);
    }
}
inline bool Whole(const std::array<double, 4>& extent, double across, double up) {
    return extent[0] <= -across && extent[2] >= across && extent[1] <= -up && extent[3] >= up;
}

} // namespace scene

#endif
