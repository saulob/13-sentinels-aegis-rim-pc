#pragma once

#include "cpk_patch.h"
#include "install_fixture.h"

namespace fixture {

// An Xbox icons patch for the made-up button atlases of a base game.
inline std::vector<uint8_t> IconsPatch(const tsr::GameBuild& build) {
    const auto bytes = [](const std::string& text) {
        return std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    };
    std::string out("DCPX3\0\0\0", 8);
    AppendLe(out, uint32_t(build.prompt_archives.size()));
    for (const char* archive : build.prompt_archives) {
        const std::string before = AtlasOf(archive, tsr::BuildKey(build)), run = "<xbox buttons 1>";
        std::string after = before;
        after.replace(48, 16, run);
        for (const std::string& text : {std::string(archive), std::string(kAtlas)}) {
            AppendLe(out, uint16_t(text.size()));
            out += text;
        }
        AppendLe(out, uint32_t(before.size()));
        AppendLe(out, tsr::Crc32(bytes(before)));
        AppendLe(out, tsr::Crc32(bytes(after)));
        AppendLe(out, uint32_t(1));
        AppendLe(out, uint32_t(48));
        out += run;
    }
    return {out.begin(), out.end()};
}

} // namespace fixture
