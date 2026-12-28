// The version dependent features as the loader installs them, on images in memory, and the local game files and boot images
// the tests may read. Nothing is run.
#pragma once

#include "executable_lab.h"

#include <cstdlib>
#include <optional>
#include <set>

#include "capture_readback.h"
#include "exit_game.h"
#include "skip_intro.h"
#include "tsr_resolution.h"

namespace lab {

inline std::string ReadWhole(const fs::path& file) {
    std::error_code ec;
    const uint64_t size = fs::is_regular_file(file, ec) ? fs::file_size(file, ec) : 0;
    std::string data(ec ? 0 : static_cast<size_t>(size), '\0');
    std::ifstream(file, std::ios::binary).read(data.data(), static_cast<std::streamsize>(data.size()));
    return data;
}

inline fs::path RealGame(const GameBuild& real) {
    // Where the tests run elsewhere than the checkout, as in UbuntuBuild, TSR_TEST_GAMES names its prepared games.
    const char* given = std::getenv("TSR_TEST_GAMES");
    fs::path prepared = given && *given ? PathFromUtf8(given) : SourceFolder() / "game" / "prepared";
    if (!prepared.has_filename()) {
        prepared = prepared.parent_path();
    }
    for (const fs::path& folder : {prepared / real.folder, prepared.parent_path() / "work" / (std::string("view-") + real.version)}) {
        const GameCheck named = CheckSfoIdentity(ReadWhole(folder / "sce_sys" / "param.sfo"));
        if (named.state == GameFileState::kValid && named.build == &real && Exists(folder / "eboot.bin")) {
            return folder;
        }
    }
    return {};
}

// The image the loader runs, followed by room for hook stubs.
struct Guest {
    std::vector<uint8_t> bytes;
    uint64_t size = 0, entry = 0;
    uint8_t* image() { return bytes.data(); }
    uint8_t* stubs() { return bytes.data() + size; }
};
inline constexpr size_t kStubRoom = 1u << 20;

inline std::optional<Guest> OpenGuest(const std::string& boot) {
    if (boot.size() < 128 || !boot.starts_with(kBootImageMagic) || ValueAt<uint64_t>(boot, 8) > boot.size()) {
        return std::nullopt;
    }
    Guest guest;
    guest.size = ValueAt<uint64_t>(boot, 8);
    guest.entry = ValueAt<uint64_t>(boot, 16);
    guest.bytes.assign(boot.end() - std::ptrdiff_t(guest.size), boot.end());
    guest.bytes.resize(guest.size + kStubRoom, 0xCC);
    return guest;
}

inline Guest BlankGuest(uint64_t size = 8u << 20) {
    Guest guest;
    guest.size = size;
    guest.bytes.resize(size + kStubRoom, 0xCC);
    return guest;
}

inline fs::path RealImages() {
    const char* named = std::getenv("TSR_TEST_IMAGES");
    return named && *named ? PathFromUtf8(named) : SourceFolder() / "cache" / "test-images";
}

inline std::set<std::string> CodeBuildKeys() {
    std::set<std::string> keys;
    for (const GameBuild& real : SupportedBuilds()) {
        keys.insert(CodeBuildKey(real));
    }
    return keys;
}

// A feature with its own table of verified code, as the loader installs it for a code build key.
using Feature = int (*)(Guest& guest, const char* key);

inline int InstallSkipIntro(Guest& guest, const char* key) {
    return skip_intro_install(guest.image(), guest.size, guest.entry, key, guest.stubs(), kStubRoom);
}
inline int InstallExitGame(Guest& guest, const char* key) {
    const int installed = exit_game_install(guest.image(), guest.size, guest.entry, key, guest.stubs(), kStubRoom);
    exit_game_reset();
    return installed;
}
inline int InstallReadback(Guest& guest, const char* key) {
    return capture_readback_install(guest.image(), guest.size, guest.entry, key, guest.stubs(), kStubRoom);
}
inline int InstallResolution(Guest& guest, const char* key) {
    for (const GameBuild& real : SupportedBuilds()) {
        if (key && CodeBuildKey(real) == key) {
            char error[256] = "";
            const int applied = tsr_apply_resolution(guest.image(), guest.size, real.resolution_sites.data(), real.resolution_sites.size(),
                                                     &tsr_resolutions[TSR_RESOLUTION_COUNT - 1], error, sizeof(error));
            CHECK((applied == 1) == (*error == '\0'));
            return applied;
        }
    }
    return 0;
}

} // namespace lab
