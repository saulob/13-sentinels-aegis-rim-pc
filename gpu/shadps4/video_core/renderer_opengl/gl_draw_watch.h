// SPDX-License-Identifier: GPL-2.0-or-later
// Which draws the driver refuses although their program linked; free of GL calls so it can be tested headless.
#pragma once

#include <map>
#include <utility>

#include "common/types.h"

namespace OpenGL {

/// What the driver specializes a program for: which targets are attached and their formats.
template <typename Colors, typename Depth>
u64 TargetsKey(const Colors& colors, const Depth* depth) {
    u64 key = depth ? depth->format->internal_format : 0;
    for (const auto* image : colors) {
        key = key * 0x100000001B3ull ^ (image ? image->format->internal_format : 0);
    }
    return key;
}

/// What a GL error says by itself. Only a refused operation can be about the program of the draw.
constexpr const char* ErrorMeaning(u32 error) {
    switch (error) {
    case 0x500:
        return "invalid enum";
    case 0x501:
        return "invalid value";
    case 0x502:
        return "invalid operation";
    case 0x505:
        return "out of memory";
    case 0x506:
        return "incomplete framebuffer";
    case 0x507:
        return "context lost";
    default:
        return "unknown";
    }
}
constexpr bool CanBeTheProgram(u32 error) {
    return error == 0x502;
}

/// ANGLE compiles a program again, inside the draw, for each set of targets it meets, so a program that linked can still
/// be refused. This only chooses which draws to ask the driver about and remembers the answers: every draw is sent.
class DrawWatch {
public:
    enum class Outcome { Accepted, Recovered, FirstRefusal, Refused };

    static constexpr size_t MostVariants = 4096;
    static constexpr u32 MostRechecks = 8;

    struct Variant {
        u32 number{}; ///< in order of appearance, from 1
        u32 refusals{};
        u32 accepted_round{};
    };

    /// Whether to ask the driver about this draw; a variant it accepted is not asked about again.
    bool Before(u32 program, u64 targets) {
        const Key key{program, targets};
        if (!current || key != current_key) {
            auto it = variants.find(key);
            if (it == variants.end()) {
                if (variants.size() >= MostVariants) {
                    current = nullptr;
                    return false;
                }
                it = variants.emplace(key, Variant{.number = u32(variants.size()) + 1}).first;
            }
            current = &it->second;
            current_key = key;
        }
        return current->accepted_round != round;
    }

    /// The answer about the draw `Before` asked for.
    Outcome After(bool refused) {
        if (!refused) {
            current->accepted_round = round;
            return std::exchange(current->refusals, 0) != 0 ? Outcome::Recovered : Outcome::Accepted;
        }
        return ++current->refusals == 1 ? Outcome::FirstRefusal : Outcome::Refused;
    }

    /// An error of unknown origin: accepted variants are asked about once more, a limited number of times.
    void Recheck() {
        if (round <= MostRechecks) {
            ++round;
        }
    }

    [[nodiscard]] const Variant& Current() const {
        return *current;
    }
    [[nodiscard]] size_t Variants() const {
        return variants.size();
    }

private:
    using Key = std::pair<u32, u64>;
    std::map<Key, Variant> variants;
    Key current_key{};
    Variant* current{};
    u32 round = 1;
};

} // namespace OpenGL
