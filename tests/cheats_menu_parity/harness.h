// The running game as the overlay sees it: window events in, and of each presented frame what reaches the renderer. What a
// test asks about a menu it reads from that, never from the port's own state. Nothing is shown.
#pragma once

#include "../install_fixture.h"

#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>

#include "cheats.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "localization/ui_text.h"
#include "tsr_launcher.h"
#include "tsr_options_ui.h"
#include "tsr_settings.h"

#include "../drawn_text.h"
#include "overlay_bridge.h"

namespace menus {

using namespace fixture;
using namespace tsr;

inline constexpr char kPanel[] = "##tsr_cheat_menu";
inline constexpr char kOptions[] = "##tsr_options_menu";
inline constexpr uint32_t kPad = 3;

using Problems = std::set<std::string>;
inline std::string Shown(const Problems& problems) {
    std::string text;
    for (const std::string& problem : problems) {
        text += (text.empty() ? "" : ", ") + problem;
    }
    return text.empty() ? "nothing" : text;
}

struct Command {
    ImVec4 clip;
    ImTextureData* texture;
    unsigned count, index_offset, vertex_offset;
};
struct List {
    std::string name;
    std::vector<ImDrawVert> vertices;
    std::vector<ImDrawIdx> indices;
    std::vector<Command> commands;
};
struct Frame {
    int width = 0, height = 0;
    std::vector<List> lists;

    const List* Window(std::string_view name) const {
        for (const List& list : lists) {
            if (list.name == name) {
                return &list;
            }
        }
        return nullptr;
    }
    // The scrolling part of a window.
    const List* ChildOf(std::string_view name) const {
        for (const List& list : lists) {
            if (list.name.starts_with(std::string(name) + "/")) {
                return &list;
            }
        }
        return nullptr;
    }
    bool Draws(std::string_view name) const { return Window(name) || ChildOf(name); }
    // Windows of their own: the menus and the dialogs.
    int Windows() const {
        int count = 0;
        for (const List& list : lists) {
            count += list.name != "##Background" && list.name != "##Foreground" && list.name != "Debug##Default" &&
                     list.name.find('/') == std::string::npos && !list.vertices.empty();
        }
        return count;
    }
};

inline Frame Copy(const ImDrawData& data, int width, int height) {
    Frame frame{width, height, {}};
    for (const ImDrawList* source : data.CmdLists) {
        List list;
        list.name = source->_OwnerName ? source->_OwnerName : "";
        list.vertices.assign(source->VtxBuffer.begin(), source->VtxBuffer.end());
        list.indices.assign(source->IdxBuffer.begin(), source->IdxBuffer.end());
        for (const ImDrawCmd& command : source->CmdBuffer) {
            list.commands.push_back({command.ClipRect, command.TexRef._TexData, command.ElemCount, command.IdxOffset, command.VtxOffset});
        }
        frame.lists.push_back(std::move(list));
    }
    return frame;
}

struct Letter {
    unsigned code;
    ImVec2 min, max;
    ImU32 color;
    bool whole; // inside its clipping
};

// The letters of a list, in the order they were drawn.
inline std::vector<Letter> AllLetters(const List& list) {
    std::map<std::array<float, 4>, unsigned> glyphs;
    ImStableVector<ImFontBaked, 32>& baked = ImGui::GetIO().Fonts->Builder->BakedPool;
    for (int i = 0; i < baked.Size; ++i) {
        for (const ImFontGlyph& glyph : baked[i].Glyphs) {
            if (glyph.Visible) {
                glyphs.emplace(std::array{glyph.U0, glyph.V0, glyph.U1, glyph.V1}, glyph.Codepoint);
            }
        }
    }
    std::vector<Letter> letters;
    for (const Command& command : list.commands) {
        const ImDrawVert* const corners = list.vertices.data() + command.vertex_offset;
        const ImDrawIdx* const index = list.indices.data() + command.index_offset;
        for (unsigned i = 0; i + 6 <= command.count;) {
            const ImDrawVert &from = corners[index[i]], &to = corners[index[i + 2]];
            const auto glyph = glyphs.find({from.uv.x, from.uv.y, to.uv.x, to.uv.y});
            if (glyph == glyphs.end()) {
                i += 3;
                continue;
            }
            i += 6;
            const ImVec4& clip = command.clip;
            const bool whole = from.pos.x >= clip.x - 1 && from.pos.y >= clip.y - 1 && to.pos.x <= clip.z + 1 && to.pos.y <= clip.w + 1;
            letters.push_back({glyph->second, from.pos, to.pos, from.col, whole});
        }
    }
    return letters;
}
inline std::vector<Letter> Letters(const List& list) {
    std::vector<Letter> letters = AllLetters(list);
    std::erase_if(letters, [](const Letter& letter) { return !letter.whole; });
    return letters;
}

inline std::string Utf8Of(unsigned code) {
    char utf8[5];
    ImTextCharToUtf8(utf8, code);
    return utf8;
}

inline std::string Text(const std::vector<Letter>& letters) {
    std::string text;
    for (const Letter& letter : letters) {
        text += Utf8Of(letter.code);
    }
    return text;
}

struct Bounds {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    void Add(ImVec2 at) {
        x0 = std::min(x0, at.x), y0 = std::min(y0, at.y), x1 = std::max(x1, at.x), y1 = std::max(y1, at.y);
    }
    bool empty() const { return x1 < x0; }
};

// Where a list has this colour.
inline Bounds Painted(const List& list, ImU32 color) {
    Bounds bounds;
    for (const ImDrawVert& vertex : list.vertices) {
        if (vertex.col == color) {
            bounds.Add(vertex.pos);
        }
    }
    return bounds;
}

// The selected row: the panel's gold at 42 %.
inline ImU32 Selection() { return ImGui::ColorConvertFloat4ToU32(ImVec4(224 / 255.0f, 187 / 255.0f, 50 / 255.0f, 0.42f)); }

inline constexpr const char* kCheatNames[] = {"Infinite Health",   "Infinite EP",        "Infinite Terminal Health", "Instant Weapon Cooldown",
                                              "Damage Multiplier", "One Hit Kill",       "No Brain Overload",        "Experience Multiplier",
                                              "Infinite Meta-Skills", "Meta-Chips Multiplier", "Max Meta-Chips"};
static_assert(std::size(kCheatNames) == CHEAT_COUNT);
inline constexpr char kQuestion[] = "Your Meta-Chips become 999,999,999. This cannot be undone";

using Stored = std::array<int, CHEAT_COUNT>;
inline Stored InEffect() {
    Stored values;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        values[size_t(id)] = cheat_value(CheatId(id));
    }
    return values;
}

struct Folder {
    TempFolder folder;
    fs::path ini = folder.path() / "tsr.ini";
    explicit Folder(const std::string& text = {}) {
        if (!text.empty()) {
            Write(ini, text);
        }
    }
};

// The game with one settings file. There is one overlay in the program, so there is one of these at a time: each starts
// by closing what the one before it left open.
class Game {
public:
    explicit Game(const fs::path& ini, ImVec2 size = {1920, 1080}, float dpi = 1.0f) : width_(int(size.x)), height_(int(size.y)) {
        static const bool started = (parity::Start(), true);
        static_cast<void>(started);
        parity::Dialog(false);
        parity::Loading(false);
        parity::DisplayScale(dpi);
        Unplug();
        Focus(false);
        for (int i = 0; i < 4 && parity::CapturesInput(); ++i) {
            Tap(SDL_SCANCODE_ESCAPE);
        }
        REQUIRE(!parity::CapturesInput());
        TsrSettings::Values& running = TsrSettings::Get();
        running.circle_confirms = false;
        running.show_fps = false;
        running.overlay_corner = 1;
        running.overlay_scale = 100;
        running.window_mode_key = SDL_SCANCODE_F11;
        running.cheats_key = SDL_SCANCODE_F10;
        TsrSettings::Load(Utf8(ini));
        TsrOptionsUi::SettingsLoaded();
        localization::SetActiveLanguage("english");
        Stored stored{};
        tsr_cheats(Utf8(ini).c_str(), stored.data());
        cheats_start(stored.data());
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            cheat_set_unavailable(CheatId(id), nullptr);
        }
        max_chips_dismiss();
        Frames(2);
        Forget();
    }

    // Each of these returns whether the game got the event.
    bool Send(const SDL_Event& event) { return !parity::Send(event); }
    bool Key(SDL_Scancode scancode, bool down, bool repeat = false) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = scancode;
        event.key.key = CodeOf(scancode);
        event.key.down = down;
        event.key.repeat = repeat;
        return Send(event);
    }
    bool Tap(SDL_Scancode scancode) {
        const bool pressed = Key(scancode, true);
        Frames(3);
        const bool released = Key(scancode, false);
        Frames(3);
        return pressed || released;
    }
    bool Button(int button, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
        event.gbutton.which = kPad;
        event.gbutton.button = Uint8(button);
        event.gbutton.down = down;
        return Send(event);
    }
    bool Press(std::initializer_list<int> buttons) {
        bool reached = false;
        for (const bool down : {true, false}) {
            for (const int button : buttons) {
                reached |= Button(button, down);
            }
            Frames(3);
        }
        return reached;
    }
    // The left stick pushed up (-1) or down (1) and let go.
    void Stick(int direction) {
        for (const int value : {direction * 32767, 0}) {
            SDL_Event event{};
            event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
            event.gaxis.which = kPad;
            event.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTY;
            event.gaxis.value = Sint16(value);
            Send(event);
            Frames(3);
        }
    }
    bool Move(ImVec2 at) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.x = at.x;
        event.motion.y = at.y;
        const bool reached = Send(event);
        Frames(3);
        return reached;
    }
    bool Mouse(ImVec2 at, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.down = down;
        event.button.x = at.x;
        event.button.y = at.y;
        return Send(event);
    }
    bool Click(ImVec2 at) {
        bool reached = Move(at);
        reached |= Mouse(at, true);
        Frames(3);
        reached |= Mouse(at, false);
        Frames(3);
        return reached;
    }
    void Wheel(float amount) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_WHEEL;
        event.wheel.y = amount;
        Send(event);
        Frames(3);
    }
    void Focus(bool has) {
        SDL_Event event{};
        event.type = has ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
        Send(event);
        Frames(2);
    }
    void Unplug() {
        SDL_Event event{};
        event.type = SDL_EVENT_GAMEPAD_REMOVED;
        event.gdevice.which = kPad;
        Send(event);
    }

    void Resize(ImVec2 size) {
        width_ = int(size.x), height_ = int(size.y);
        Frames(4);
    }
    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            const ImDrawData* const data = parity::Present(width_, height_);
            frame_ = data ? Copy(*data, width_, height_) : Frame{width_, height_, {}};
            options_seen_ |= frame_.Draws(kOptions);
            panel_seen_ |= frame_.Draws(kPanel);
            both_seen_ |= frame_.Draws(kOptions) && frame_.Draws(kPanel);
        }
    }

    // Of every frame since the last Forget(), not only of the one now.
    void Forget() { options_seen_ = panel_seen_ = both_seen_ = false; }
    bool options_seen() const { return options_seen_; }
    bool panel_seen() const { return panel_seen_; }
    bool both_seen() const { return both_seen_; }
    const Frame& now() const { return frame_; }
    bool captures() const { return parity::CapturesInput(); }

    // Frames until the fonts' texture stays, without which letters cannot be told.
    const Frame& Settled() {
        const auto texture = [] {
            const ImTextureData* const data = ImGui::GetIO().Fonts->TexData;
            return data ? data->UniqueID : -1;
        };
        Frames(2);
        for (int before = texture() - 1; before != texture();) {
            before = texture();
            Frames(2);
        }
        return frame_;
    }
    // What a player reads in a window: its own letters, then those of its scrolling part.
    std::string Read(std::string_view window) {
        const Frame& frame = Settled();
        std::string text;
        for (const List* list : {frame.Window(window), frame.ChildOf(window)}) {
            if (list) {
                text += Text(Letters(*list));
            }
        }
        return text;
    }
    bool Shows(std::string_view part) { return Tells(Read(kPanel), part); }
    // Everything on the selected row of the panel: its name, then its state.
    std::string Selected() {
        const List* const rows = Settled().ChildOf(kPanel);
        if (!rows) {
            return {};
        }
        const Bounds row = Painted(*rows, Selection());
        std::string text;
        for (const Letter& letter : Letters(*rows)) {
            const float middle = (letter.min.y + letter.max.y) * 0.5f;
            if (middle >= row.y0 && middle <= row.y1) {
                text += Utf8Of(letter.code);
            }
        }
        return text;
    }
    bool OnRow(std::string_view name) { return Selected().starts_with(WithoutSpaces(name)); }
    void GoTo(CheatId cheat) {
        for (int i = 0; i < CHEAT_COUNT; ++i) {
            Tap(SDL_SCANCODE_UP);
        }
        for (int i = 0; i < int(cheat); ++i) {
            Tap(SDL_SCANCODE_DOWN);
        }
    }
    // The middle of the first letter of a text the panel's rows show.
    std::optional<ImVec2> Where(std::string_view text) {
        const List* const rows = Settled().ChildOf(kPanel);
        if (!rows) {
            return std::nullopt;
        }
        const std::vector<Letter> letters = Letters(*rows);
        const std::string wanted = WithoutSpaces(text);
        for (size_t first = 0; first < letters.size(); ++first) {
            std::string from;
            for (size_t i = first; i < letters.size() && from.size() < wanted.size(); ++i) {
                from += Utf8Of(letters[i].code);
            }
            if (from == wanted) {
                return ImVec2((letters[first].min.x + letters[first].max.x) * 0.5f, (letters[first].min.y + letters[first].max.y) * 0.5f);
            }
        }
        return std::nullopt;
    }

private:
    static SDL_Keycode CodeOf(SDL_Scancode scancode) {
        switch (scancode) {
        case SDL_SCANCODE_RETURN: return SDLK_RETURN;
        case SDL_SCANCODE_ESCAPE: return SDLK_ESCAPE;
        case SDL_SCANCODE_SPACE: return SDLK_SPACE;
        case SDL_SCANCODE_E: return SDLK_E;
        case SDL_SCANCODE_Q: return SDLK_Q;
        case SDL_SCANCODE_Z: return SDLK_Z;
        default: return SDL_SCANCODE_TO_KEYCODE(scancode);
        }
    }

    int width_, height_;
    Frame frame_;
    bool options_seen_ = false, panel_seen_ = false, both_seen_ = false;
};

} // namespace menus
