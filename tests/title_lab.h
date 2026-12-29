// The title in the game's hooks and the real title files of the nine builds, for the programs of the UltrawideTitle group.
#pragma once

#include "title_fixture.h"

#include "exit_game_layout.h"
#include "official_sprites.h"

namespace title {

inline constexpr TsrSize kWide{3414, 1440}, kWidest{5120, 1440};
inline constexpr int kCanvas = 2561, kWidestCanvas = 3840;

inline void Clean(const Problems& problems) {
    const About about("wrong: " + Shown(problems));
    CHECK(problems.empty());
}
using FileBytes = std::vector<uint8_t>;
inline FileBytes Records(const uint8_t* table, size_t count, size_t size) { return {table, table + count * size}; }

inline Matrix MatrixOf(const Placed& placed) {
    Matrix matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    matrix[0] = placed.sx;
    matrix[5] = placed.sy;
    matrix[12] = placed.tx;
    matrix[13] = placed.ty;
    return matrix;
}
// The game's own drawing code with the port's hooks, and the made-up title as its sprite file.
struct Hooked {
    Fresh fresh;
    WideGame game{WideFormOf("CUSA19610-1.00")};
    Layout layout;
    Shot original = OriginalShot(game);
    explicit Hooked(TsrSize target = kWide) {
        REQUIRE(game.Install(target));
        game.Take(target);
    }
    Matrix Draw(Layout& from, size_t element, const Matrix& matrix) {
        const size_t first = element ? element - 1 : 0;
        const Keyframes keyframes{from.Element(first), from.Element(element), from.Element(element + 1), from.Element(element + 2)};
        return game.Queue(from.file(), keyframes, matrix);
    }
    void Painting(Layout& from) { Draw(from, kPainting, MatrixOf(WaitingTitle()[0])); }
    double Frame(bool title_drawn, bool world = false) {
        Begin(game, world);
        if (title_drawn) Painting(layout);
        return End(game, world);
    }
    WideComposition Now() const { return wide_view_compositions().now; }
    bool ContinuedNow() const { return layout.SpriteCount() > layout.originals(); }
};
// A black panel of a scene change: a masked piece with a black sprite over the whole canvas.
inline const SpriteLayer kBlackPanel{.sprites = {{0}, {0, true}}, .part = "wipe", .colour = {0, 0, 0, 0xff}, .shade = {0, 0, 0}};

inline constexpr const char* kBuilds[] = {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02", "CUSA19620-1.00", "CUSA19620-1.01",
                                   "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"};
inline const GameBuild& BuildOf(std::string_view key) {
    for (const GameBuild& build : SupportedBuilds()) {
        if (BuildKey(build) == key) return build;
    }
    throw std::runtime_error("no build " + std::string(key));
}
inline std::vector<std::string> Languages(const GameBuild& build) {
    std::vector<std::string> languages;
    for (const TextLanguage& each : build.text_languages) languages.emplace_back(each.key);
    if (languages.empty()) languages.emplace_back();
    return languages;
}
// A real sprite file in memory, its offsets made into addresses, with room for Exit Game's largest layout.
struct RealLayout {
    card::Words words;
    size_t size;
    explicit RealLayout(const FileBytes& bytes) : words(bytes.size() / 8 + 0x2000), size(bytes.size()) {
        std::memcpy(words.data(), bytes.data(), bytes.size());
        for (int k = 0; k < 11; ++k) {
            const uint64_t at = Layout::Read<uint64_t>(file() + 0xb0 + 8 * k) + reinterpret_cast<uint64_t>(file());
            std::memcpy(file() + 0xb0 + 8 * k, &at, 8);
        }
    }
    uint8_t* file() { return reinterpret_cast<uint8_t*>(words.data()); }
    uint8_t* Table(int section) { return reinterpret_cast<uint8_t*>(Layout::Read<uint64_t>(file() + 0xb0 + 8 * section)); }
    uint32_t Count(int section) {
        const bool wide = file()[0x12] == 8;
        const size_t at = section == 4 ? 0x50 : section == 0 ? 0x54 : section == 1 ? (wide ? 0x58 : 0x56) : wide ? 0x5c : 0x58;
        return section == 4 || wide ? Layout::Read<uint32_t>(file() + at) : Layout::Read<uint16_t>(file() + at);
    }
    TitleArtResult Show(int canvas) { return ShowWith(file(), Table(6) + kElementBytes, canvas, Readable); }
};
inline void EveryBuild(const std::function<void(const GameBuild&, const official::Found&, const std::string&)>& check) {
    std::string missing;
    for (const char* key : kBuilds) {
        const GameBuild& build = BuildOf(key);
        for (const std::string& language : Languages(build)) {
            const About about(std::string(key) + " " + language);
            const official::Found found = official::Find(build, "GUI/title.mbs", {language});
            if (found.bytes.empty()) missing += std::string(key) + " " + language + "; ";
            else check(build, found, language);
        }
    }
    if (!missing.empty()) Skip("no official GUI/title.mbs for " + missing);
}
// The loaded layout as Exit Game's patcher takes it: whether one of the language's layouts went in.
inline ExitGamePatchStatus PatchLoaded(RealLayout& title, const std::string& language) {
    ExitGamePatchStatus status = EXIT_GAME_OTHER;
    for (uint32_t i = 0; i < Asset().count && status == EXIT_GAME_OTHER; ++i) {
        if (!language.empty() && Asset().languages[i].key != language) continue;
        int which = -1;
        status = exit_game_layout_patch(&Asset().languages[i], title.file(), &which);
    }
    return status;
}

} // namespace title
