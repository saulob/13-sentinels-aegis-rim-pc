// The game's code around the cheats, run by itself: the code of a real boot image where the player has one, and otherwise the
// same instructions written into an empty image. Only the pieces a cheat touches run, on made-up units and a made-up save.
#pragma once

#include "feature_lab.h"

#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "cheat_code_lab.h"
#include "cheat_guest.h"
#include "cheat_hooks.h"
#include "cheat_sites.h"
#include "cheats.h"
#include "test_pages.h"
#include "text_watch.h"

namespace lab {

using Register = uint64_t GuestState::*;

// What each build's code keeps where, written down apart from the port's own tables.
struct Form {
    const char* build;
    CheatLayout layout;
    Register damage, target, attacker; // attacker: nullptr where it is a local
    int attacker_local, scripted_local;
    Register gain;       // experience
    Register target_hp;  // what the game reads the target's HP into, right after the damage
};

inline constexpr CheatLayout kEarlierLayout{0x194, 0x2ac, 0x2b4, 0xb0, 0xc8, 0x90, 0x1a0, 0x18, 0x98, 0x258, 0x188, 0x18c, 0x29d88};
inline constexpr CheatLayout kFirstLayout{0x194, 0x2a4, 0x2ac, 0xa8, 0xc0, 0x90, 0x1a0, 0x18, 0x98, 0x258, 0x188, 0x18c, 0x29d88};
inline constexpr CheatLayout kLaterLayout{0x1b4, 0x2cc, 0x2d4, 0xb0, 0xc8, 0xb0, 0x1c0, 0x18, 0xb8, 0x280, 0xf8, 0xfc, 0x29d88};

inline constexpr Form kForms[] = {
    {"CUSA19610-1.00", kEarlierLayout, &GuestState::r13, &GuestState::r12, nullptr, -0x88, -0x3c, &GuestState::r12, &GuestState::rdx},
    {"CUSA19610-1.01", kEarlierLayout, &GuestState::r13, &GuestState::r12, nullptr, -0x88, -0x3c, &GuestState::r12, &GuestState::rdx},
    {"CUSA19610-1.02", kLaterLayout, &GuestState::r12, &GuestState::r14, &GuestState::rbx, 0, -0x3c, &GuestState::rbx, &GuestState::rdx},
    {"CUSA10602-1.00", kFirstLayout, &GuestState::rbx, &GuestState::r13, nullptr, -0x48, -0x3c, &GuestState::rbx, &GuestState::r14},
    {"CUSA10602-1.03", kEarlierLayout, &GuestState::r15, &GuestState::r12, nullptr, -0x40, -0x78, &GuestState::r12, &GuestState::rdx},
    {"CUSA10602-1.04", kLaterLayout, &GuestState::r12, &GuestState::r14, &GuestState::rbx, 0, -0x3c, &GuestState::rbx, &GuestState::rdx},
    {"CUSA18093-1.00", kEarlierLayout, &GuestState::r13, &GuestState::r12, nullptr, -0x88, -0x3c, &GuestState::rbx, &GuestState::rdx},
};

inline const Form& FormOf(std::string_view code_key) {
    for (const Form& form : kForms) {
        if (code_key == form.build) {
            return form;
        }
    }
    throw std::runtime_error("no form of " + std::string(code_key));
}

using CheatValues = std::map<CheatId, int>;

// A value the cheat does not offer would leave it off, so it ends the scenario.
inline void Cheat(const CheatValues& on = {}) {
    int values[CHEAT_COUNT] = {};
    for (const auto& [id, value] : on) {
        values[id] = value;
    }
    cheats_start(values);
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        cheat_set_unavailable(CheatId(id), nullptr);
    }
    for (const auto& [id, value] : on) {
        const About about(std::string(cheat_info(id)->name) + " set to " + std::to_string(value));
        REQUIRE(cheat_value(id) == value);
    }
}
inline std::string CheatsInEffect() {
    static constexpr const char* kRequest[] = {"idle", "waiting", "running", "done", "already the most", "refused"};
    std::string text;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        if (const int value = cheat_value(CheatId(id))) {
            text += (text.empty() ? "" : ", ") + std::string(cheat_info(CheatId(id))->name) + " " + cheat_value_name(CheatId(id), value);
        }
    }
    return "in effect: " + (text.empty() ? "no cheat" : text) + "; Max Meta-Chips " + kRequest[max_chips_state()];
}

inline void Step(const std::string& what) { std::printf("step    %s\n", what.c_str()); }

// ------------------------------------------------------- whose image the hooks work on ---

// The hooks work on one image at a time, and read it. Whoever frees an image has to release them first.
inline const uint8_t* hooked_image = nullptr;

inline void ReleaseHooks() {
    static constexpr CheatLayout kNowhere{};
    static constexpr CheatRegisters kNone{};
    const CheatGame nothing{&kNowhere, &kNone, nullptr, 0, nullptr, nullptr};
    cheat_hooks_configure(&nothing);
    hooked_image = nullptr;
}
inline int HookImage(uint8_t* image, uint64_t size, uint64_t entry, const char* build, uint8_t* stubs, size_t stubs_size) {
    ReleaseHooks();
    const int available = cheat_sites_install(image, size, entry, build, stubs, stubs_size);
    hooked_image = image;
    return available;
}

// An image in ordinary memory for the installation alone: nothing in it runs.
class Copy {
public:
    explicit Copy(const std::vector<uint8_t>& image, uint8_t filler = 0) : bytes(image), size(image.size()) {
        bytes.resize(size + cheat_sites_stub_bytes(), filler);
    }
    ~Copy() {
        if (hooked_image == bytes.data()) {
            ReleaseHooks();
        }
    }
    Copy(const Copy&) = delete;
    Copy& operator=(const Copy&) = delete;
    int Install(const char* build, size_t room = cheat_sites_stub_bytes()) {
        cheats_start(nullptr);
        return HookImage(bytes.data(), size, 0x10, build, bytes.data() + size, room);
    }

    std::vector<uint8_t> bytes;
    const uint64_t size;
};

struct BadFixture : std::runtime_error {
    using std::runtime_error::runtime_error;
};
inline void Need(bool there, const char* what) {
    if (!there) {
        throw BadFixture(std::string("the made-up game could not be prepared: ") + what);
    }
}
struct StaleHooks : std::logic_error {
    using std::logic_error::logic_error;
};

class Pages {
public:
    Pages() = default;
    ~Pages() {
        if (at_) {
            test_pages_free(at_, size_);
        }
    }
    Pages(const Pages&) = delete;
    Pages& operator=(const Pages&) = delete;
    uint8_t* Allocate(size_t size) {
        at_ = test_pages(size, 1);
        size_ = size;
        Need(at_ != nullptr, "no memory for its image");
        return at_;
    }

private:
    uint8_t* at_ = nullptr;
    size_t size_ = 0;
};

// ------------------------------------------------------- what the game's code leaves behind ---

inline constexpr std::pair<const char*, Register> kRegisters[] = {
    {"rax", &GuestState::rax}, {"rbx", &GuestState::rbx}, {"rcx", &GuestState::rcx}, {"rdx", &GuestState::rdx}, {"rsi", &GuestState::rsi},
    {"rdi", &GuestState::rdi}, {"rbp", &GuestState::rbp}, {"r8", &GuestState::r8},   {"r9", &GuestState::r9},   {"r10", &GuestState::r10},
    {"r11", &GuestState::r11}, {"r12", &GuestState::r12}, {"r13", &GuestState::r13}, {"r14", &GuestState::r14}, {"r15", &GuestState::r15},
    {"flags", &GuestState::rflags}};
inline constexpr const char* kSaved[] = {"damage shown", "experience", "experience of the later form", "Meta-Chips", "brain load"};

inline std::string NameOf(Register r) {
    for (const auto& [name, at] : kRegisters) {
        if (at == r) {
            return name;
        }
    }
    return "a local";
}
inline std::string Shown(uint64_t value) {
    char text[32];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return value <= INT32_MAX ? std::to_string(value) : text;
}

// One piece of the game's code: what it was started with, and what is there where it ends.
struct Piece {
    const char* name = "";
    GuestState before{}, after{};
    std::array<uint64_t, std::size(kSaved)> save{};
};
using Trace = std::vector<Piece>;

inline std::vector<std::string> Elements() {
    std::vector<std::string> names;
    for (const auto& [name, at] : kRegisters) {
        names.push_back(name);
    }
    for (int i = 0; i < 16; ++i) {
        names.push_back("xmm" + std::to_string(i));
    }
    names.insert(names.end(), std::begin(kSaved), std::end(kSaved));
    return names;
}
// Which of them differ, with the first place where they do.
inline std::map<std::string, std::string> Differences(const Trace& expected, const Trace& received) {
    std::map<std::string, std::string> found;
    if (expected.size() != received.size()) {
        found["pieces"] = std::to_string(received.size()) + " pieces ran, " + std::to_string(expected.size()) + " expected";
        return found;
    }
    for (size_t i = 0; i < expected.size(); ++i) {
        const Piece &wanted = expected[i], &got = received[i];
        const auto compare = [&](const std::string& element, uint64_t before, uint64_t want, uint64_t have) {
            if (want != have) {
                found.emplace(element, std::string(got.name) + ", piece " + std::to_string(i + 1) + ": " + element + " was " + Shown(before) +
                                           ", then " + Shown(have) + ", expected " + Shown(want));
            }
        };
        for (const auto& [name, at] : kRegisters) {
            compare(name, got.before.*at, wanted.after.*at, got.after.*at);
        }
        for (int n = 0; n < 16; ++n) {
            for (const int half : {0, 8}) {
                uint64_t before, want, have;
                std::memcpy(&before, got.before.xmm[n] + half, 8);
                std::memcpy(&want, wanted.after.xmm[n] + half, 8);
                std::memcpy(&have, got.after.xmm[n] + half, 8);
                compare("xmm" + std::to_string(n), before, want, have);
            }
        }
        for (size_t n = 0; n < std::size(kSaved); ++n) {
            compare(kSaved[n], 0, wanted.save[n], got.save[n]);
        }
    }
    return found;
}

inline const CheatValues kEverything{
    {CHEAT_INFINITE_HEALTH, 1},   {CHEAT_INFINITE_EP, 1},           {CHEAT_INFINITE_TERMINAL_HEALTH, 1}, {CHEAT_INSTANT_WEAPON_COOLDOWN, 1},
    {CHEAT_DAMAGE_MULTIPLIER, 10}, {CHEAT_ONE_HIT_KILL, 1},          {CHEAT_NO_BRAIN_OVERLOAD, 1},        {CHEAT_EXPERIENCE_MULTIPLIER, 10},
    {CHEAT_INFINITE_META_SKILLS, 1}, {CHEAT_META_CHIPS_MULTIPLIER, 10}};

enum class Class { kSentinel, kEnemy, kDeployable, kDefending, kShot, kTerminal, kCount };
inline constexpr const char* kClassNames[] = {"Sentinel", "enemy", "deployable", "unit that defends by itself", "shot", "terminal"};

// A unit as the game lays it out, as far as the cheats' code reads it.
class Unit {
public:
    Unit(const CheatLayout& layout, uint64_t table, int side, int hp, float ep) : words_(0x600), layout_(&layout) {
        words_[0] = table;
        At<int32_t>(layout.side) = side;
        At<int32_t>(layout.health) = hp;
        At<float>(layout.ep) = ep;
    }
    template <typename T> T& At(size_t offset) { return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(words_.data()) + offset); }
    int32_t& hp() { return At<int32_t>(layout_->health); }
    float& ep() { return At<float>(layout_->ep); }
    int32_t& side() { return At<int32_t>(layout_->side); }
    uint64_t& table() { return words_[0]; }
    uint64_t address() const { return reinterpret_cast<uint64_t>(words_.data()); }
    std::vector<uint64_t> bytes() const { return words_; }

private:
    std::vector<uint64_t> words_;
    const CheatLayout* layout_;
};

// Room for the text watch, with no table of texts in it.
struct WatchedTexts {
    TextWatchTable table{};
    std::array<uint16_t, 16> heads{};
    std::array<TextWatchContent, 16> contents{};
    std::array<TextWatchSeen, 16> seen{};
    std::array<TextWatchStranger, 16> strangers{};
    std::array<TextWatchRequest, 16> requests{};
    TextWatchCounts counts{};
    uint32_t scene = 0;
    TextWatchList list{&table, 0, heads.data(), heads.size(), contents.data(), contents.size(), seen.data(), seen.size(),
                       strangers.data(), strangers.size(), requests.data(), requests.size(), &counts, &scene};
};

class Game {
public:
    static constexpr int64_t kMostChips = 9999999990;

    // A made-up image without `boot`.
    explicit Game(const Form& form, const std::string* boot = nullptr) : form(form) {
        boot ? Link(*boot) : MakeUp();
        for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
            const CheatSnippet code = CheatCode(form.build, CheatSite(site));
            const uint32_t start = found_[site].offset - uint32_t(code.site);
            places_[site] = {start, found_[site].offset, found_[site].offset + uint32_t(code.site_length), start + uint32_t(code.bytes.size())};
        }
        if (!boot) {
            WriteCode();
        }
        entry_point_ = boot ? ValueAt<uint64_t>(*boot, 16) : 0x10;
        real_ = boot != nullptr;
        ChooseClasses();
        for (const CheatSite site : {CHEAT_SITE_EP_SPEND, CHEAT_SITE_WEAPON_WAIT, CHEAT_SITE_META_USE, CHEAT_SITE_META_GAUGE}) {
            StandIn(places_[site].site, false);
        }
        StandIn(places_[CHEAT_SITE_CHIPS_TOTAL].start + 3, true);
        prepared_.assign(pages_, pages_ + size_);
        Links();
    }
    ~Game() {
        if (hooked_image == pages_) {
            ReleaseHooks();
        }
    }
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    // A start of the port in the loader's order: the stored choices, then the image. The number of cheats that are available.
    int Start(const int* stored = nullptr) {
        cheats_start(stored);
        return Install();
    }
    int StartAs(const char* build, const int* stored = nullptr) {
        cheats_start(stored);
        return InstallAs(build);
    }
    // The image alone: until cheats_start() has been called every cheat stays unavailable.
    int Install() {
        const int available = InstallAs(form.build);
        as_the_port_ = true;
        return available;
    }
    int InstallAs(const char* build) {
        as_the_port_ = false;
        const int available = HookImage(pages_, size_, entry_point_, build, pages_ + size_, cheat_sites_stub_bytes());
        patched_ = available > 0;
        return available;
    }
    // The texts of Portuguese (Brazil) are watched in the same code, as the loader does after the cheats.
    bool WatchTexts() {
        static WatchedTexts texts;
        return text_watch_install(pages_, size_, entry_point_, form.build, pages_ + size_ + cheat_sites_stub_bytes(), text_watch_stub_bytes(), &texts.list);
    }
    // The game's own code again, with the pointers to its objects that are part of the image.
    void Uninstall() {
        if (hooked_image == pages_) {
            ReleaseHooks();
        }
        as_the_port_ = patched_ = false;
        std::memcpy(pages_, prepared_.data(), size_);
        Links();
    }
    // As right after a start, whatever ran before.
    Game& Ready() {
        if (hooked_image != pages_ || !as_the_port_) {
            Uninstall();
            Install();
        }
        Links();
        EmptySave();
        flags_ = 0x202;
        only_site_ = false;
        record_ = nullptr;
        Cheat();
        return *this;
    }
    void EmptySave() {
        std::fill(save_.begin(), save_.end(), 0);
        std::fill(frame_.begin(), frame_.end(), 0);
    }
    // The hooks with another idea of where the game keeps things.
    void Configure(const CheatLayout& layout, const CheatRegisters& registers) {
        as_the_port_ = false;
        layout_ = layout;
        registers_ = registers;
        const CheatGame game{&layout_, &registers_, pages_, size_, Slot(CHEAT_SITE_TERMINAL), Slot(CHEAT_SITE_ACTIVE_UNIT)};
        cheat_hooks_configure(&game);
    }
    // The hook of a site with another handler than the port's.
    void Swap(CheatSite site, GuestHookHandler installed, GuestHookHandler other) {
        REQUIRE(patched_ && pages_[places_[site].site] == 0xe9);
        as_the_port_ = false;
        int32_t displacement;
        std::memcpy(&displacement, pages_ + places_[site].site + 1, 4);
        uint8_t* const stub = pages_ + places_[site].site + 5 + displacement;
        const auto* const address = reinterpret_cast<const uint8_t*>(&installed);
        uint8_t* const place = std::search(stub, stub + guest_hook_stub_size(), address, address + sizeof(installed));
        REQUIRE(place != stub + guest_hook_stub_size());
        std::memcpy(place, &other, sizeof(other));
    }
    CheatRegisters Registers() const {
        const auto saved = [](Register r) {
            static constexpr std::pair<Register, uint16_t> kPlaces[] = {
                {&GuestState::rbx, offsetof(GuestRegs, rbx)}, {&GuestState::r12, offsetof(GuestRegs, r12)},
                {&GuestState::r13, offsetof(GuestRegs, r13)},
                {&GuestState::r14, offsetof(GuestRegs, r14)}, {&GuestState::r15, offsetof(GuestRegs, r15)}};
            for (const auto& [name, place] : kPlaces) {
                if (name == r) {
                    return place;
                }
            }
            return uint16_t(0);
        };
        return {saved(form.damage), saved(form.target), form.attacker ? saved(form.attacker) : uint16_t(0), int16_t(form.attacker_local),
                int16_t(form.scripted_local), saved(form.gain)};
    }

    // The first Japanese version has no unit that defends by itself.
    bool Knows(Class kind) const { return tables_[size_t(kind)] != 0; }
    Unit Make(Class kind, int side, int hp = 1000, float ep = 100.0f) const { return Unit(form.layout, tables_[size_t(kind)], side, hp, ep); }
    Unit Sentinel(int hp = 1000, float ep = 100.0f) const { return Make(Class::kSentinel, 0, hp, ep); }
    Unit Enemy(int hp = 1000, float ep = 100.0f) const { return Make(Class::kEnemy, 1, hp, ep); }
    Unit Terminal(int hp = 1000) const { return Make(Class::kTerminal, 0, hp); }

    // The unit whose turn it is, and the battle's terminal, as the game's objects lead to them.
    void Turn(const Unit* unit) {
        commands_[form.layout.active_unit / 8] = unit ? unit->address() : 0;
        turn_ = See(unit ? unit->address() : 0);
    }
    void Defend(const Unit* unit) {
        terminals_[form.layout.terminal / 8] = unit ? unit->address() : 0;
        defended_ = See(unit ? unit->address() : 0);
    }
    void NoBattle() { *Global(CHEAT_SITE_TERMINAL) = *Global(CHEAT_SITE_ACTIVE_UNIT) = 0; }
    // Another battle.
    void Links() {
        turn_ = defended_ = {};
        object_.assign(0x200, 0);
        battle_.assign(0x200, 0);
        terminals_.assign(0x200, 0);
        commands_.assign(0x200, 0);
        object_[form.layout.battle / 8] = Address(battle_);
        object_[form.layout.commands / 8] = Address(commands_);
        battle_[form.layout.terminals / 8] = Address(terminals_);
        *Global(CHEAT_SITE_TERMINAL) = *Global(CHEAT_SITE_ACTIVE_UNIT) = Address(object_);
    }

    // ------------------------------------------------------------ the game's code ---

    // The damage the game goes on with. `scripted`: a kill the game itself orders.
    int Damage(uint64_t target, uint64_t attacker, int amount, bool scripted = false) {
        GuestState state = Struck(target, attacker, amount, scripted);
        const Place& place = places_[CHEAT_SITE_DAMAGE];
        const bool whole = target && target % 8 == 0;
        hit_ = {See(target), See(attacker), amount, amount, scripted};
        Run(state, CHEAT_SITE_DAMAGE, place.site, whole ? place.end : place.site_end);
        const int going_on = hit_.dealt = int32_t(uint32_t(state.*form.damage));
        CHECK(Save<int32_t>(0xbc) == going_on);
        if (whole && !only_site_) {
            CHECK(int32_t(uint32_t(state.*form.target_hp)) == *reinterpret_cast<const int32_t*>(target + form.layout.health));
        }
        return going_on;
    }
    // A hit, and what is left of the target when the game took the damage off.
    int Hit(Unit& target, const Unit* attacker, int amount, bool scripted = false) {
        const int damage = Damage(target.address(), attacker ? attacker->address() : 0, amount, scripted);
        target.hp() = int(std::clamp<int64_t>(int64_t(target.hp()) - damage, 0, INT32_MAX));
        return damage;
    }

    // A weapon's cost comes off; the EP the unit has then.
    float Spend(Unit& unit, float cost) {
        GuestState state = Fresh();
        state.r14 = unit.address();
        Local<float>(-0x78) = Local<float>(-0x7c) = cost;
        Run(state, CHEAT_SITE_EP_SPEND, places_[CHEAT_SITE_EP_SPEND].start, places_[CHEAT_SITE_EP_SPEND].end);
        CHECK(state.r10 == unit.address());
        return unit.ep() = Float(state);
    }
    // Whether the EP is enough for a weapon.
    bool Enough(int cost, int ep) {
        Save<uint64_t>(0) = Address(save_) + 0x1000;
        Save<int32_t>(0x1000 + (form.layout.health == kLaterLayout.health ? 0x58 : 0x4c)) = cost;
        GuestState state = Fresh();
        state.rsi = uint32_t(ep);
        return uint8_t(Call(state, CHEAT_SITE_EP_CHECK));
    }
    // The wait the unit gets for a weapon.
    float Wait(const Unit& unit, int wait) {
        GuestState state = Fresh();
        state.r14 = unit.address();
        state.rdx = state.rbx = uint32_t(wait);
        Run(state, CHEAT_SITE_WEAPON_WAIT, places_[CHEAT_SITE_WEAPON_WAIT].start, places_[CHEAT_SITE_WEAPON_WAIT].site_end);
        CHECK(state.r10 == unit.address());
        return Float(state);
    }
    int BrainLoad(int before, int added) {
        GuestState state = Fresh();
        Save<int32_t>(0x378a8) = before;
        state.rbx = uint32_t(added);
        state.r13 = 0;
        state.r14 = 10000;
        Run(state, CHEAT_SITE_BRAIN_LOAD, places_[CHEAT_SITE_BRAIN_LOAD].site, places_[CHEAT_SITE_BRAIN_LOAD].end);
        return int32_t(uint32_t(state.rbx));
    }
    // `room`: what is missing to the most a pilot can have.
    int Experience(int gain, int room) {
        GuestState state = Fresh();
        state.rax = uint32_t(room);
        state.*form.gain = uint32_t(gain);
        Run(state, CHEAT_SITE_EXPERIENCE, places_[CHEAT_SITE_EXPERIENCE].site, places_[CHEAT_SITE_EXPERIENCE].end);
        const int given = int32_t(uint32_t(state.*form.gain));
        CHECK(only_site_ || Save<int32_t>(form.layout.health == kLaterLayout.health ? 0x3b0 : 0x390) == given);
        return given;
    }
    // Meta-Chips in tenths, as the game counts them. The most is applied by the code that follows.
    int64_t BattleChips(CheatSite site, int64_t have, int64_t gain) {
        GuestState state = Fresh();
        Save<int64_t>(form.layout.chips) = have;
        state.rbx = uint64_t(gain);
        Run(state, site, places_[site].site, places_[site].site_end);
        return std::min(int64_t(state.rbx), kMostChips);
    }
    int64_t StoryChips(int64_t have, int64_t gain) {
        GuestState state = Fresh();
        Save<int64_t>(form.layout.chips) = have;
        state.rcx = uint64_t(gain);
        state.rdx = uint64_t(kMostChips);
        Run(state, CHEAT_SITE_CHIPS_STORY, places_[CHEAT_SITE_CHIPS_STORY].site, places_[CHEAT_SITE_CHIPS_STORY].end);
        CHECK(only_site_ || state.rcx == state.rdx);
        return int64_t(state.rcx);
    }
    // ---- the real code on to where the game keeps the result; a made-up image has no such code ---

    bool IsReal() const { return real_; }
    // The HP the game's own code leaves the target with.
    int HealthAfter(Unit& target, const Unit* attacker, int amount, int most) {
        const bool later = form.layout.health == kLaterLayout.health;
        target.At<int32_t>(form.layout.health + 4) = most;
        target.At<uint64_t>(later ? 0x2158 : 0x6c0) = Address(save_);
        GuestState state = Struck(target.address(), attacker ? attacker->address() : 0, amount, false);
        state.*(later ? &GuestState::r15 : &GuestState::rcx) = 0; // the 0 it compares and clamps with
        const uint32_t site = places_[CHEAT_SITE_DAMAGE].site;
        Run(state, CHEAT_SITE_DAMAGE, site, Find(site, {0xff, 0x90})); // up to the call that tells the unit
        return target.hp();
    }
    float EpAfter(Unit& unit, float cost, float most) {
        unit.At<float>(form.layout.ep + 4) = most;
        GuestState state = Fresh();
        state.r14 = unit.address();
        Local<float>(-0x78) = Local<float>(-0x7c) = cost;
        const Place& place = places_[CHEAT_SITE_EP_SPEND];
        OnTheirOwn(place.site, [&] { Run(state, CHEAT_SITE_EP_SPEND, place.start, place.end); });
        return unit.ep();
    }
    // `left`: what the unit still waits for.
    float WaitAfter(Unit& unit, int wait, float left) {
        float& waits = unit.At<float>(form.layout.ep + 8);
        waits = left;
        GuestState state = Fresh();
        state.r14 = unit.address();
        state.rdx = state.rbx = uint32_t(wait);
        const Place& place = places_[CHEAT_SITE_WEAPON_WAIT];
        OnTheirOwn(place.site, [&] { Run(state, CHEAT_SITE_WEAPON_WAIT, place.start, place.site_end); });
        return waits;
    }
    int BrainLoadAfter(int before, int added) {
        GuestState state = Fresh();
        Save<int32_t>(0x378a8) = before;
        state.rbx = uint32_t(added);
        state.r13 = 0;
        state.r14 = 10000;
        const uint32_t site = places_[CHEAT_SITE_BRAIN_LOAD].site;
        Run(state, CHEAT_SITE_BRAIN_LOAD, site, Find(site, {0x42, 0x89, 0x8c, 0x28, 0xa8, 0x78, 0x03, 0x00}) + 8);
        return Save<int32_t>(0x378a8);
    }
    int64_t ChipsAfter(CheatSite site, int64_t have, int64_t gain) {
        GuestState state = Fresh();
        chips() = have;
        state.*(site == CHEAT_SITE_CHIPS_STORY ? &GuestState::rcx : &GuestState::rbx) = uint64_t(gain);
        state.rdx = uint64_t(kMostChips);
        Run(state, site, places_[site].site, Find(places_[site].site, {0x48, 0x89, 0x88, 0x88, 0x9d, 0x02, 0x00}) + 7);
        return chips();
    }
    int UsesAfter(int left) {
        Save<int32_t>(form.layout.meta_uses) = left;
        GuestState state = Fresh();
        const Place& place = places_[CHEAT_SITE_META_USE];
        OnTheirOwn(place.site, [&] { Run(state, CHEAT_SITE_META_USE, place.site, place.site_end); });
        return Save<int32_t>(form.layout.meta_uses);
    }
    uint64_t GaugeAfter(uint64_t have, uint64_t full) {
        const uint32_t at = form.layout.health == kLaterLayout.health ? 0xc8 : 0x158;
        Save<uint64_t>(at) = have;
        Save<uint64_t>(at + 8) = full;
        GuestState state = Fresh();
        state.rsi = 0;
        const Place& place = places_[CHEAT_SITE_META_GAUGE];
        OnTheirOwn(place.site, [&] { Run(state, CHEAT_SITE_META_GAUGE, place.site, place.site_end); });
        return Save<uint64_t>(at);
    }

    // The game's function that tells a menu how many Meta-Chips there are, whole.
    int64_t ShownChips() {
        const uint32_t function = places_[CHEAT_SITE_CHIPS_TOTAL].start - 1;
        CHECK(pages_[function] == 0x55);
        GuestState state = Fresh();
        Run(state, CHEAT_SITE_CHIPS_TOTAL, function, 0);
        return int64_t(state.rax);
    }
    int64_t& chips() { return Save<int64_t>(form.layout.chips); }

    // Whether the game goes on to take the use, or to empty the gauge.
    bool Takes(CheatSite site) {
        GuestState state = Fresh();
        Run(state, site, places_[site].site, places_[site].site_end);
        return state.r10 == Address(save_);
    }
    bool GaugeFull(uint64_t have, uint64_t full) {
        const uint32_t at = form.layout.health == kLaterLayout.health ? 0xc8 : 0x158;
        Save<uint64_t>(at) = have;
        Save<uint64_t>(at + 8) = full;
        GuestState state = Fresh();
        return uint8_t(Call(state, CHEAT_SITE_META_READY));
    }
    int Uses(int left, int most) {
        Save<int32_t>(form.layout.meta_uses) = left;
        Save<int32_t>(form.layout.meta_uses_most) = most;
        GuestState state = Fresh();
        return int32_t(uint32_t(Call(state, CHEAT_SITE_META_COUNT)));
    }
    // One of the game's own functions, by its address, asked about a unit.
    uint64_t Ask(uint64_t function, const Unit& unit) {
        GuestState state = Fresh();
        state.rdi = unit.address();
        guest_code_run(&state, reinterpret_cast<const void*>(function), 0);
        return state.rax;
    }

    // Goes through the hook of a site with these registers and nothing of the game's code after it.
    GuestState Through(CheatSite site, GuestState state) {
        Run(state, site, places_[site].site, places_[site].site_end);
        return state;
    }

    // What the pieces run by `run` leave in the registers, the flags and the save.
    template <typename Function> Trace Traced(Function run) {
        Trace all;
        record_ = &all;
        run();
        record_ = nullptr;
        return all;
    }
    // The same of every piece, for a set of ordinary values. `only_site` stops right after the replaced instructions.
    Trace Everything(bool only_site) {
        only_site_ = only_site;
        if (samples_.empty()) {
            samples_ = {Sentinel(), Enemy(700), Terminal()};
        }
        Unit &sentinel = samples_[0], &enemy = samples_[1], &terminal = samples_[2];
        sentinel.ep() = 100.0f;
        EmptySave();
        Turn(&sentinel);
        Defend(&terminal);
        Trace all = Traced([&] {
            for (const uint64_t flags : {0x202, 0x2d7, 0xad7, 0x246, 0x283}) {
                flags_ = flags;
                Damage(sentinel.address(), enemy.address(), 321);
                Damage(enemy.address(), sentinel.address(), 654);
                Damage(terminal.address(), enemy.address(), 987);
                Spend(sentinel, 5.5f);
                Enough(30, 20);
                Enough(20, 30);
                Wait(sentinel, 240);
                BrainLoad(400, 90);
                Experience(1200, 5000);
                Experience(1200, 700);
                BattleChips(CHEAT_SITE_CHIPS_PICKUP, 1000, 250);
                BattleChips(CHEAT_SITE_CHIPS_BONUS, 1000, 250);
                StoryChips(1000, 250);
                ShownChips();
                Takes(CHEAT_SITE_META_USE);
                Takes(CHEAT_SITE_META_GAUGE);
                GaugeFull(3, 9);
                GaugeFull(9, 9);
                Uses(0, 3);
                Uses(2, 3);
            }
        });
        flags_ = 0x202;
        only_site_ = false;
        return all;
    }

    // Every unit class of a real image: the runs of pointers to functions whose answer to "is this a unit" is yes.
    std::vector<uint64_t> UnitTables() const {
        std::vector<uint64_t> tables;
        uint64_t previous = 0, start = 0;
        const auto finish = [&] {
            const uint8_t compares[] = {0x83, 0xbf};
            if (previous >= start + 0x79 * 8 && Answers(start, Question(0x90)) &&
                !std::memcmp(pages_ + pointers_.at(start + Question(0xa0)), compares, 2)) {
                tables.push_back(start);
            }
        };
        for (const auto& [at, value] : pointers_) {
            if (at != previous + 8) {
                finish();
                start = at;
            }
            previous = at;
        }
        finish();
        return tables;
    }
    // The place of a question in this build's tables. The first Japanese version has one question less before the first of
    // these and another one less before the terminal's.
    uint32_t Question(uint32_t later) const { return form.layout.is_piloted == 0xa8 ? later - (later >= 0xf8 ? 16 : 8) : later; }
    uint64_t Function(uint64_t table, uint32_t question) const { return reinterpret_cast<uint64_t>(pages_) + pointers_.at(table + question); }
    // The game's own answer, read from the class's table and run.
    bool Answer(Class kind, uint32_t entry) {
        uint64_t function;
        std::memcpy(&function, reinterpret_cast<const uint8_t*>(tables_[size_t(kind)]) + entry, 8);
        return Ask(function, Make(kind, 0)) & 0xff;
    }

    std::string Name() const { return std::string(form.build) + (real_ ? ", the real code" : ", made-up image"); }
    // For the lines after a failure: it runs and changes nothing.
    std::string State() const {
        uint64_t battle;
        std::memcpy(&battle, Slot(CHEAT_SITE_TERMINAL), 8);
        const char* const elsewhere = hooked_image ? "on another image" : "nowhere";
        const char* const here = as_the_port_ ? "as the port installs them" : "changed by the test";
        const std::string fight = battle == Address(object_) ? "battle, terminal " + Who(defended_) + ", turn of " + Who(turn_)
                                  : battle                   ? "a foreign battle"
                                                             : "no battle";
        return Name() + ", hooks " + (hooked_image == pages_ ? here : elsewhere) + "; " + fight + "\n" + CheatsInEffect() + "\n" + LastPiece();
    }
    bool HooksAreHere() const { return patched_ && hooked_image == pages_ && as_the_port_; }

    const uint8_t* image() const { return pages_; }
    uint8_t* image() { return pages_; }
    uint64_t size() const { return size_; }
    uint64_t entry() const { return entry_point_; }
    uint32_t SiteOffset(int site) const { return places_[site].site; }
    uint32_t SiteEnd(int site) const { return places_[site].site_end; }

    const Form& form;

private:
    struct Place {
        uint32_t start, site, site_end, end; // of the signature, and of the replaced instructions in it
    };
    struct Seen { // a unit, as it was then
        uint64_t address = 0, table = 0;
        int side = 0, health = 0;
    };
    struct Blow {
        Seen target, attacker;
        int amount = 0, dealt = 0;
        bool scripted = false;
    };
    static constexpr uint32_t kMadeUpSize = 0x400000, kStandIns = 0x3e0000, kSlots = 0x3f0000, kAnswers = 0x3f0100, kTables = 0x3f1000;

    static size_t Room() { return (cheat_sites_stub_bytes() + text_watch_stub_bytes() + 0xffff) & ~size_t(0xffff); }
    template <typename T> static uint64_t Address(const std::vector<T>& data) { return reinterpret_cast<uint64_t>(data.data()); }

    Seen See(uint64_t unit) const {
        Seen seen{unit};
        if (unit && unit % 8 == 0) {
            const auto* const bytes = reinterpret_cast<const uint8_t*>(unit);
            std::memcpy(&seen.table, bytes, 8);
            std::memcpy(&seen.side, bytes + form.layout.side, 4);
            std::memcpy(&seen.health, bytes + form.layout.health, 4);
        }
        return seen;
    }
    std::string Who(const Seen& unit) const {
        if (!unit.address || unit.address % 8) {
            return unit.address ? "no unit" : "nobody";
        }
        const auto kind = std::find(tables_.begin(), tables_.end(), unit.table);
        return std::string(kind != tables_.end() && unit.table ? kClassNames[kind - tables_.begin()] : "unit of another class") + " (side " +
               std::to_string(unit.side) + ", HP " + std::to_string(unit.health) + ")";
    }
    std::string LastPiece() const {
        std::string text = "last: " + std::string(*last_.name ? last_.name : "nothing");
        if (last_.name == cheat_site_name(CHEAT_SITE_DAMAGE)) {
            text += " " + std::to_string(hit_.amount) + (hit_.scripted ? " ordered by the story" : "") + " by " + Who(hit_.attacker) + " on " +
                    Who(hit_.target) + " came out as " + std::to_string(hit_.dealt) + "; damage in " + NameOf(form.damage) + ", target in " +
                    NameOf(form.target) + ", attacker in " + NameOf(form.attacker);
            return text;
        }
        for (const auto& [name, at] : kRegisters) {
            if (last_.before.*at != last_.after.*at) {
                text += std::string("; ") + name + " " + Shown(last_.before.*at) + " to " + Shown(last_.after.*at);
            }
        }
        return text + "; xmm0 " + std::to_string(Float(last_.after));
    }

    void Allocate(uint64_t size) {
        size_ = size;
        pages_ = memory_.Allocate(size_ + Room());
    }
    void MakeUp() {
        Allocate(kMadeUpSize);
        std::memset(pages_, 0xcc, size_);
        cheat_sites_locate(pages_, size_, form.build, found_, nullptr, 0);
        const uint8_t yes[] = {0xb0, 0x01, 0xc3}, no[] = {0x31, 0xc0, 0xc3};
        std::memcpy(pages_ + kAnswers, yes, 3);
        std::memcpy(pages_ + kAnswers + 0x10, no, 3);
        for (size_t kind = 0; kind < size_t(Class::kCount); ++kind) {
            uint8_t* const table = pages_ + kTables + 0x400 * kind;
            tables_[kind] = reinterpret_cast<uint64_t>(table);
            for (size_t entry = 0; entry < 0x80; ++entry) {
                const bool answer = (entry * 8 == form.layout.is_piloted && Class(kind) == Class::kSentinel) ||
                                    (entry * 8 == form.layout.is_enemy && Class(kind) == Class::kEnemy) ||
                                    (entry * 8 == Question(0xf8) && Class(kind) == Class::kTerminal);
                const uint64_t function = reinterpret_cast<uint64_t>(pages_ + kAnswers + (answer ? 0 : 0x10));
                std::memcpy(table + 8 * entry, &function, 8);
            }
        }
    }
    void WriteCode() {
        for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
            const std::vector<uint8_t> code = CheatCode(form.build, CheatSite(site)).bytes;
            std::memcpy(pages_ + places_[site].start, code.data(), code.size());
        }
        const auto displace = [&](uint32_t at, uint32_t target) {
            const uint32_t displacement = target - (at + 4);
            std::memcpy(pages_ + at, &displacement, 4);
        };
        displace(places_[CHEAT_SITE_ACTIVE_UNIT].site, kSlots);
        displace(places_[CHEAT_SITE_TERMINAL].site, kSlots + 8);
        std::memset(pages_ + kSlots, 0, 16);
        uint32_t stand_in = kStandIns;
        for (const uint32_t call : {places_[CHEAT_SITE_EP_SPEND].site, places_[CHEAT_SITE_WEAPON_WAIT].site, places_[CHEAT_SITE_META_USE].site,
                                    places_[CHEAT_SITE_META_GAUGE].site, places_[CHEAT_SITE_CHIPS_TOTAL].start + 3}) {
            displace(call + 1, stand_in);
            stand_in += 0x20;
        }
        pages_[places_[CHEAT_SITE_CHIPS_TOTAL].start - 1] = 0x55;
        const uint8_t leave[] = {0x5d, 0xc3};
        std::memcpy(pages_ + places_[CHEAT_SITE_CHIPS_TOTAL].end, leave, 2);
    }
    void Link(const std::string& boot) {
        const auto word = [&](size_t at) { return ValueAt<uint64_t>(boot, at); };
        const uint64_t segments = word(24), relocations = word(32), imports = word(40);
        Allocate(word(8));
        size_t at = 96;
        at += 8 + word(at) * 56;
        at += 8 + word(at) * 24;
        const uint64_t code_size = word(at + 8);
        const size_t table = at + segments * 24 + imports * 128;
        Need(table + relocations * 32 + size_ == boot.size(), "its boot image is not whole");
        std::memcpy(pages_, boot.data() + (boot.size() - size_), size_);
        Need(cheat_sites_locate(pages_, size_, form.build, found_, nullptr, 0) == CHEAT_SITES_FOUND, "its code is not the verified one");
        for (uint64_t i = 0; i < relocations; ++i) {
            const uint64_t target = word(table + i * 32), kind = word(table + i * 32 + 8), value = word(table + i * 32 + 16);
            const uint64_t address = kind == 0 ? reinterpret_cast<uint64_t>(pages_) + value : 0;
            std::memcpy(pages_ + target, &address, 8);
            if (kind == 0 && value < code_size) {
                pointers_[target] = value;
            }
        }
    }

    bool Answers(uint64_t table, uint32_t question) const {
        const uint8_t yes[] = {0xb0, 0x01, 0xc3};
        return !std::memcmp(pages_ + pointers_.at(table + question), yes, 3);
    }
    // One class of each kind, of a real image.
    void ChooseClasses() {
        if (pointers_.empty()) {
            return;
        }
        static constexpr std::pair<uint32_t, Class> kKinds[] = {{0xb0, Class::kSentinel},  {0xc8, Class::kEnemy},      {0xd8, Class::kShot},
                                                                {0xe0, Class::kDefending}, {0xe8, Class::kDeployable}, {0xf8, Class::kTerminal}};
        for (const uint64_t table : UnitTables()) {
            for (const auto& [question, kind] : kKinds) {
                if (Answers(table, Question(question))) {
                    if (!Knows(kind)) {
                        tables_[size_t(kind)] = reinterpret_cast<uint64_t>(pages_) + table;
                    }
                    break;
                }
            }
        }
        for (size_t kind = 0; kind < tables_.size(); ++kind) {
            Need(tables_[kind] != 0 || (Class(kind) == Class::kDefending && form.layout.is_piloted == 0xa8), kClassNames[kind]);
        }
    }

    const uint8_t* Slot(CheatSite link) const {
        int32_t displacement;
        std::memcpy(&displacement, pages_ + places_[link].site, 4);
        return pages_ + places_[link].site + 4 + displacement;
    }
    uint64_t* Global(CheatSite link) { return reinterpret_cast<uint64_t*>(const_cast<uint8_t*>(Slot(link))); }

    // A hit as the game's code has it in its registers and locals when it comes to the damage.
    GuestState Struck(uint64_t target, uint64_t attacker, int amount, bool scripted) {
        GuestState state = Fresh();
        state.*form.damage = uint32_t(amount);
        state.*form.target = target;
        if (form.attacker) {
            state.*form.attacker = attacker;
        } else {
            Local<uint64_t>(form.attacker_local) = attacker;
        }
        Local<uint8_t>(form.scripted_local) = scripted;
        return state;
    }
    // Where the code after a site has these bytes, close to it and only once.
    uint32_t Find(uint32_t site, std::initializer_list<uint8_t> code) const {
        const uint8_t *const from = pages_ + site + 5, *const end = pages_ + site + 0x70;
        const uint8_t* const at = std::search(from, end, code.begin(), code.end());
        Need(real_ && at != end && std::search(at + 1, end, code.begin(), code.end()) == end, "the code after a place is another");
        return uint32_t(at - pages_);
    }
    // With the function the call goes to as the game has it.
    template <typename Function> void OnTheirOwn(uint32_t call, Function run) {
        const auto& [target, own] = stood_in_.at(call);
        std::array<uint8_t, 12> stand_in;
        std::memcpy(stand_in.data(), pages_ + target, stand_in.size());
        std::memcpy(pages_ + target, own.data(), own.size());
        run();
        std::memcpy(pages_ + target, stand_in.data(), stand_in.size());
    }

    // The function a call goes to only tells that it was called, or gives the save.
    void StandIn(uint32_t call, bool gives_save) {
        Need(pages_[call] == 0xe8, "a call is not where it should be");
        int32_t displacement;
        std::memcpy(&displacement, pages_ + call + 1, 4);
        const uint32_t target = call + 5 + uint32_t(displacement);
        Need(target + 12 <= size_, "a call leads out of the image");
        for (const Place& place : places_) {
            Need(target >= place.end || target + 12 <= place.start, "a call leads to a place of the cheats");
        }
        std::pair<uint32_t, std::array<uint8_t, 12>>& kept = stood_in_[call];
        kept.first = target;
        std::memcpy(kept.second.data(), pages_ + target, kept.second.size());
        if (gives_save) {
            const uint64_t save = Address(save_);
            const uint8_t head[] = {0x48, 0xb8};
            std::memcpy(pages_ + target, head, 2);
            std::memcpy(pages_ + target + 2, &save, 8);
            pages_[target + 10] = 0xc3;
        } else {
            const uint8_t code[] = {0x49, 0x89, 0xfa, 0xc3}; // mov r10, rdi; ret
            std::memcpy(pages_ + target, code, 4);
        }
    }

    template <typename T> T& Save(size_t offset) { return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(save_.data()) + offset); }
    template <typename T> T& Local(int offset) { return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(frame_.data()) + 0x400 + offset); }
    static float Float(const GuestState& state) {
        float value;
        std::memcpy(&value, state.xmm[0], 4);
        return value;
    }

    GuestState Fresh() const {
        GuestState state;
        std::memset(&state, 0, sizeof(state));
        for (const Register r : {&GuestState::rax, &GuestState::rbx, &GuestState::rcx, &GuestState::rdx, &GuestState::rsi, &GuestState::rdi,
                                 &GuestState::r8, &GuestState::r9, &GuestState::r11, &GuestState::r12, &GuestState::r13, &GuestState::r14,
                                 &GuestState::r15}) {
            state.*r = Address(save_);
        }
        state.rbp = Address(frame_) + 0x400;
        state.rflags = flags_;
        for (int i = 0; i < 16; ++i) {
            for (int b = 0; b < 16; ++b) {
                state.xmm[i][b] = uint8_t(0x11 * i + 7 * b + 1);
            }
        }
        return state;
    }
    // `to` 0: until the code returns.
    void Run(GuestState& state, CheatSite site, uint32_t from, uint32_t to) {
        if (patched_ && hooked_image != pages_) {
            throw StaleHooks(Name() + ": the hooks do not work on this image any more");
        }
        if (only_site_ && to) {
            for (const Place& place : places_) {
                to = place.end == to ? place.site_end : to;
            }
        }
        std::array<uint8_t, 14> kept{}, leave{0xff, 0x25};
        if (to) {
            const uint64_t end = reinterpret_cast<uint64_t>(guest_code_end);
            std::memcpy(leave.data() + 6, &end, 8);
            std::memcpy(kept.data(), pages_ + to, kept.size());
            std::memcpy(pages_ + to, leave.data(), leave.size());
        }
        last_.name = cheat_site_name(site);
        last_.before = state;
        guest_code_run(&state, pages_ + from, to != 0);
        last_.after = state;
        if (to) {
            std::memcpy(pages_ + to, kept.data(), kept.size());
        }
        if (record_) {
            size_t n = 0;
            for (const size_t at : {size_t(0xbc), size_t(0x390), size_t(0x3b0), size_t(form.layout.chips), size_t(0x378a8)}) {
                last_.save[n++] = Save<uint64_t>(at);
            }
            record_->push_back(last_);
        }
    }
    uint64_t Call(GuestState& state, CheatSite site) {
        Run(state, site, places_[site].start, 0);
        return state.rax;
    }

    Pages memory_;
    bool as_the_port_ = false, patched_ = false, real_ = false;
    CheatSiteFound found_[CHEAT_SITE_COUNT]{};
    std::array<Place, CHEAT_SITE_COUNT> places_{};
    std::array<uint64_t, size_t(Class::kCount)> tables_{};
    std::map<uint64_t, uint64_t> pointers_; // of a real image: the place, and the offset it leads to
    uint8_t* pages_ = nullptr;
    uint64_t size_ = 0, entry_point_ = 0, flags_ = 0x202;
    std::vector<uint8_t> prepared_;
    std::map<uint32_t, std::pair<uint32_t, std::array<uint8_t, 12>>> stood_in_; // by call: its function, and what was there
    Trace* record_ = nullptr;
    Piece last_;
    Blow hit_;
    Seen turn_, defended_;
    std::vector<Unit> samples_;
    bool only_site_ = false;
    CheatLayout layout_{};
    CheatRegisters registers_{};
    std::vector<uint64_t> save_ = std::vector<uint64_t>(0x8000), frame_ = std::vector<uint64_t>(0x100);
    std::vector<uint64_t> object_, battle_, terminals_, commands_;
};

} // namespace lab
