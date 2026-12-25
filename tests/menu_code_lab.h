// The code of the game's confirm and cancel buttons, written into made-up images for the locator and the survey.
#pragma once

#include <cstdint>
#include <functional>
#include <string_view>

namespace lab {

// Offsets of the pieces, and which of the two compilers' forms they take.
struct MenuCode {
    bool late = false;
    uint32_t query, layout, setup, defaults, picker, icons, jump_table;
};

struct MenuCodeWriter {
    std::function<void(size_t at, std::string_view hex)> put;
    std::function<void(size_t at, uint32_t value)> put32;
};

inline uint32_t MenuTableReference(const MenuCode& code) { return code.setup - 0x36d; }
inline uint32_t MenuCancelIcons(const MenuCode& code) { return code.icons + (code.late ? 20 : 15); }

inline void WriteMenuCode(const MenuCode& code, const MenuCodeWriter& to) {
    const auto relative = [&](uint32_t at, uint32_t length, uint32_t target) { to.put32(at + length - 4, target - (at + length)); };

    to.put(code.query, "554889e5534883ec18488b1d00000000488d75ecbfe8030000488b03488945f0c745ec00000000e80000000085c00f94c0"
                       "837dec00488b130f95c1483b55f0750c20c80fb6c04883c4185b5dc3");
    to.put(code.layout, "554889e5e80000000085c00f95c05dc3");
    relative(code.layout + 4, 5, code.query);

    to.put(MenuTableReference(code), "488d3500000000");
    relative(MenuTableReference(code), 7, code.defaults - 0x300);
    to.put(code.setup, code.late ? "e80000000084c0743948c7c0d0fcffffeb1b6666662e0f1f840000000000b902000000894c05e44883c01874158b4c05e0"
                                   "83f92074e883f92175ecb901000000ebe1"
                                 : "e80000000084c0744448c7c0d0fcffff66666666662e0f1f8400000000008b4c05e083f920741783f921751bb901000000"
                                   "eb1066662e0f1f840000000000b902000000894c05e44883c01875d1");
    relative(code.setup, 5, code.layout);
    to.put(code.defaults, "2000000001000000ffffffffffffffffffffffff000000002100000002000000ffffffffffffffffffffffff00000000");

    to.put(code.picker, code.late ? "554889e5415741565350" "81ffc8000000bb1700000041beffffffff0f45dfe80000000083fb650f870b030000"
                                    "488d15000000004189c748630c9a4801d1ffe1"
                                  : "554889e5415653" "81ffc8000000bb1700000041beffffffff0f45dfe80000000083fb650f87cb020000"
                                    "488d0d00000000486314994801caffe2");
    relative(code.picker + (code.late ? 0x1e : 0x1b), 5, code.layout);
    relative(code.picker + (code.late ? 0x2c : 0x29), 7, code.jump_table);
    to.put(code.icons, code.late ? "e8000000004584ff7414440fb6f04183c60feb1ae8000000004584ff74ec440fb6f04183c607"
                                 : "84c0b80c00000041be06000000eb0d84c0b80600000041be0c000000440f45f0");
    to.put32(code.jump_table + 4 * 0x64, code.icons - code.jump_table);
    to.put32(code.jump_table + 4 * 0x65, MenuCancelIcons(code) - code.jump_table);
}

} // namespace lab
