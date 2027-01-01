// What the key of the Cheats menu has to do, asked of the real input, panel, settings and launcher page. A rule returns what is
// wrong, so that tsr-cheats-hotkey-counterproofs can ask the same of a defect. Nothing is shown.
#pragma once

#include "install_fixture.h"

#include <array>
#include <memory>
#include <set>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>

#include "cheats.h"
#include "cheats_page.h"
#include "drawn_text.h"
#include "headless_ui.h"
#include "options.h"
#include "settings.h"
#include "trg/launcher.h"
#include "trg/platform.h"
#include "tsr_keys.h"
#include "tsr_launcher.h"
#include "tsr_options_input.h"
#include "tsr_options_menu.h"
#include "tsr_options_ui.h"
#include "tsr_settings.h"

namespace hotkey {

using namespace fixture;
using namespace tsr;

using Problems = std::set<std::string>;
inline std::string Shown(const Problems& problems) {
    std::string text;
    for (const std::string& problem : problems) {
        text += (text.empty() ? "" : ", ") + problem;
    }
    return text.empty() ? "nothing" : text;
}

using Stored = std::array<int, CHEAT_COUNT>;
inline Stored StoredIn(const fs::path& ini) {
    Stored values{};
    tsr_cheats(Utf8(ini).c_str(), values.data());
    return values;
}
inline Stored InEffect() {
    Stored values;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        values[size_t(id)] = cheat_value(CheatId(id));
    }
    return values;
}

// Letters can be told only after the fonts' texture has stopped being replaced.
template <typename Frame> void DrawReadable(Frame&& frame) {
    const auto texture = [] {
        const ImTextureData* const data = ImGui::GetIO().Fonts->TexData;
        return data ? data->UniqueID : -1;
    };
    for (int before = texture() - 1; before != texture();) {
        before = texture();
        frame();
    }
}

// ------------------------------------------------------------------------ the game ---

inline constexpr uint32_t kPad = 7;
inline constexpr char kQuestion[] = "Your Meta-Chips become 999,999,999. This cannot be undone";

// The running game: its settings file as it was at the start, and what of the window's events reaches it.
class Play {
public:
    explicit Play(const fs::path& ini, float scale = 1.0f) : ui_({1920, 1080}, scale), ini_(ini) {
        const std::string font = Utf8(PathFromUtf8(TSR_SOURCE_DIR) / "gpu" / "third_party" / "fonts" / "DejaVuSans.ttf");
        REQUIRE(ImGui::GetIO().Fonts->AddFontFromFileTTF(font.c_str()) != nullptr);
        TsrSettings::Values& running = TsrSettings::Get();
        running.circle_confirms = false;
        running.window_mode_key = SDL_SCANCODE_F11;
        running.cheats_key = SDL_SCANCODE_F10;
        TsrSettings::Load(Utf8(ini));
        TsrOptionsUi::SettingsLoaded();
        cheats_start(StoredIn(ini).data());
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            cheat_set_unavailable(CheatId(id), nullptr);
        }
        max_chips_dismiss();
        for (int i = 0; i < 2 && open(); ++i) { // Escape closes either menu, after its question
            Tap(SDL_SCANCODE_ESCAPE);
        }
        SDL_Event unplugged{};
        unplugged.type = SDL_EVENT_GAMEPAD_REMOVED;
        unplugged.gdevice.which = kPad;
        Send(unplugged);
        Frames(2);
        REQUIRE(!open());
    }
    ~Play() { TsrSettings::Get().circle_confirms = false; }

    static bool open() { return TsrOptionsInput::Open(); }

    // Whether the game gets the event.
    bool Send(const SDL_Event& event) { return !TsrOptionsInput::HandleEvent(event, dialog); }
    bool Key(SDL_Scancode scancode, bool down, bool repeat = false) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = scancode;
        event.key.key = CodeOf(scancode);
        event.key.down = down;
        event.key.repeat = repeat;
        return Send(event);
    }
    // Pressed and let go; whether the game got any of it.
    bool Tap(SDL_Scancode scancode) {
        const bool pressed = Key(scancode, true);
        Frames(2);
        const bool released = Key(scancode, false);
        Frames(2);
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
    bool Tap(std::initializer_list<int> buttons) {
        bool reached = false;
        for (const bool down : {true, false}) {
            for (const int button : buttons) {
                reached |= Button(button, down);
            }
            Frames(2);
        }
        return reached;
    }
    void Focus(bool has) {
        SDL_Event event{};
        event.type = has ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
        Send(event);
        Frames(2);
    }
    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            ui_.Frame([] {
                if (open()) {
                    TsrOptionsInput::Frame();
                }
            });
        }
    }

    // What a player reads now.
    bool Shows(std::string_view part) {
        DrawReadable([this] { Frames(1); });
        std::string letters;
        for (ImGuiWindow* const window : ui_.context().Windows) {
            if (window->Active) {
                letters += LettersInView(*window);
            }
        }
        return Tells(letters, part);
    }
    // Whether a window of that name is what the last frame drew.
    bool Drawn(std::string_view name) const {
        for (const ImGuiWindow* const window : ui_.context().Windows) {
            if (window->Active && !window->Hidden && std::string_view(window->Name) == name) {
                return true;
            }
        }
        return false;
    }
    // The cheat panel, not the Options menu on whatever page.
    bool OnPanel() {
        DrawReadable([this] { Frames(1); });
        return open() && Drawn("##tsr_cheat_menu") && !Drawn("##tsr_options_menu");
    }
    int Menus() const {
        int count = 0;
        for (const ImGuiWindow* const window : ui_.context().Windows) {
            count += window->Active && !window->ParentWindow && !window->Hidden && std::string_view(window->Name) != "Debug##Default";
        }
        return count;
    }
    // The panel's list ends at its first and last row.
    void GoTo(CheatId cheat) {
        for (int i = 0; i < CHEAT_COUNT; ++i) {
            Tap(SDL_SCANCODE_UP);
        }
        for (int i = 0; i < int(cheat); ++i) {
            Tap(SDL_SCANCODE_DOWN);
        }
    }
    const fs::path& ini() const { return ini_; }

    bool dialog = false; // one of the game's own is on screen

private:
    static SDL_Keycode CodeOf(SDL_Scancode scancode) {
        switch (scancode) {
        case SDL_SCANCODE_RETURN: return SDLK_RETURN;
        case SDL_SCANCODE_ESCAPE: return SDLK_ESCAPE;
        case SDL_SCANCODE_Z: return SDLK_Z;
        default: return SDL_SCANCODE_TO_KEYCODE(scancode);
        }
    }

    HeadlessUi ui_;
    const fs::path ini_;
};

struct Folder {
    TempFolder folder;
    fs::path ini = folder.path() / "tsr.ini";
    explicit Folder(const std::string& text = {}) {
        if (!text.empty()) {
            Write(ini, text);
        }
    }
};

inline Problems Opens() {
    const Folder folder("# mine\ncheat_infinite_ep = 1\n");
    const std::string file = Read(folder.ini);
    Play play(folder.ini);
    const Stored before = InEffect();
    Problems problems;
    if (play.Key(SDL_SCANCODE_F10, true)) problems.insert("the press reaches the game");
    play.Frames(2);
    if (!play.OnPanel()) problems.insert("does not open");
    if (play.Menus() != 1) problems.insert("not one menu");
    if (play.Key(SDL_SCANCODE_F10, false)) problems.insert("the release reaches the game");
    play.Frames(2);
    if (!play.OnPanel()) problems.insert("closes when it is let go");
    if (InEffect() != before || max_chips_state() != MAX_CHIPS_IDLE) problems.insert("changes a cheat");
    if (Read(folder.ini) != file) problems.insert("writes the settings");
    return problems;
}

inline Problems Closes() {
    const Folder folder;
    Play play(folder.ini);
    const Stored before = InEffect();
    Problems problems;
    play.Tap(SDL_SCANCODE_F10);
    if (play.Tap(SDL_SCANCODE_F10)) problems.insert("the closing key reaches the game");
    if (play.open()) problems.insert("does not close");
    // What is held in the menu is let go there, and only then the game reads its input again.
    play.Tap(SDL_SCANCODE_F10);
    bool reached = play.Key(SDL_SCANCODE_DOWN, true);
    play.Frames(2);
    reached |= play.Key(SDL_SCANCODE_F10, true) || play.Key(SDL_SCANCODE_F10, false);
    play.Frames(3);
    if (!play.open()) problems.insert("the game reads a key still held in the menu");
    reached |= play.Key(SDL_SCANCODE_DOWN, false);
    play.Frames(3);
    if (reached) problems.insert("input of the menu reaches the game");
    if (play.open()) problems.insert("does not close");
    if (!play.Key(SDL_SCANCODE_Z, true)) problems.insert("the game gets nothing afterwards");
    play.Tap(SDL_SCANCODE_F10);
    reached = play.Key(SDL_SCANCODE_ESCAPE, true);
    play.Frames(20);
    if (!play.open()) problems.insert("the game reads Escape still held in the menu");
    reached |= play.Key(SDL_SCANCODE_ESCAPE, false);
    play.Frames(2);
    if (reached) problems.insert("Escape reaches the game");
    if (play.open()) problems.insert("Escape does not close");
    if (InEffect() != before) problems.insert("changes a cheat");
    return problems;
}

inline Problems HeldDown() {
    const Folder folder;
    Play play(folder.ini);
    Problems problems;
    play.Key(SDL_SCANCODE_F10, true);
    for (int i = 0; i < 12; ++i) {
        if (play.Key(SDL_SCANCODE_F10, true, true)) problems.insert("a repeat reaches the game");
        play.Frames(1);
        if (!play.open()) problems.insert("a repeat closes it");
    }
    play.Key(SDL_SCANCODE_F10, false);
    play.Tap(SDL_SCANCODE_F10);
    play.Key(SDL_SCANCODE_F10, true, true); // held since before the window had the focus
    play.Frames(2);
    if (play.open()) problems.insert("a repeat opens it");
    return problems;
}

// The key while no frame is drawn: before the first one, and while a loading transition holds them back.
inline Problems Stalled() {
    const Folder folder("# mine\n");
    const std::string file = Read(folder.ini);
    Play play(folder.ini);
    const Stored before = InEffect();
    Problems problems;
    const auto tap = [&] {
        const bool pressed = play.Key(SDL_SCANCODE_F10, true), released = play.Key(SDL_SCANCODE_F10, false);
        return pressed || released;
    };
    bool reached = tap();
    play.Frames(2);
    if (!play.OnPanel() || play.Menus() != 1) problems.insert("does not open");
    play.Tap(SDL_SCANCODE_F10);
    for (int i = 0; i < 3; ++i) reached |= tap(); // opened, closed, and nothing more while it closes
    play.Frames(3);
    if (play.open()) problems.insert("does not close");
    play.Tap(SDL_SCANCODE_F10);
    if (!play.OnPanel() || play.Menus() != 1) problems.insert("does not open afterwards");
    if (reached) problems.insert("the key reaches the game");
    if (InEffect() != before || max_chips_state() != MAX_CHIPS_IDLE || Read(folder.ini) != file) problems.insert("changes a cheat");
    return problems;
}

inline Problems Conflict() {
    Problems problems;
    const auto nothing_opens = [&](const char* text, SDL_Scancode key, const char* what) {
        const Folder folder(text);
        Play play(folder.ini);
        const bool reached = play.Tap(key);
        if (!reached || play.open()) problems.insert(std::string(what) + " loses its key");
    };
    nothing_opens("hotkey_cheats_menu = F11\n", SDL_SCANCODE_F11, "the display mode");
    nothing_opens("hotkey_cheats_menu = F2\n", SDL_SCANCODE_F2, "the frame counter");
    const std::string cross = tsr_key_actions[TSR_KEY_CROSS].ini_key;
    nothing_opens((cross + " = F10\n").c_str(), SDL_SCANCODE_F10, "a control set to F10 before there was a Cheats key");
    return problems;
}

// ------------------------------------------------------------------------ the launcher ---

class CheatsInLauncher {
public:
    explicit CheatsInLauncher(const fs::path& ini, float scale = 1.0f) : settings(ini), ui_({1280, 720}, scale) {
        trg::LauncherConfig config;
        config.settings = &settings;
        config.theme = trg::Theme::Midnight();
        config.fonts = trg::LoadSystemFonts(trg::layout::kTextBody);
        trg::Page page;
        page.name = PageName(PageId::kCheats);
        page.blurb = "Off until you turn them on.";
        page.draw = [](trg::Ui& ui) { CheatsPage(ui, &SupportedBuilds().front()); };
        config.pages.push_back(std::move(page));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }
    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            ui_.Frame([this] { launcher_->Frame(); });
        }
    }
    // Without scrolling.
    bool Shows(std::string_view part) {
        DrawReadable([this] { Frames(1); });
        std::string letters;
        for (ImGuiWindow* const window : ui_.context().Windows) {
            if (window->Active) {
                letters += LettersInView(*window);
            }
        }
        return Tells(letters, part);
    }

    LauncherSettings settings;

private:
    HeadlessUi ui_;
    std::unique_ptr<trg::Launcher> launcher_;
};

inline std::string HowTo(const std::string& key) {
    return "Press " + key + " while playing to open or close the Cheats menu. You can also access Cheats from the Options menu with F1 or L3 + R3 on a "
                            "controller.";
}
inline Problems Description() {
    const Folder folder;
    CheatsInLauncher page(folder.ini);
    Problems problems;
    if (!page.Shows(HowTo("F10"))) problems.insert("the key is not explained");
    SetKey(page.settings, TSR_KEY_HOTKEY_CHEATS, SDL_SCANCODE_F8);
    if (!page.Shows(HowTo("F8")) || page.Shows("F10")) problems.insert("another key is not told");
    SetKey(page.settings, TSR_KEY_HOTKEY_CHEATS, SDL_SCANCODE_F11);
    if (page.Shows("Press F11 while playing") || !page.Shows("F11 is also the key of Window mode")) problems.insert("a taken key is not told");
    ResetKeys(page.settings);
    if (!page.Shows(HowTo("F10"))) problems.insert("the default is not told again");
    return problems;
}

} // namespace hotkey
