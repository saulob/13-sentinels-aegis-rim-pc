// Issue 8: Japanese Menu Buttons, from the settings file to the button the game accepts and the icon it draws. The locator,
// the system service, the pad, the save dialogs and the dialog input are the port's own code. With the real boot images
// the game's own key setup and icon picker run here too; without them made-up images stand in, and the scenarios that
// need the real code say so. No window, no controller; what the prompts look like on screen needs a running game.
#include "edition_lab.h"
#include "feature_lab.h"

#include <array>
#include <deque>
#include <set>

#include <SDL3/SDL.h>

#include "controller_prompts.h"
#include "menu_buttons.h"
#include "menu_buttons_guest.h"
#include "menu_code_lab.h"
#include "settings.h"
#include "test_pages.h"
#include "tsr_dialog_input.h"
#include "tsr_keys.h"
#include "tsr_launcher.h"
#include "tsrgpu.h"

extern "C" void runtime_set_enter_button(int circle_confirms);

using namespace edition;

namespace {

#define GUEST __attribute__((sysv_abi))

constexpr uint32_t kUp = 0x10, kDown = 0x40, kTriangle = 0x1000, kCircle = 0x2000, kCross = 0x4000, kSquare = 0x8000;
constexpr int kA = SDL_GAMEPAD_BUTTON_SOUTH, kB = SDL_GAMEPAD_BUTTON_EAST, kX = SDL_GAMEPAD_BUTTON_WEST, kY = SDL_GAMEPAD_BUTTON_NORTH;
constexpr char kOff[] = "japanese_menu_buttons = 0\n", kOn[] = "japanese_menu_buttons = 1\n";
constexpr char kUsaKey[] = "CUSA19610-1.00";

template <typename Function> Function Service(const char* name) {
    const auto function = reinterpret_cast<Function>(guest_service(name));
    if (!function) {
        throw std::runtime_error(std::string("no service ") + name);
    }
    return function;
}

// ---------------------------------------------------- the window and overlay ---

// What gpu/shim's window and overlay keep and draw, driven by the same dialog input code.
struct Dialogs {
    bool circle_confirms = false;
    uint32_t (*list_input)() = nullptr;
    TsrDialog::Bindings pad = nullptr, keys = nullptr;
    TsrDialog::ListPoll poll;
    bool text_open = false, list_open = false;
    uint32_t opened = 0;
    int text_state = 0, list_result = -1, index = 0;
    std::string text;
    std::vector<std::string> items;

    void Finish(TsrDialog::Answer answer) {
        if (text_open && answer != TsrDialog::Answer::None) {
            text_state = answer == TsrDialog::Answer::Accept ? 1 : 2;
            text_open = false;
        }
    }
    void Step(const TsrDialog::ListStep& step) {
        if (list_open) {
            list_result = TsrDialog::ApplyStep(step, static_cast<int>(items.size()), index);
            list_open = list_result == -1;
        }
    }
    void Poll() {
        if (list_open) {
            Step(poll.Poll(list_input(), static_cast<int64_t>(guest_clock_us / 1000), circle_confirms));
        } else {
            poll.Closed();
        }
    }
    void Key(SDL_Keycode key, bool repeat) {
        if (list_open) {
            Step(TsrDialog::ListKey(key, repeat, keys(SDL_SCANCODE_SPACE) != 0));
        } else {
            Finish(TsrDialog::TextEntryKey(key, repeat));
        }
    }
    void PadButton(int button) { Finish(TsrDialog::AnswerOf(TsrDialog::PadBits(button, pad), circle_confirms)); }
};
Dialogs dialogs;

} // namespace

extern "C" {
int tsrgpu_text_input_begin(const char* initial, const char*) {
    dialogs.text = initial;
    dialogs.text_state = 0;
    dialogs.text_open = true;
    ++dialogs.opened;
    return 1;
}
int tsrgpu_text_input_poll(char* out, uint64_t size) {
    std::snprintf(out, size, "%s", dialogs.text.c_str());
    return dialogs.text_state;
}
int tsrgpu_choice_begin(const char*, const char* const* items, const char* const*, int count, int focus) {
    dialogs.items.assign(items, items + count);
    dialogs.index = focus;
    dialogs.list_result = -1;
    dialogs.list_open = true;
    ++dialogs.opened;
    return 1;
}
int tsrgpu_choice_poll(void) {
    dialogs.Poll();
    return dialogs.list_result;
}
void tsrgpu_choice_set_input(uint32_t (*buttons)(void)) { dialogs.list_input = buttons; }
void tsrgpu_dialog_set_bindings(uint32_t (*pad_button)(int), uint32_t (*key)(int)) {
    dialogs.pad = pad_button;
    dialogs.keys = key;
}
int tsrgpu_overlay_captures_input(void) { return dialogs.text_open || dialogs.list_open; }
uint32_t tsrgpu_overlay_captures(void) { return dialogs.opened; }
}

namespace {

// ------------------------------------------------------------ made-up images ---

struct Sites {
    const char* build;
    MenuCode code;
};
constexpr Sites kSites[] = {
    {"CUSA19610-1.00", {false, 0x629950, 0x3f160, 0x42192, 0x6f41e0, 0x7ed10, 0x7eedc, 0x600000}},
    {"CUSA19610-1.01", {false, 0x62af50, 0x3f250, 0x425b2, 0x6f6530, 0x7f6b0, 0x7f87c, 0x600000}},
    {"CUSA19610-1.02", {true, 0x560110, 0x43160, 0x45f12, 0x6a4660, 0x800c0, 0x803c9, 0x600000}},
    {"CUSA10602-1.00", {false, 0x5be530, 0x3fc40, 0x42ca2, 0x687e20, 0x7c7b0, 0x7c97d, 0x600000}},
    {"CUSA10602-1.03", {false, 0x629190, 0x3ef60, 0x41f42, 0x6f4910, 0x7ea60, 0x7ec2c, 0x600000}},
    {"CUSA10602-1.04", {true, 0x55e3a0, 0x42e40, 0x45b92, 0x6a2890, 0x7fab0, 0x7fdb9, 0x600000}},
    {"CUSA18093-1.00", {false, 0x630900, 0x41a80, 0x44a62, 0x6fac00, 0x812c0, 0x8148c, 0x600000}},
};

const MenuCode& CodeOf(std::string_view key) {
    for (const Sites& sites : kSites) {
        if (key == sites.build) {
            return sites.code;
        }
    }
    throw std::runtime_error("no sites of " + std::string(key));
}

void PutHex(std::vector<uint8_t>& image, size_t at, std::string_view hex) {
    const std::vector<uint8_t> bytes = FromHex(hex);
    std::copy(bytes.begin(), bytes.end(), image.begin() + std::ptrdiff_t(at));
}
void Put32(std::vector<uint8_t>& image, size_t at, uint32_t value) { std::memcpy(image.data() + at, &value, 4); }
void WriteInto(std::vector<uint8_t>& image, const MenuCode& code) {
    WriteMenuCode(code, {[&](size_t at, std::string_view hex) { PutHex(image, at, hex); },
                         [&](size_t at, uint32_t value) { Put32(image, at, value); }});
}
const std::vector<uint8_t>& MadeUp(std::string_view key) {
    static std::map<std::string, std::vector<uint8_t>, std::less<>> images;
    std::vector<uint8_t>& image = images[std::string(key)];
    if (image.empty()) {
        image.assign(0x700000, 0xCC);
        WriteInto(image, CodeOf(key));
    }
    return image;
}

std::string Why(const std::vector<uint8_t>& image, const char* key) {
    char why[160] = "";
    const MenuButtonsLocate found = menu_buttons_locate(image.data(), image.size(), key, nullptr, why, sizeof(why));
    return found == MENU_BUTTONS_FOUND ? "found" : found == MENU_BUTTONS_UNKNOWN_BUILD ? "unknown build" : why;
}

// -------------------------------------------------------------- one run of the port ---

using Param = int32_t(GUEST*)(int32_t, int32_t*);
int32_t EnterButton() {
    int32_t value = -1;
    CHECK(Service<Param>("fZo48un7LK4#libSceSystemService")(1000, &value) == 0);
    return value;
}

struct Ini {
    TempFolder temp;
    fs::path file = temp.path() / "user" / "tsr.ini";
    Ini() = default;
    explicit Ini(std::string_view text) { Write(file, text); }
    std::string path() const { return Utf8(file); }
};

// The loader's startup for this option, then a game that takes Confirm and Cancel from the system's setting, as the key
// setup of every build does (scenarios 51 to 59 run it).
class Run {
public:
    explicit Run(const std::string& ini, const char* key = kUsaKey, const char* pad_map = nullptr, const char* key_map = nullptr)
        : file_(ini) {
        Start(MadeUp(key ? key : kUsaKey), key, pad_map, key_map);
    }
    Run(const std::string& ini, const std::vector<uint8_t>& image, const char* key) : file_(ini) { Start(image, key, nullptr, nullptr); }

    void Down(int button) {
        guest_pads[0].buttons[button] = 1;
        dialogs.PadButton(button);
    }
    void Up(int button) { guest_pads[0].buttons[button] = 0; }
    void KeyDown(SDL_Scancode code, SDL_Keycode key, bool repeat = false) {
        guest_keys[code] = true;
        dialogs.Key(key, repeat);
    }
    void KeyUp(SDL_Scancode code) { guest_keys[code] = false; }
    void Frames(int count = 2) {
        for (int i = 0; i < count; ++i) {
            dialogs.Poll();
            const uint32_t bits = guest_pad_read(), pressed = bits & ~seen_;
            seen_ = bits;
            confirms += (pressed & confirm_) != 0;
            cancels += (pressed & cancel_) != 0;
        }
    }
    void Press(int button, int frames = 2) {
        Down(button);
        Frames(frames);
        Up(button);
        Frames();
    }
    void Type(SDL_Scancode code, SDL_Keycode key) {
        KeyDown(code, key);
        Frames();
        KeyUp(code);
        Frames();
    }
    // Confirms and cancels since the last call.
    std::pair<int, int> Took() { return {std::exchange(confirms, 0), std::exchange(cancels, 0)}; }
    uint32_t bits() const { return seen_; }

    int effective = 0, confirms = 0, cancels = 0;

private:
    void Start(const std::vector<uint8_t>& image, const char* key, const char* pad_map, const char* key_map) {
        const std::string path = file_.path();
        effective = menu_buttons_select(image.data(), image.size(), key, tsr_japanese_menu_buttons(path.c_str()));
        runtime_set_enter_button(effective);
        dialogs = {};
        dialogs.circle_confirms = effective != 0;
        guest_pad_start(path.c_str(), pad_map, key_map);
        guest_pads[0].connected = 1;
        const bool circle = EnterButton() == 0;
        confirm_ = circle ? kCircle : kCross;
        cancel_ = circle ? kCross : kCircle;
        Frames();
    }

    Ini file_;
    uint32_t confirm_ = 0, cancel_ = 0, seen_ = 0;
};

using Counts = std::pair<int, int>;
constexpr Counts kNothing{0, 0}, kConfirmed{1, 0}, kCancelled{0, 1};

const char* Layout(bool on) { return on ? kOn : kOff; }
int AcceptButton(bool on) { return on ? kB : kA; }
int CancelButton(bool on) { return on ? kA : kB; }
template <typename Test> void BothLayouts(Test&& test) {
    for (const bool on : {false, true}) {
        const About layout(on ? "Japanese Menu Buttons on" : "Japanese Menu Buttons off");
        test(on);
    }
}

// ------------------------------------------------------------ the game's dialogs ---

// A save list of three saves through sceSaveDataDialog.
class SaveList {
public:
    SaveList() {
        Service<int32_t(GUEST*)()>("sceSaveDataDialogTerminate")();
        CHECK(Service<int32_t(GUEST*)()>("sceSaveDataDialogInitialize")() == 0);
        const uint32_t list_mode = 1, load = 2, count = 3;
        const char* names = names_[0].data();
        const unsigned char* items = items_.data();
        std::snprintf(names_[0].data(), 32, "SAVE0");
        std::snprintf(names_[1].data(), 32, "SAVE1");
        std::snprintf(names_[2].data(), 32, "SAVE2");
        std::memcpy(items_.data() + 16, &names, 8);
        std::memcpy(items_.data() + 24, &count, 4);
        std::memcpy(param_.data() + 52, &list_mode, 4);
        std::memcpy(param_.data() + 56, &load, 4);
        std::memcpy(param_.data() + 72, &items, 8);
        CHECK(Service<int32_t(GUEST*)(const unsigned char*)>("sceSaveDataDialogOpen")(param_.data()) == 0);
    }
    bool Open() { return Service<int32_t(GUEST*)()>("sceSaveDataDialogUpdateStatus")() == 2; }
    // The chosen save's folder, or "cancelled".
    std::string Result() {
        std::array<unsigned char, 72> result{};
        std::array<char, 32> name{};
        char* out = name.data();
        std::memcpy(result.data() + 16, &out, 8);
        CHECK(!Open());
        CHECK(Service<int32_t(GUEST*)(unsigned char*)>("sceSaveDataDialogGetResult")(result.data()) == 0);
        int32_t outcome = 0;
        std::memcpy(&outcome, result.data() + 4, 4);
        CHECK((outcome == 1) == !name[0]);
        return outcome ? "cancelled" : name.data();
    }

private:
    std::array<std::array<char, 32>, 3> names_{};
    std::array<unsigned char, 64> items_{};
    std::array<unsigned char, 160> param_{};
};

// The name entry through sceImeDialog; "cancelled" or the text.
class NameEntry {
public:
    NameEntry() {
        Service<int32_t(GUEST*)()>("sceImeDialogTerm")();
        std::copy_n(u"Juro", 5, text_.begin());
        const char16_t* buffer = text_.data();
        const uint32_t length = 16;
        std::memcpy(param_.data() + 36, &length, 4);
        std::memcpy(param_.data() + 40, &buffer, 8);
        CHECK(Service<int32_t(GUEST*)(const void*, const void*)>("sceImeDialogInit")(param_.data(), nullptr) == 0);
    }
    bool Open() { return Service<int32_t(GUEST*)()>("sceImeDialogGetStatus")() == 1; }
    std::string Result() {
        CHECK(!Open());
        uint32_t status = 9;
        CHECK(Service<int32_t(GUEST*)(uint32_t*)>("sceImeDialogGetResult")(&status) == 0);
        if (status) {
            return "cancelled";
        }
        std::string text;
        for (const char16_t* c = text_.data(); *c; ++c) {
            text += static_cast<char>(*c);
        }
        return text;
    }

private:
    std::array<char16_t, 17> text_{};
    alignas(8) std::array<unsigned char, 104> param_{};
};

// "Overwrite?" in the game's own menu: Confirm overwrites, Cancel leaves the save as it is.
struct OverwriteQuestion {
    Run& run;
    std::string save = "old";
    void Press(int button) {
        run.Took();
        run.Press(button);
        const Counts took = run.Took();
        save = took.first && !took.second ? "new" : save;
    }
};

// ------------------------------------------------------------- what a player observes ---

struct Observed {
    int confirm = -1, cancel = -1;           // controller buttons in the game's menus
    int accept = -1, dismiss = -1;           // and in the port's dialogs
    std::array<uint32_t, 4> face{};          // PS4 bits of A, B, X and Y in a fight
    std::string hint;                        // the port's dialog text
};
Observed Observe(Run& run) {
    Observed seen;
    constexpr int kFace[] = {kA, kB, kX, kY};
    for (size_t i = 0; i < std::size(kFace); ++i) {
        run.Took();
        run.Down(kFace[i]);
        run.Frames();
        seen.face[i] = run.bits();
        run.Up(kFace[i]);
        run.Frames();
        const Counts took = run.Took();
        seen.confirm = took.first ? kFace[i] : seen.confirm;
        seen.cancel = took.second ? kFace[i] : seen.cancel;
        NameEntry entry;
        run.Frames();
        run.Press(kFace[i]);
        if (!entry.Open()) {
            (entry.Result() == "cancelled" ? seen.dismiss : seen.accept) = kFace[i];
        } else {
            run.Type(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            CHECK(!entry.Open());
        }
    }
    seen.hint = TsrDialog::TextEntryHint(dialogs.circle_confirms);
    return seen;
}

// What is wrong for a player who chose this layout, judged from what they observe alone.
std::set<std::string> Faults(const Observed& seen, bool on) {
    std::set<std::string> faults;
    const int accept = AcceptButton(on), cancel = CancelButton(on);
    if (seen.confirm != accept || seen.cancel != cancel) faults.insert("menu");
    if (seen.accept != accept || seen.dismiss != cancel) faults.insert("dialog");
    if (seen.confirm == seen.dismiss || seen.cancel == seen.accept) faults.insert("divergence");
    if (seen.face != std::array<uint32_t, 4>{kCross, kCircle, kSquare, kTriangle}) faults.insert("combat");
    if ((seen.hint.find("Circle (B) = OK") != std::string::npos) != (seen.accept == kB)) faults.insert("prompt");
    return faults;
}
using Set = std::set<std::string>;

// --------------------------------------------------------------- the real images ---

constexpr const char* kBuildKeys[] = {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02", "CUSA19620-1.00", "CUSA19620-1.01",
                                      "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"};
constexpr char kNoImages[] = "no real boot image is here (cache\\test-images or TSR_TEST_IMAGES), so the game's own code did not run";

std::string RealBoot(const char* key) { return ReadWhole(RealImages() / key / "boot.bin"); }
std::string CodeKeyOf(const char* key) { return CodeBuildKey(Find(SupportedBuilds(), key)); }

bool unexpected_import = false;
GUEST uint64_t Unexpected() {
    unexpected_import = true;
    return 0;
}
GUEST void* GuestCopy(void* to, const void* from, uint64_t size) { return std::memcpy(to, from, size); }

struct Entry {
    int32_t id, action, primary, secondary, key, unused;
    bool operator==(const Entry&) const = default;
};
using KeyTable = std::array<Entry, 0x22>;
constexpr int kConfirmEntry = 0x20, kCancelEntry = 0x21, kCircleAction = 1, kCrossAction = 2;
constexpr int kConfirmIcon = 0x64, kCancelIcon = 0x65;

// What the game's own code does with each layout (0 Off, 1 On), run once for each real image.
struct GameFacts {
    bool present = false;
    std::string code_key, why;
    std::array<int, 2> effective{};
    std::array<KeyTable, 2> keys{};
    std::array<std::array<int, 0x66>, 2> icons{};
    bool repeats = true, untouched = true, imports_expected = true;
    CodeSurvey survey{};

    int Icon(bool on, int id) const { return icons[on][size_t(id)]; }
};

// The game's executable with its imports bound to the port's services, as the loader leaves it.
class Game {
public:
    Game(const std::string& boot, const MenuCode& code) : code_(code) {
        const auto word = [&](size_t at) { return ValueAt<uint64_t>(boot, at); };
        const uint64_t segments = word(24), relocations = word(32), imports = word(40);
        size_ = word(8);
        size_t at = 96;
        at += 8 + word(at) * 56;
        at += 8 + word(at) * 24 + segments * 24;
        const size_t names = at, table = names + imports * 128;
        REQUIRE(table + relocations * 32 + size_ == boot.size());
        plain.assign(boot.end() - std::ptrdiff_t(size_), boot.end());
        pages_ = test_pages(size_, 1);
        REQUIRE(pages_ != nullptr);
        std::memcpy(pages_, plain.data(), size_);
        for (uint64_t i = 0; i < relocations; ++i) {
            const size_t entry = table + i * 32;
            const uint64_t target = word(entry), kind = word(entry + 8), value = word(entry + 16);
            const uint64_t address = kind == 0   ? reinterpret_cast<uint64_t>(pages_) + value
                                     : kind == 2 ? reinterpret_cast<uint64_t>(data_.data())
                                                 : Bound(boot.c_str() + names + value * 128);
            std::memcpy(pages_ + target, &address, 8);
        }
    }
    ~Game() {
        if (pages_) {
            test_pages_free(pages_, size_);
        }
    }
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    KeyTable Keys() {
        constexpr uint32_t kSetupStart = 0x392; // from the function's first byte to its call of the layout test
        object_.fill(0);
        reinterpret_cast<void(GUEST*)(void*)>(pages_ + code_.setup - kSetupStart)(object_.data());
        KeyTable keys;
        std::memcpy(keys.data(), reinterpret_cast<const uint8_t*>(object_.data()) + (code_.late ? 0x100 : 0xe0), sizeof(keys));
        return keys;
    }
    int Icon(int id) { return reinterpret_cast<int(GUEST*)(int)>(pages_ + code_.picker)(id); }
    std::string Hash() const { return Sha256({reinterpret_cast<const char*>(pages_), size_}); }

    std::vector<uint8_t> plain; // as the loader reads it, before the relocations

private:
    static uint64_t Bound(const char* name) {
        if (std::string_view(name) == "Q3VBxCXhUHs#libc") {
            return reinterpret_cast<uint64_t>(&GuestCopy);
        }
        void* service = guest_service(name);
        return service ? reinterpret_cast<uint64_t>(service) : reinterpret_cast<uint64_t>(&Unexpected);
    }

    MenuCode code_;
    uint64_t size_ = 0;
    uint8_t* pages_ = nullptr;
    alignas(16) std::array<uint64_t, 0x400> object_{};
    std::array<uint64_t, 0x200> data_{};
};

GameFacts Examine(const char* key) {
    GameFacts facts;
    facts.code_key = CodeKeyOf(key);
    const std::string boot = RealBoot(key);
    if (boot.size() < 128 || !boot.starts_with(kBootImageMagic)) {
        return facts;
    }
    Game game(boot, CodeOf(facts.code_key));
    facts.present = true;
    facts.why = Why(game.plain, facts.code_key.c_str());
    menu_buttons_survey(game.plain.data(), game.plain.size(), &facts.survey);
    const std::string plain = Sha256({reinterpret_cast<const char*>(game.plain.data()), game.plain.size()}), linked = game.Hash();
    unexpected_import = false;
    for (int start = 0; start < 6; ++start) {
        const size_t on = size_t(start % 2);
        if (start < 2) {
            facts.effective[on] = menu_buttons_select(game.plain.data(), game.plain.size(), facts.code_key.c_str(), int(on));
        }
        runtime_set_enter_button(facts.effective[on]);
        const KeyTable keys = game.Keys();
        std::array<int, 0x66> icons{};
        for (size_t id = 0; id < icons.size(); ++id) {
            icons[id] = game.Icon(int(id));
        }
        if (start < 2) {
            facts.keys[on] = keys;
            facts.icons[on] = icons;
        }
        facts.repeats = facts.repeats && facts.keys[on] == keys && facts.icons[on] == icons;
    }
    facts.imports_expected = !unexpected_import;
    facts.untouched = game.Hash() == linked && Sha256({reinterpret_cast<const char*>(game.plain.data()), game.plain.size()}) == plain;
    return facts;
}
const GameFacts& FactsOf(const char* key) {
    static std::map<std::string, GameFacts> known;
    const auto found = known.find(key);
    return found != known.end() ? found->second : known.emplace(key, Examine(key)).first->second;
}

template <typename Test> void OnGame(const char* key, Test&& test) {
    const About build(key);
    const GameFacts& game = FactsOf(key);
    if (!game.present) {
        Skip(std::string(key) + ": " + kNoImages);
        return;
    }
    CHECK(game.effective[0] == 0 && game.effective[1] == 1 && game.imports_expected);
    test(game);
}
template <typename Test> void OnEveryGame(Test&& test) {
    for (const char* key : kBuildKeys) {
        OnGame(key, test);
    }
}

// The button a Confirm or Cancel entry stands for, by the entry of the button itself.
int ButtonOf(const KeyTable& keys, int entry) {
    const Entry &wanted = keys[size_t(entry)], &circle = keys[kCircleAction], &cross = keys[kCrossAction];
    const auto same = [&](const Entry& button) { return wanted.primary == button.primary && wanted.key == button.key; };
    CHECK(same(circle) != same(cross));
    return same(circle) ? kCircleAction : kCrossAction;
}
// The icons of Circle and Cross themselves have the ids 0 and 1.
int IconButton(const GameFacts& game, bool on, int id) {
    const int icon = game.Icon(on, id), circle = game.Icon(on, 0), cross = game.Icon(on, 1);
    CHECK(circle != cross && (icon == circle || icon == cross));
    return icon == circle ? kCircleAction : kCrossAction;
}

// ------------------------------------------------------------------- settings ---

int Saved(std::string_view text) { return tsr_japanese_menu_buttons(Ini(text).path().c_str()); }

void MissingSetting() {
    CHECK(tsr_japanese_menu_buttons(Ini().path().c_str()) == 0);
    CHECK(tsr_japanese_menu_buttons("") == 0 && tsr_japanese_menu_buttons(nullptr) == 0);
    CHECK(Saved("") == 0);
}
void OldFile() {
    const Ini ini("# 13 Sentinels: Aegis Rim user settings\nskip_intro = 1\ncontroller_icons = xbox\nkey_cross = x\n");
    CHECK(tsr_japanese_menu_buttons(ini.path().c_str()) == 0);
    LauncherSettings settings(ini.file);
    CHECK(!settings.Has(kJapaneseMenuButtonsKey) && settings.Get(kSkipIntroKey) == "1");
    settings.Set(kJapaneseMenuButtonsKey, "1");
    CHECK(settings.Save());
    const std::string text = Read(ini.file);
    CHECK(Has(text, "skip_intro = 1") && Has(text, "controller_icons = xbox") && Has(text, "key_cross = x"));
    CHECK(tsr_japanese_menu_buttons(ini.path().c_str()) == 1);
}
void InvalidValues() {
    for (const char* value : {"", "2", "-1", "circle", "01"}) {
        const About text(value);
        CHECK(Saved(std::string("japanese_menu_buttons = ") + value + "\n") == 0);
    }
    CHECK(IsValidSetting(kJapaneseMenuButtonsKey, "0") && IsValidSetting(kJapaneseMenuButtonsKey, "1"));
    CHECK(!IsValidSetting(kJapaneseMenuButtonsKey, "2"));
}
void Persistence() {
    const Ini ini;
    for (const char* value : {"1", "0", "1"}) {
        LauncherSettings settings(ini.file);
        settings.Set(kJapaneseMenuButtonsKey, value);
        CHECK(settings.Save());
        CHECK(LauncherSettings(ini.file).Get(kJapaneseMenuButtonsKey) == value);
        CHECK(tsr_japanese_menu_buttons(ini.path().c_str()) == (*value == '1'));
    }
}
void ResetToDefaults() {
    const Ini ini("japanese_menu_buttons = 1\ncontroller_icons = xbox\n");
    LauncherSettings settings(ini.file);
    settings.ResetToDefaults();
    CHECK(settings.Save());
    CHECK(tsr_japanese_menu_buttons(ini.path().c_str()) == 0);
    CHECK(LauncherSettings(ini.file).Get(kControllerIconsKey) == "xbox");
}
void Restart() {
    const Ini ini(kOn);
    for (int start = 0; start < 3; ++start) {
        CHECK(tsr_japanese_menu_buttons(ini.path().c_str()) == 1);
    }
    LauncherSettings settings(ini.file);
    settings.Set(kJapaneseMenuButtonsKey, "0"); // the running game keeps what it started with; the next start reads this
    CHECK(tsr_japanese_menu_buttons(ini.path().c_str()) == 1);
    CHECK(settings.Save());
    CHECK(tsr_japanese_menu_buttons(ini.path().c_str()) == 0);
}
void LauncherDisabled() {
    Run run(std::string("show_launcher = 0\n") + kOn);
    CHECK(run.effective == 1);
    run.Press(kB);
    CHECK(run.Took() == kConfirmed);
    CHECK(!LauncherWanted(true, false, false, false));
}
void IconsAreIndependent() {
    for (const char* style : {"playstation", "xbox"}) {
        BothLayouts([&](bool on) {
            Run run("controller_icons = " + std::string(style) + "\n" + Layout(on));
            CHECK(Faults(Observe(run), on).empty());
        });
    }
    const Ini ini("controller_icons = xbox\n");
    LauncherSettings settings(ini.file);
    settings.Set(kJapaneseMenuButtonsKey, "1");
    CHECK(settings.Get(kControllerIconsKey) == "xbox");
    settings.Set(kControllerIconsKey, "playstation");
    CHECK(settings.Get(kJapaneseMenuButtonsKey) == "1");
}

// ------------------------------------------------------------------ behaviour ---

void Presses(bool on, int button, Counts expected, uint16_t vendor = 0x054c) {
    Run run(Layout(on));
    guest_pads[0].vendor = vendor;
    run.Press(button);
    CHECK(run.Took() == expected);
}
void WrongButtons() {
    BothLayouts([](bool on) {
        for (int button = 0; button < SDL_GAMEPAD_BUTTON_TOUCHPAD; ++button) {
            if (button != kA && button != kB) {
                Presses(on, button, kNothing);
            }
        }
        for (const int button : {kX, kY, int(SDL_GAMEPAD_BUTTON_START), int(SDL_GAMEPAD_BUTTON_DPAD_LEFT)}) {
            Run run(Layout(on));
            NameEntry entry;
            run.Press(button);
            CHECK(entry.Open());
            run.Type(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            SaveList list;
            run.Press(button);
            CHECK(list.Open());
        }
    });
}
void PressAndRelease() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        run.Down(AcceptButton(on));
        run.Frames();
        CHECK(run.Took() == kConfirmed);
        run.Up(AcceptButton(on));
        run.Frames();
        CHECK(run.Took() == kNothing);
    });
}
void Held() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        run.Press(AcceptButton(on), 120);
        CHECK(run.Took() == kConfirmed);
        SaveList list;
        run.Frames();
        run.Press(SDL_GAMEPAD_BUTTON_DPAD_DOWN, 20); // 320 ms: not yet a repeat
        CHECK(dialogs.index == 1);
        run.Press(CancelButton(on), 120);
        CHECK(list.Result() == "cancelled" && run.Took() == kNothing);
    });
}
void HeldWhileOpening() {
    BothLayouts([](bool on) {
        for (const int button : {AcceptButton(on), CancelButton(on)}) {
            Run run(Layout(on));
            run.Down(button);
            run.Frames();
            SaveList list;
            run.Frames(60);
            CHECK(list.Open());
            run.Up(button);
            run.Frames();
            CHECK(list.Open());
            run.Press(button);
            CHECK(list.Result() == (button == AcceptButton(on) ? "SAVE0" : "cancelled"));
        }
    });
    Run run(kOff);
    run.KeyDown(SDL_SCANCODE_SPACE, SDLK_SPACE); // the default key of Cross, which opened the list
    SaveList list;
    run.KeyDown(SDL_SCANCODE_SPACE, SDLK_SPACE, true);
    run.KeyDown(SDL_SCANCODE_RETURN, SDLK_RETURN, true);
    run.Frames(30);
    CHECK(list.Open());
}
void HeldWhileClosing(bool cancel) {
    BothLayouts([&](bool on) {
        const int button = cancel ? CancelButton(on) : AcceptButton(on);
        for (const bool text : {false, true}) {
            Run run(Layout(on));
            std::optional<SaveList> list;
            std::optional<NameEntry> entry;
            if (text) {
                entry.emplace();
            } else {
                list.emplace();
            }
            run.Frames();
            run.Down(button);
            run.Frames(60);
            CHECK(!tsrgpu_overlay_captures_input());
            CHECK(run.Took() == kNothing); // still held: the game must not see the press that closed the dialog
            run.Up(button);
            run.Frames();
            CHECK(run.Took() == kNothing);
            run.Press(button);
            CHECK(run.Took() == (cancel ? kCancelled : kConfirmed));
        }
    });
}
void NoDuplicateConfirm() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        SaveList list;
        run.Frames();
        run.Press(AcceptButton(on));
        CHECK(list.Result() == "SAVE0" && run.Took() == kNothing);
        SaveList next;
        run.Frames(10);
        CHECK(next.Open());
        for (int press = 0; press < 3; ++press) {
            run.Press(AcceptButton(on));
        }
        CHECK(next.Result() == "SAVE0" && run.Took() == Counts(2, 0));
    });
}

// -------------------------------------------------------------------- prompts ---

void DrawnPrompts(const char* style, bool on) {
    Run run("controller_icons = " + std::string(style) + "\n" + Layout(on));
    CHECK(run.effective == int(on));
    const std::string text = TsrDialog::TextEntryHint(run.effective), list = TsrDialog::ListHint(run.effective);
    CHECK(text == (on ? "Controller: Circle (B) = OK, Cross (A) = cancel" : "Controller: Cross (A) = OK, Circle (B) = cancel"));
    CHECK(Has(list, on ? "Enter or Circle (B): OK" : "Enter or Cross (A): OK"));
    CHECK(Has(list, on ? "Esc or Cross (A): cancel" : "Esc or Circle (B): cancel"));
    OnEveryGame([&](const GameFacts& game) {
        CHECK(IconButton(game, on, kConfirmIcon) == (on ? kCircleAction : kCrossAction));
        CHECK(IconButton(game, on, kCancelIcon) == (on ? kCrossAction : kCircleAction));
    });
}
void DrawnIsAccepted() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        CHECK(!Faults(Observe(run), on).contains("prompt"));
        OnEveryGame([&](const GameFacts& game) {
            CHECK(ButtonOf(game.keys[on], kConfirmEntry) == IconButton(game, on, kConfirmIcon));
            CHECK(ButtonOf(game.keys[on], kCancelEntry) == IconButton(game, on, kCancelIcon));
        });
    });
}
void RepeatedToggling() {
    for (int start = 0; start < 6; ++start) {
        const bool on = start % 2;
        Run run(Layout(on));
        CHECK(Faults(Observe(run), on).empty());
    }
    OnEveryGame([](const GameFacts& game) { CHECK(game.repeats && game.keys[0] != game.keys[1]); });
}
void StyleIsIndependent() {
    // The Xbox icons are painted in archives; nothing they touch says which button confirms.
    for (const GameBuild& build : SupportedBuilds()) {
        const std::optional<BlockPatch> patch = ParseBlockPatch(XboxPromptsPatch(build));
        REQUIRE(patch.has_value());
        for (const BlockPatchTarget& target : patch->targets) {
            CHECK(target.archive.ends_with(".CPK") && target.name.ends_with(".ftx"));
        }
    }
    for (const char* style : {"playstation", "xbox"}) {
        BothLayouts([&](bool on) {
            Run run("controller_icons = " + std::string(style) + "\n" + Layout(on));
            CHECK(Observe(run).hint == TsrDialog::TextEntryHint(on));
        });
    }
}
void OtherSymbols() {
    const std::set<int> follow{0x24, 0x25, kConfirmIcon, kCancelIcon};
    OnEveryGame([&](const GameFacts& game) {
        std::set<int> changed;
        for (int id = 0; id <= kCancelIcon; ++id) {
            if (game.Icon(false, id) != game.Icon(true, id)) {
                changed.insert(id);
            }
        }
        CHECK(changed == follow);
    });
}
void CombatControls() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        CHECK(!Faults(Observe(run), on).contains("combat"));
    });
    OnEveryGame([](const GameFacts& game) {
        const auto& [off, on] = game.keys;
        for (int entry = 0; entry < kConfirmEntry; ++entry) {
            CHECK(off[size_t(entry)] == on[size_t(entry)]);
        }
        CHECK(off[kConfirmEntry] != on[kConfirmEntry] && off[kCancelEntry] != on[kCancelEntry]);
    });
}
void NothingIsWritten() {
    for (const Sites& sites : kSites) {
        const std::vector<uint8_t> image = MadeUp(sites.build);
        std::vector<uint8_t> copy = image;
        CHECK(menu_buttons_select(copy.data(), copy.size(), sites.build, 1) == 1);
        CHECK(copy == image);
    }
    OnEveryGame([](const GameFacts& game) { CHECK(game.untouched); });
}

// ---------------------------------------------------------------- integration ---

void SaveSelection() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        SaveList list;
        run.Frames();
        run.Press(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        run.Press(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        run.Press(SDL_GAMEPAD_BUTTON_DPAD_UP);
        CHECK(list.Open());
        run.Press(AcceptButton(on));
        CHECK(list.Result() == "SAVE1");
    });
}
void SaveCancel() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        SaveList list;
        run.Frames();
        run.Press(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        run.Press(CancelButton(on));
        CHECK(list.Result() == "cancelled");
    });
}
void Overwrite(bool confirm) {
    BothLayouts([&](bool on) {
        Run run(Layout(on));
        OverwriteQuestion question{run};
        for (const int button : {kX, kY, CancelButton(on)}) {
            question.Press(button);
            CHECK(question.save == "old");
        }
        if (confirm) {
            question.Press(AcceptButton(on));
            CHECK(question.save == "new");
        }
    });
}
void TextEntry() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        NameEntry accepted;
        run.Frames();
        dialogs.text = "Iori";
        run.Press(AcceptButton(on));
        CHECK(accepted.Result() == "Iori");
        NameEntry cancelled;
        run.Frames();
        run.Press(CancelButton(on));
        CHECK(cancelled.Result() == "cancelled");
    });
}
void EnterAndEscape() {
    constexpr struct { SDL_Scancode code; SDL_Keycode key; bool accepts, in_text; } kKeys[] = {
        {SDL_SCANCODE_RETURN, SDLK_RETURN, true, true}, {SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER, true, true},
        {SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false, true}, {SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, false, false}};
    // Also with the keys bound to the button that means the opposite in one of the layouts.
    for (const char* bound : {"", "cross=Return,circle=Backspace", "cross=Backspace,circle=Return", "cross=Escape,circle=Keypad Enter"}) {
        const About bindings(bound);
        BothLayouts([&](bool on) {
            for (const auto& [code, key, accepts, in_text] : kKeys) {
                Run run(Layout(on), kUsaKey, nullptr, bound);
                SaveList list;
                run.Frames();
                guest_keys[code] = true;
                run.Frames(); // the poll sees the key before the window's event arrives
                CHECK(list.Open());
                run.Type(code, key);
                CHECK(list.Result() == (accepts ? "SAVE0" : "cancelled"));
                NameEntry entry;
                run.Type(code, key);
                CHECK(entry.Open() != in_text);
                if (in_text) {
                    CHECK(entry.Result() == (accepts ? "Juro" : "cancelled"));
                }
            }
        });
    }
}
void SpaceKey() {
    BothLayouts([](bool on) { // Space is Cross unless the player bound something else
        Run run(Layout(on));
        run.Type(SDL_SCANCODE_SPACE, SDLK_SPACE);
        CHECK(run.Took() == (on ? kCancelled : kConfirmed));
        SaveList list;
        run.Frames();
        run.Type(SDL_SCANCODE_SPACE, SDLK_SPACE);
        CHECK(list.Result() == (on ? "cancelled" : "SAVE0"));
        Run unbound(std::string(Layout(on)) + "key_cross = x\n");
        SaveList other;
        unbound.Frames();
        unbound.Type(SDL_SCANCODE_SPACE, SDLK_SPACE);
        CHECK(other.Result() == "SAVE0");
        Run circle(std::string(Layout(on)) + "key_cross = x\nkey_circle = space\n");
        SaveList last;
        circle.Frames();
        circle.Type(SDL_SCANCODE_SPACE, SDLK_SPACE);
        CHECK(last.Result() == (on ? "SAVE0" : "cancelled"));
    });
}
void SdlEvents() {
    SpaceKey();
    using TsrDialog::Answer;
    for (const SDL_Keycode key : {SDLK_RETURN, SDLK_KP_ENTER, SDLK_ESCAPE, SDLK_BACKSPACE, SDLK_SPACE}) {
        CHECK(TsrDialog::ListKey(key, true, false).answer == Answer::None && TsrDialog::TextEntryKey(key, true) == Answer::None);
    }
    CHECK(TsrDialog::ListKey(SDLK_DOWN, true, false).move == 1 && TsrDialog::ListKey(SDLK_UP, false, false).move == -1);
    CHECK(TsrDialog::TextEntryKey(SDLK_SPACE, false) == Answer::None && TsrDialog::TextEntryKey(SDLK_BACKSPACE, false) == Answer::None);
    // Before the runtime has given the player's mapping.
    CHECK(TsrDialog::PadBits(kA, nullptr) == kCross && TsrDialog::PadBits(kB, nullptr) == kCircle);
    CHECK(TsrDialog::PadBits(kX, nullptr) == 0 && TsrDialog::PadBits(SDL_GAMEPAD_BUTTON_DPAD_UP, nullptr) == kUp);
    CHECK(TsrDialog::PadBits(SDL_GAMEPAD_BUTTON_DPAD_DOWN, nullptr) == kDown);
}
void PadBits() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        CHECK((Observe(run).face == std::array<uint32_t, 4>{0x4000, 0x2000, 0x8000, 0x1000}));
    });
    for (const bool circle : {false, true}) { // both at once never confirms
        CHECK(TsrDialog::AnswerOf(kCircle | kCross, circle) == TsrDialog::Answer::Cancel);
        CHECK(TsrDialog::AnswerOf(kSquare | kTriangle | kUp, circle) == TsrDialog::Answer::None);
    }
}

// The hooks the loader installs leave the menu code alone, and the option leaves theirs alone.
void WithHooks(std::initializer_list<Feature> features) {
    size_t real = 0;
    for (const char* key : kBuildKeys) {
        const About build(key);
        std::optional<Guest> guest = OpenGuest(RealBoot(key));
        if (!guest) {
            continue;
        }
        ++real;
        const std::string code = CodeKeyOf(key);
        const std::vector<uint8_t> before = guest->bytes;
        MenuButtonsSites sites{};
        for (const Feature& install : features) {
            const std::vector<uint8_t> last = guest->bytes;
            CHECK(install(*guest, code.c_str()) == 1 && guest->bytes != last);
        }
        REQUIRE(menu_buttons_locate(guest->image(), guest->size, code.c_str(), &sites, nullptr, 0) == MENU_BUTTONS_FOUND);
        for (const uint32_t at : {sites.query, sites.layout, sites.setup, sites.defaults, sites.picker, sites.icons}) {
            CHECK(std::equal(before.begin() + at - 16, before.begin() + at + 128, guest->bytes.begin() + at - 16));
        }
    }
    if (!real) {
        Skip(kNoImages);
    }
}
void ExitGame() { WithHooks({InstallExitGame, InstallResolution, InstallReadback}); }
void SkipIntro() {
    WithHooks({InstallSkipIntro});
    for (const char* skip : {"0", "1"}) {
        const std::string setting = "skip_intro = " + std::string(skip) + "\n";
        BothLayouts([&](bool on) { CHECK(Run(setting + Layout(on)).effective == int(on)); });
        CHECK(tsr_skip_intro(Ini(setting + kOn).path().c_str()) == (*skip == '1'));
    }
}
void CustomKeyboard() {
    BothLayouts([](bool on) {
        for (const bool by_variable : {false, true}) {
            Run run(Layout(on) + std::string(by_variable ? "" : "key_cross = x\nkey_circle = c\n"), kUsaKey, nullptr,
                    by_variable ? "cross=X,circle=C" : nullptr);
            run.Type(SDL_SCANCODE_X, SDLK_X);
            CHECK(run.Took() == (on ? kCancelled : kConfirmed));
            run.Type(SDL_SCANCODE_C, SDLK_C);
            CHECK(run.Took() == (on ? kConfirmed : kCancelled));
            SaveList list;
            run.Frames();
            run.Type(SDL_SCANCODE_C, SDLK_C);
            CHECK(list.Result() == (on ? "SAVE0" : "cancelled"));
        }
    });
}
void CustomController() {
    BothLayouts([](bool on) {
        Run run(Layout(on), kUsaKey, "cross=b,circle=a"); // the player's own swap is applied once, everywhere
        run.Press(kA);
        CHECK(run.Took() == (on ? kConfirmed : kCancelled));
        run.Press(kB);
        CHECK(run.Took() == (on ? kCancelled : kConfirmed));
        const Observed seen = Observe(run);
        CHECK(seen.accept == seen.confirm && seen.dismiss == seen.cancel);
        SaveList list;
        run.Frames();
        run.Press(seen.confirm);
        CHECK(list.Result() == "SAVE0");
    });
}
void SteamInput() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        guest_pads[0] = {};
        run.Frames();
        guest_pads[0] = {1, 0x28de, 0x11ff, {}, {}, 0};
        run.Frames(20);
        CHECK(Faults(Observe(run), on).empty());
    });
}
void Reconnected() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        run.Down(AcceptButton(on));
        run.Frames();
        CHECK(run.Took() == kConfirmed);
        guest_pads[0].connected = 0;
        run.Frames(20);
        run.Up(AcceptButton(on));
        guest_pads[0].connected = 1;
        run.Frames(20);
        CHECK(run.Took() == kNothing);
        CHECK(Faults(Observe(run), on).empty());
    });
}
void Hotkeys() {
    constexpr struct { SDL_Scancode code; SDL_Keycode key; } kHotkeys[] = {
        {SDL_SCANCODE_F1, SDLK_F1}, {SDL_SCANCODE_F2, SDLK_F2}, {SDL_SCANCODE_F10, SDLK_F10}, {SDL_SCANCODE_F11, SDLK_F11}};
    BothLayouts([&](bool on) {
        Run run(Layout(on));
        for (const auto& [code, key] : kHotkeys) {
            run.Type(code, key);
            CHECK(run.Took() == kNothing && run.bits() == 0);
        }
        TsrKeyMap keys{};
        const Ini ini(Layout(on));
        tsr_keys_load(ini.path().c_str(), &keys);
        CHECK(keys.scancode[TSR_KEY_FIRST_HOTKEY] == SDL_SCANCODE_F11 && keys.scancode[TSR_KEY_HOTKEY_CHEATS] == SDL_SCANCODE_F10);
    });
}

// --------------------------------------------------------------------- builds ---

void SupportedBuild(const char* key) {
    const std::string code = CodeKeyOf(key);
    for (const bool on : {false, true}) {
        Run run(Layout(on), code.c_str());
        CHECK(run.effective == int(on));
        CHECK(Faults(Observe(run), on).empty());
    }
    OnGame(key, [&](const GameFacts& game) {
        CHECK(game.code_key == code && game.why == "found");
        for (const bool on : {false, true}) {
            CHECK(ButtonOf(game.keys[on], kConfirmEntry) == (on ? kCircleAction : kCrossAction));
            CHECK(ButtonOf(game.keys[on], kCancelEntry) == (on ? kCrossAction : kCircleAction));
            CHECK(IconButton(game, on, kConfirmIcon) == ButtonOf(game.keys[on], kConfirmEntry));
            CHECK(IconButton(game, on, kCancelIcon) == ButtonOf(game.keys[on], kCancelEntry));
        }
        CHECK(game.survey.validated && !game.survey.problem[0] && Has(game.survey.like, code) && !game.survey.range_count);
    });
}
void KnownVariant() {
    const GameBuild& europe = LabBuild("CUSA19620-1.01");
    REQUIRE(europe.alternate_eboots.size() == 1);
    for (const size_t packaging : {size_t(0), size_t(1)}) {
        const FileIdentity found = Identify(LabEboot(europe, packaging), europe);
        CHECK(found.accepted() && found.build == &europe && found.packaging == packaging);
        CHECK(Run(kOn, CodeBuildKey(*found.build).c_str()).effective == 1);
    }
}
void EquivalentExecutable() {
    for (const char* key : kBuildKeys) {
        const About build(key);
        const GameBuild& lab = LabBuild(key);
        const FileIdentity found = Identify(LabEboot(lab, "another signature"), lab);
        CHECK(found.kind == FileKind::kEquivalent && found.build == &lab);
        CHECK(Run(kOn, CodeBuildKey(*found.build).c_str()).effective == 1);
    }
}
void UnknownExecutable() {
    const GameBuild& usa = LabBuild(kUsa100);
    CHECK(!Identify(LabEboot(usa, kCodeByte), usa).accepted());
    for (const Sites& sites : kSites) { // the same code is no reason to turn it on
        Run run(kOn, MadeUp(sites.build), nullptr);
        CHECK(run.effective == 0 && EnterButton() == 1);
        CHECK(Faults(Observe(run), false).empty());
    }
}
void AsiaVersion102() {
    const BuildSurvey survey = SurveyOf(TheEdition());
    CHECK(Is(survey, kSurveyMenuButtons, SurveyState::kMatched));
    const FeatureSurvey& feature = FeatureOf(survey, kSurveyMenuButtons);
    CHECK(HasLine(feature.details, "same form as CUSA19610-1.02, CUSA10602-1.04") && HasLine(feature.details, "registered sites that fit: none"));
    CHECK(HasLine(Diagnose(TheEdition()).lines, "  a match is evidence for adding support, not support"));
    CHECK(std::none_of(SupportedBuilds().begin(), SupportedBuilds().end(), [](const GameBuild& build) { return BuildKey(build) == kAsia102; }));
    CHECK(Why(MadeUp("CUSA18093-1.00"), kAsia102) == "unknown build");
    CHECK(menu_buttons_select(MadeUp("CUSA18093-1.00").data(), MadeUp("CUSA18093-1.00").size(), kAsia102, 1) == 0);
    CHECK(Run(kOn, MadeUp("CUSA18093-1.00"), nullptr).effective == 0);
}

// --------------------------------------------------------------- counterproofs ---
// Each breaks the behaviour the way a wrong implementation would, and expects the checks above to notice.

void GlobalSwap() {
    Run run(kOff, kUsaKey, "cross=b,circle=a"); // Cross and Circle exchanged in the pad layer
    CHECK((Faults(Observe(run), true) == Set{"combat", "prompt"}));
}
void PromptWithoutInput() {
    Run run(kOff);
    Observed seen = Observe(run);
    seen.hint = TsrDialog::TextEntryHint(true);
    CHECK((Faults(seen, false) == Set{"prompt"}));
    OnGame(kUsaKey, [](const GameFacts& game) { CHECK(ButtonOf(game.keys[false], kConfirmEntry) != IconButton(game, true, kConfirmIcon)); });
}
void InputWithoutPrompt() {
    Run run(kOn);
    Observed seen = Observe(run);
    seen.hint = TsrDialog::TextEntryHint(false);
    CHECK((Faults(seen, true) == Set{"prompt"}));
    OnGame(kUsaKey, [](const GameFacts& game) { CHECK(ButtonOf(game.keys[true], kConfirmEntry) != IconButton(game, false, kConfirmIcon)); });
}
void DoubleInversion() {
    Run run(kOn, kUsaKey, "cross=b,circle=a");
    const Observed seen = Observe(run);
    CHECK((Faults(seen, true) == Set{"menu", "dialog", "combat", "prompt"}));
    CHECK(seen.confirm == kA && seen.cancel == kB);
}
void CombatChange() {
    Run run(kOn);
    Observed seen = Observe(run);
    std::swap(seen.face[0], seen.face[1]);
    CHECK((Faults(seen, true) == Set{"combat"}));
    CHECK(Faults(Observe(run), true).empty());
}
void DestructiveCancel() {
    BothLayouts([](bool on) {
        Run run(Layout(on));
        dialogs.circle_confirms = !on; // the dialog and the game disagree: the game's cancel button accepts
        SaveList list;
        run.Frames();
        run.Press(CancelButton(on));
        CHECK(list.Result() == "SAVE0");
        const Set faults = Faults(Observe(run), on);
        CHECK(faults.contains("dialog") && faults.contains("divergence"));
    });
}
void SettingIgnored() {
    Run run(kOn);
    CHECK(run.effective == 1);
    runtime_set_enter_button(0); // the start lost the choice on its way to the system service
    CHECK(EnterButton() == 1);
    Run off(kOff);
    CHECK((Faults(Observe(off), true) == Set{"menu", "dialog"}));
}
void WrongRegion() {
    for (const Sites& image : kSites) {
        for (const Sites& named : kSites) {
            const About pair(std::string(image.build) + " started as " + named.build);
            const std::string why = Why(MadeUp(image.build), named.build);
            CHECK((why == "found") == (&image == &named));
            CHECK(&image == &named || Has(why, "unique match at"));
        }
    }
    Run run(kOn, MadeUp("CUSA10602-1.00"), kUsaKey);
    CHECK(run.effective == 0 && Faults(Observe(run), false).empty());
}
void OverlayDivergence() {
    Run run(kOn);
    dialogs.circle_confirms = false;
    CHECK((Faults(Observe(run), true) == Set{"dialog", "divergence"}));
}
void SameOnBothPlatforms() {
    std::string contract;
    for (const Sites& sites : kSites) {
        BothLayouts([&](bool on) {
            Run run(Layout(on), sites.build);
            const Observed seen = Observe(run);
            char line[160];
            std::snprintf(line, sizeof(line), "%s %d confirm=%d cancel=%d accept=%d dismiss=%d %x %x %x %x\n", sites.build, on, seen.confirm,
                          seen.cancel, seen.accept, seen.dismiss, seen.face[0], seen.face[1], seen.face[2], seen.face[3]);
            contract += line;
        });
    }
    std::string expected;
    for (const Sites& sites : kSites) {
        expected += std::string(sites.build) + " 0 confirm=0 cancel=1 accept=0 dismiss=1 4000 2000 8000 1000\n";
        expected += std::string(sites.build) + " 1 confirm=1 cancel=0 accept=1 dismiss=0 4000 2000 8000 1000\n";
    }
    CHECK(contract == expected);
}
void BindingRegression() {
    constexpr struct { SDL_Scancode code; uint32_t bit; } kDefaults[] = {
        {SDL_SCANCODE_SPACE, kCross}, {SDL_SCANCODE_LSHIFT, kCircle}, {SDL_SCANCODE_E, kSquare}, {SDL_SCANCODE_Q, kTriangle}};
    BothLayouts([&](bool on) {
        Run run(Layout(on));
        for (const auto& [code, bit] : kDefaults) {
            guest_keys[code] = true;
            run.Frames();
            CHECK(run.bits() == bit);
            guest_keys[code] = false;
            run.Frames();
        }
        Run mapped(Layout(on), kUsaKey, "cross=leftshoulder", "square=Q,triangle=E");
        mapped.Down(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        mapped.Frames();
        CHECK(mapped.bits() == (kCross | 0x400));
        CHECK(mapped.Took() == (on ? kCancelled : kConfirmed));
        mapped.Up(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        mapped.Frames();
        mapped.Press(kA);
        CHECK(mapped.Took() == kNothing);
        guest_keys[SDL_SCANCODE_Q] = true;
        mapped.Frames();
        CHECK(mapped.bits() == kSquare);
    });
}
void StaleState() {
    {
        Run on(kOn);
        CHECK(Faults(Observe(on), true).empty());
    }
    Run off(kOff);
    CHECK(EnterButton() == 1 && Faults(Observe(off), false).empty());
    Run unknown(kOn, MadeUp(kUsaKey), nullptr);
    CHECK(EnterButton() == 1 && Faults(Observe(unknown), false).empty());
}

// ------------------------------------------------------------------ the locator ---

struct Damage {
    const char* what;
    std::function<void(std::vector<uint8_t>& image, const MenuCode& code)> change;
    const char* why;
};
void DamagedCode() {
    const Damage damages[] = {
        {"no query", [](auto& image, const MenuCode& code) { image[code.query + 0x15] ^= 1; }, "enter button query: not found"},
        {"no layout test", [](auto& image, const MenuCode& code) { image[code.layout + 9] ^= 1; }, "layout test: not found"},
        {"no key setup", [](auto& image, const MenuCode& code) { image[code.setup + 5] ^= 1; }, "key setup: not found"},
        {"other defaults", [](auto& image, const MenuCode& code) { image[code.defaults + 4] = 2; }, "default Confirm and Cancel: not found"},
        {"no icon picker", [](auto& image, const MenuCode& code) { image[code.picker] = 0x90; }, "icon picker: not found"},
        {"other icons", [](auto& image, const MenuCode& code) { image[code.icons + (code.late ? 6 : 1)] ^= 1; }, "Confirm and Cancel icons: not found"},
        {"two queries", [](auto& image, const MenuCode& code) { std::copy_n(image.begin() + code.query, 77, image.begin() + 0x500000); },
         "enter button query: ambiguous (2 matches, expected 1)"},
        {"two tables", [](auto& image, const MenuCode& code) { std::copy_n(image.begin() + code.defaults, 48, image.begin() + 0x500000); },
         "default Confirm and Cancel: ambiguous (2 matches, expected 1)"},
        {"setup asks something else", [](auto& image, const MenuCode& code) { image[code.setup + 1] ^= 1; },
         "the key setup does not ask the layout test"},
        {"setup starts elsewhere", [](auto& image, const MenuCode& code) { image[MenuTableReference(code) + 3] ^= 8; },
         "the key setup does not start from the default Confirm and Cancel"},
        {"picker asks something else", [](auto& image, const MenuCode& code) { image[code.picker + (code.late ? 0x1f : 0x1c)] ^= 1; },
         "the icon picker does not ask the layout test"},
        {"Confirm drawn as Cancel", [](auto& image, const MenuCode& code) { Put32(image, code.jump_table + 4 * 0x64, MenuCancelIcons(code) - code.jump_table); },
         "the icon picker does not reach the Confirm and Cancel icons"},
        {"icon table outside", [](auto& image, const MenuCode& code) { Put32(image, code.picker + (code.late ? 0x2f : 0x2c), 0x7fffff00); },
         "the icon picker does not reach the Confirm and Cancel icons"},
        {"icon table before the image", [](auto& image, const MenuCode& code) { Put32(image, code.picker + (code.late ? 0x2f : 0x2c), 0x80000000); },
         "the icon picker does not reach the Confirm and Cancel icons"},
    };
    for (const Sites& sites : {kSites[0], kSites[2]}) {
        for (const Damage& damage : damages) {
            const About what(std::string(sites.build) + ", " + damage.what);
            std::vector<uint8_t> image = MadeUp(sites.build);
            damage.change(image, sites.code);
            const std::string why = Why(image, sites.build);
            if (why != damage.why) {
                std::printf("  received: %s\n", why.c_str());
            }
            CHECK(why == damage.why);
            CHECK(menu_buttons_select(image.data(), image.size(), sites.build, 1) == 0);
            CodeSurvey survey{};
            menu_buttons_survey(image.data(), image.size(), &survey);
            CHECK(!survey.validated || survey.problem[0]);
        }
    }
}
void CutImages() {
    for (const Sites& sites : kSites) {
        const std::vector<uint8_t>& whole = MadeUp(sites.build);
        for (const size_t size : {size_t(0), size_t(1), size_t(sites.code.layout + 6), size_t(sites.code.picker + 0x30), size_t(sites.code.defaults + 47)}) {
            const std::vector<uint8_t> image(whole.begin(), whole.begin() + std::ptrdiff_t(size));
            CHECK(Has(Why(image, sites.build), "not found"));
            CodeSurvey survey{};
            menu_buttons_survey(image.data(), image.size(), &survey);
            CHECK(!survey.validated);
        }
    }
    MenuCode low = kSites[0].code; // the setup function would start before the image
    low.setup = 0x36d;
    low.layout = 0x1000;
    std::vector<uint8_t> image(0x700000, 0xCC);
    WriteInto(image, low);
    std::memmove(image.data() + 0x10, image.data() + 0x36d, 0x60);
    std::memset(image.data() + 0x36d, 0xCC, 0x60);
    Put32(image, 0x11, 0x1000 - 0x15);
    CodeSurvey survey{};
    menu_buttons_survey(image.data(), image.size(), &survey);
    CHECK(survey.validated && Has(survey.problem, "does not start from the default"));
}
void Diagnostics() {
    const auto line = [](const std::string& ini, const TsrRunSettings* run) {
        const Ini file(ini);
        return SettingsSummary(LauncherSettings(file.file), &SupportedBuilds().front(), LanguagesOf({}, &SupportedBuilds().front()), run);
    };
    TsrRunSettings run{"label", 1920, 1080, "native", 0, nullptr, nullptr};
    CHECK(Has(line(kOff, &run), "Japanese menu buttons off\n"));
    CHECK(Has(line(kOn, &run), "Japanese menu buttons off (requested, unavailable)\n"));
    run.circle_confirms = 1;
    CHECK(Has(line(kOn, &run), "Japanese menu buttons on\n"));
    CHECK(Has(line(kOn, nullptr), "Japanese menu buttons on\n"));

    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    CHECK(HasLine(lines, "    enter button query: expected 1, found 1, first at 0xb40"));
    CHECK(HasLine(lines, "    Confirm and Cancel icons: expected 1, found 1, first at 0xc50"));
    const Files changed = EditionGame([](FeatureCode& code) { code.Put(FeatureCode::kMenu.query, "cc"); });
    const BuildSurvey survey = SurveyOf(changed);
    CHECK(Is(survey, kSurveyMenuButtons, SurveyState::kMissing));
    CHECK(Because(FeatureOf(survey, kSurveyMenuButtons), "not found: enter button query, layout test"));
    CHECK(Is(survey, kSurveySkipIntro, SurveyState::kMatched) && Is(survey, kSurveyThumbnails, SurveyState::kMatched));
}

constexpr Scenario kScenarios[] = {
    {1, "setting missing: Off", MissingSetting},
    {2, "settings file from before the option", OldFile},
    {3, "invalid values: Off", InvalidValues},
    {4, "Off", [] { CHECK(Saved(kOff) == 0 && Run(kOff).effective == 0); }},
    {5, "On", [] { CHECK(Saved(kOn) == 1 && Run(kOn).effective == 1); }},
    {6, "persistence", Persistence},
    {7, "Reset to defaults", ResetToDefaults},
    {8, "restarts", Restart},
    {9, "started without the launcher", LauncherDisabled},
    {10, "independent from Controller icons", IconsAreIndependent},
    {11, "Off: Cross confirms", [] { Presses(false, kA, kConfirmed); }},
    {12, "Off: Circle cancels", [] { Presses(false, kB, kCancelled); }},
    {13, "On: Circle confirms", [] { Presses(true, kB, kConfirmed); }},
    {14, "On: Cross cancels", [] { Presses(true, kA, kCancelled); }},
    {15, "Off, Xbox: A confirms", [] { Presses(false, kA, kConfirmed, 0x045e); }},
    {16, "Off, Xbox: B cancels", [] { Presses(false, kB, kCancelled, 0x045e); }},
    {17, "On, Xbox: B confirms", [] { Presses(true, kB, kConfirmed, 0x045e); }},
    {18, "On, Xbox: A cancels", [] { Presses(true, kA, kCancelled, 0x045e); }},
    {19, "other buttons neither confirm nor cancel", WrongButtons},
    {20, "press and release", PressAndRelease},
    {21, "held buttons", Held},
    {22, "held while a dialog opens", HeldWhileOpening},
    {23, "held while a dialog closes", [] { HeldWhileClosing(false); }},
    {24, "no duplicate confirm", NoDuplicateConfirm},
    {25, "no input leaks from a cancelled dialog", [] { HeldWhileClosing(true); }},
    {26, "prompts: PlayStation, Off", [] { DrawnPrompts("playstation", false); }},
    {27, "prompts: PlayStation, On", [] { DrawnPrompts("playstation", true); }},
    {28, "prompts: Xbox, Off", [] { DrawnPrompts("xbox", false); }},
    {29, "prompts: Xbox, On", [] { DrawnPrompts("xbox", true); }},
    {30, "the drawn button is the accepted one", DrawnIsAccepted},
    {31, "repeated toggling", RepeatedToggling},
    {32, "icon style independent of the layout", StyleIsIndependent},
    {33, "other symbols kept", OtherSymbols},
    {34, "combat controls kept", CombatControls},
    {35, "images and game files untouched", NothingIsWritten},
    {36, "save selection", SaveSelection},
    {37, "save list cancelled", SaveCancel},
    {38, "overwrite confirmed", [] { Overwrite(true); }},
    {39, "overwrite cancelled", [] { Overwrite(false); }},
    {40, "text entry", TextEntry},
    {41, "Enter and Escape", EnterAndEscape},
    {42, "SDL events", SdlEvents},
    {43, "PS4 pad bits", PadBits},
    {44, "Exit Game, Render Resolution and thumbnails", ExitGame},
    {45, "Skip Intro", SkipIntro},
    {46, "custom keyboard", CustomKeyboard},
    {47, "custom controller", CustomController},
    {48, "Steam Input controller", SteamInput},
    {49, "controller disconnected and back", Reconnected},
    {50, "port hotkeys", Hotkeys},
    {51, "CUSA19610 1.00", [] { SupportedBuild("CUSA19610-1.00"); }},
    {52, "CUSA19610 1.01", [] { SupportedBuild("CUSA19610-1.01"); }},
    {53, "CUSA19610 1.02", [] { SupportedBuild("CUSA19610-1.02"); }},
    {54, "CUSA19620 1.00", [] { SupportedBuild("CUSA19620-1.00"); }},
    {55, "CUSA19620 1.01", [] { SupportedBuild("CUSA19620-1.01"); }},
    {56, "CUSA10602 1.00", [] { SupportedBuild("CUSA10602-1.00"); }},
    {57, "CUSA10602 1.03", [] { SupportedBuild("CUSA10602-1.03"); }},
    {58, "CUSA10602 1.04", [] { SupportedBuild("CUSA10602-1.04"); }},
    {59, "CUSA18093 VERSION 01.01", [] { SupportedBuild("CUSA18093-1.00"); }},
    {60, "both known CUSA19620 1.01 executables", KnownVariant},
    {61, "canonically equivalent executables", EquivalentExecutable},
    {62, "unknown executable: unavailable", UnknownExecutable},
    {63, "CUSA18093 VERSION 01.02: diagnosed, unavailable", AsiaVersion102},
    {73, "counterproof: global swap", GlobalSwap},
    {74, "counterproof: prompts inverted alone", PromptWithoutInput},
    {75, "counterproof: input inverted alone", InputWithoutPrompt},
    {76, "counterproof: double inversion", DoubleInversion},
    {77, "counterproof: combat changed", CombatChange},
    {78, "counterproof: cancel accepts a destructive choice", DestructiveCancel},
    {79, "counterproof: setting ignored at startup", SettingIgnored},
    {80, "counterproof: setting on another region's code", WrongRegion},
    {81, "counterproof: overlay and game disagree", OverlayDivergence},
    {82, "Windows and Linux: one contract", SameOnBothPlatforms},
    {83, "bindings unchanged", BindingRegression},
    {84, "no state left from the last start", StaleState},
    {85, "altered, missing and duplicate code refused", DamagedCode},
    {86, "limits of the image", CutImages},
    {87, "diagnostics: requested, available, effective", Diagnostics},
};

} // namespace

int main() { return RunScenarios("menu buttons", kScenarios); }
