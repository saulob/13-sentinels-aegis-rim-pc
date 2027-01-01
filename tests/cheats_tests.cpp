// Issue 11: the cheats, from tsr.ini to what the game's own code does with them. The settings, the session, the locator, the
// hooks and their installation are the port's own code. The hooks run inside the pieces of game code they change, taken from
// the real boot images where they are and written into an empty image otherwise (cheat_lab.h); the units, the save and the
// subtraction of a hit's damage are made up. No window, no save file, and nothing of the game starts, so what a battle looks
// like with a cheat on needs a running game.
#include "edition_lab.h"
#include "cheat_lab.h"
#include "announced.h"

#include <atomic>
#include <thread>

#include "code_signature.h"
#include "log_scrubber.h"
#include "lzcnt_compat.h"
#include "settings.h"
#include "tsr_launcher.h"

using namespace edition;

namespace {

constexpr const char* kBuildKeys[] = {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02", "CUSA19620-1.00", "CUSA19620-1.01",
                                      "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"};
constexpr char kNoImages[] = "no real boot image is here (cache\\test-images or TSR_TEST_IMAGES), so the game's own code did not run";

const Form& MainForm() { return FormOf("CUSA19610-1.02"); }
Game& Main() { // the made-up image most scenarios use, as after a start; scenarios 86 to 94 repeat them on every build's code
    static Game game(MainForm());
    return game.Ready();
}
std::string FirstOf(const std::vector<std::string>& lines) {
    std::string text;
    for (size_t i = 0; i < std::min<size_t>(lines.size(), 3); ++i) {
        text += lines[i] + "\n";
    }
    return lines.size() > 3 ? text + "and " + std::to_string(lines.size() - 3) + " more" : text;
}

// ------------------------------------------------------------------- settings ---

struct Ini {
    TempFolder temp;
    fs::path file = temp.path() / "user" / "tsr.ini";
    Ini() = default;
    explicit Ini(std::string_view text) { Write(file, text); }
    std::string path() const { return Utf8(file); }
};

using Stored = std::array<int, CHEAT_COUNT>;
Stored StoredIn(const Ini& ini) {
    Stored values;
    values.fill(-1);
    tsr_cheats(ini.path().c_str(), values.data());
    return values;
}
Stored StoredIn(std::string_view text) { return StoredIn(Ini(text)); }
const Stored kAllOff{};
Stored Just(CheatId id, int value) {
    Stored values{};
    values[id] = value;
    return values;
}
std::string Line(CheatId id, std::string_view value) { return std::string(cheat_info(id)->key) + " = " + std::string(value) + "\n"; }

// What the loader does when the game starts, on a build with every cheat.
void Start(const Ini& ini) {
    const Stored values = StoredIn(ini);
    cheats_start(values.data());
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        CHECK(cheat_value(CheatId(id)) == 0 && cheat_unavailable(CheatId(id)) != nullptr);
        cheat_set_unavailable(CheatId(id), nullptr);
    }
}
Stored InEffect() {
    Stored values;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        values[id] = cheat_value(CheatId(id));
    }
    return values;
}

void OffByDefault() {
    for (const ManagedSetting& setting : ManagedSettings()) {
        CHECK(!setting.key.starts_with("cheat_") || setting.default_value == "0");
    }
    std::set<std::string> keys, names;
    int stored = 0;
    for (int i = 0; i < CHEAT_COUNT; ++i) {
        const CheatInfo& cheat = *cheat_info(CheatId(i));
        CHECK(cheat.id == i && *cheat.name && *cheat.description);
        CHECK(names.insert(cheat.name).second);
        CHECK((cheat.key == nullptr) == (cheat.kind == CHEAT_ACTION));
        CHECK(!cheat.key || keys.insert(cheat.key).second);
        CHECK(cheat.kind == CHEAT_ACTION || (cheat.value_count >= 2 && cheat.values[0] == 0));
        CHECK(std::string_view(cheat_value_name(cheat.id, 0)) == "Off");
        stored += cheat.key && std::any_of(ManagedSettings().begin(), ManagedSettings().end(),
                                           [&](const ManagedSetting& setting) { return setting.key == cheat.key; });
    }
    CHECK(stored == CHEAT_COUNT - 1);
    CHECK(!cheat_info(CHEAT_COUNT) && !cheat_info(CheatId(-1)));
}
void NoFile() {
    const Ini ini;
    CHECK(StoredIn(ini) == kAllOff);
    Stored values;
    values.fill(-1);
    tsr_cheats(nullptr, values.data());
    CHECK(values == kAllOff);
    Start(ini);
    CHECK(InEffect() == kAllOff);
}
void OldFile() {
    const Ini ini("# 13 Sentinels: Aegis Rim user settings\nskip_intro = 1\ncontroller_icons = xbox\nkey_cross = x\n");
    CHECK(StoredIn(ini) == kAllOff);
    LauncherSettings settings(ini.file);
    settings.Set(cheat_info(CHEAT_INFINITE_EP)->key, "1");
    CHECK(settings.Save());
    const std::string text = Read(ini.file);
    CHECK(Has(text, "skip_intro = 1") && Has(text, "controller_icons = xbox") && Has(text, "key_cross = x"));
    CHECK(StoredIn(ini) == Just(CHEAT_INFINITE_EP, 1));
}
void InvalidFile() {
    std::string noise;
    for (int i = 0; i < 400; ++i) {
        noise += char(1 + i * 37 % 255);
    }
    for (const std::string& text : {noise, std::string("cheat_infinite_health\n= 1\n[cheats]\ncheat_infinite_ep : 1\n"),
                                    std::string("cheat_infinite_health = 1x\ncheat_damage_multiplier = 2 x\n")}) {
        CHECK(StoredIn(text) == kAllOff);
    }
    CHECK(StoredIn(noise + "\ncheat_infinite_ep = 1\n") == Just(CHEAT_INFINITE_EP, 1));
}
void Persistence() {
    for (int i = 0; i < CHEAT_COUNT; ++i) {
        const CheatInfo& cheat = *cheat_info(CheatId(i));
        const Ini ini;
        for (int v = cheat.value_count - 1; v >= 0; --v) {
            LauncherSettings settings(ini.file);
            settings.Set(cheat.key, std::to_string(cheat.values[v]));
            CHECK(settings.Save());
            CHECK(StoredIn(ini) == Just(cheat.id, cheat.values[v]));
        }
    }
}
void ResetToDefaults() {
    const Ini ini("cheat_infinite_health = 1\ncheat_damage_multiplier = 100\ncontroller_icons = xbox\n");
    LauncherSettings settings(ini.file);
    settings.ResetToDefaults();
    CHECK(settings.Save());
    CHECK(StoredIn(ini) == kAllOff);
    CHECK(LauncherSettings(ini.file).Get(kControllerIconsKey) == "xbox");
}
void RefusedValues(CheatKind kind, std::initializer_list<const char*> values) {
    for (int i = 0; i < CHEAT_COUNT; ++i) {
        const CheatInfo& cheat = *cheat_info(CheatId(i));
        for (const char* value : values) {
            if (cheat.kind == kind) {
                const About about(std::string(cheat.key) + " = \"" + value + "\"");
                CHECK(StoredIn(Line(cheat.id, value)) == kAllOff);
                CHECK(!IsValidSetting(cheat.key, value));
                CHECK(cheat_parse(cheat.id, value) == 0);
            }
        }
    }
    Stored values_in_memory;
    for (const int value : {-1, 3, 7, 1000, INT32_MAX, INT32_MIN}) { // as a damaged table would hand them over
        values_in_memory.fill(value);
        cheats_start(values_in_memory.data());
        for (int i = 0; i < CHEAT_COUNT; ++i) {
            cheat_set_unavailable(CheatId(i), nullptr);
        }
        CHECK(InEffect() == kAllOff);
        CHECK(!cheat_choose(CHEAT_DAMAGE_MULTIPLIER, value) && !cheat_choose(CHEAT_INFINITE_HEALTH, value));
        CHECK(InEffect() == kAllOff);
    }
}
void OutOfRange() { RefusedValues(CHEAT_SWITCH, {"2", "-1", "+1", "on", "true", "01x", "99999999999999999999", "0x1", "1.0"}); }
void WrongMultipliers() { RefusedValues(CHEAT_MULTIPLIER, {"1", "3", "-2", "2x", "1000", "2147483649", "4294967298", "10.0", "1e2", "nan"}); }
void WithoutLauncher() {
    const Ini ini("show_launcher = 0\ncheat_infinite_health = 1\ncheat_experience_multiplier = 5\n");
    CHECK(!LauncherWanted(true, false, false, false));
    Start(ini);
    Stored expected = Just(CHEAT_INFINITE_HEALTH, 1);
    expected[CHEAT_EXPERIENCE_MULTIPLIER] = 5;
    CHECK(InEffect() == expected);
}
void Restart() {
    const Ini ini("cheat_infinite_health = 1\n");
    const std::string before = Read(ini.file);
    for (int start = 0; start < 3; ++start) {
        Start(ini);
        CHECK(InEffect() == Just(CHEAT_INFINITE_HEALTH, 1));
        CHECK(cheat_choose(CHEAT_INFINITE_HEALTH, 0) && cheat_choose(CHEAT_INFINITE_EP, 1));
        CHECK(InEffect() == Just(CHEAT_INFINITE_EP, 1));
        CHECK(Read(ini.file) == before);
    }
}

// --------------------------------------------------------------------- health ---

void NormalDamage(Game& g) {
    Cheat();
    Unit sentinel = g.Sentinel(1000), enemy = g.Enemy(800);
    CHECK(g.Hit(sentinel, &enemy, 300) == 300 && sentinel.hp() == 700);
    CHECK(g.Hit(enemy, &sentinel, 300) == 300 && enemy.hp() == 500);
    CHECK(g.Hit(sentinel, &enemy, 5000) == 5000 && sentinel.hp() == 0);
}
void NoDamage(Game& g) {
    Cheat({{CHEAT_INFINITE_HEALTH, 1}});
    const Unit enemy = g.Enemy();
    Unit sentinel = g.Sentinel(1000);
    const std::vector<uint64_t> before = sentinel.bytes();
    for (const int amount : {1, 999, 1000, 1001, 9999999, INT32_MAX}) { // a part of the HP, all of it and more
        CHECK(g.Hit(sentinel, &enemy, amount) == 0);
    }
    CHECK(g.Hit(sentinel, nullptr, 50) == 0); // of nobody: the ground, an effect that lasts
    CHECK(sentinel.bytes() == before);
}
void FatalDamage(Game& g) {
    const Unit enemy = g.Enemy();
    Unit sentinel = g.Sentinel(1);
    Cheat({{CHEAT_INFINITE_HEALTH, 1}});
    CHECK(g.Hit(sentinel, &enemy, 9000) == 0 && sentinel.hp() == 1);
    Cheat();
    CHECK(g.Hit(sentinel, &enemy, 9000) == 9000 && sentinel.hp() == 0);
}
void PartialDamage(Game& g) {
    const Unit enemy = g.Enemy();
    Unit sentinel = g.Sentinel(500);
    Cheat({{CHEAT_INFINITE_HEALTH, 1}});
    CHECK(g.Hit(sentinel, &enemy, 20) == 0 && sentinel.hp() == 500); // stays, and does not fill up either
}
void MostHealth(Game& g) {
    const Unit enemy = g.Enemy();
    Cheat({{CHEAT_INFINITE_HEALTH, 1}});
    for (const int hp : {9999999, INT32_MAX}) {
        Unit sentinel = g.Sentinel(hp);
        CHECK(g.Hit(sentinel, &enemy, 100) == 0 && sentinel.hp() == hp);
    }
}
void Healing(Game& g) {
    for (const CheatValues& on : {CheatValues{}, CheatValues{{CHEAT_INFINITE_HEALTH, 1}}, kEverything}) {
        Cheat(on);
        const Unit sentinel = g.Sentinel(10), enemy = g.Enemy(10);
        for (const int amount : {0, -1, -400, INT32_MIN}) {
            CHECK(g.Damage(sentinel.address(), sentinel.address(), amount) == amount);
            CHECK(g.Damage(enemy.address(), sentinel.address(), amount) == amount);
        }
    }
}
void Repair(Game& g) {
    const Unit enemy = g.Enemy();
    Unit sentinel = g.Sentinel(100);
    Cheat({{CHEAT_INFINITE_HEALTH, 1}});
    g.Hit(sentinel, &enemy, 50);
    sentinel.hp() = 900; // the game repairs it: nothing puts an earlier value back
    CHECK(g.Hit(sentinel, &enemy, 50) == 0 && sentinel.hp() == 900);
    sentinel.hp() = 0;
    CHECK(g.Hit(sentinel, &enemy, 50) == 0 && sentinel.hp() == 0); // and nothing is brought back to life
}
void EnemiesGetNoHealth(Game& g) {
    Cheat({{CHEAT_INFINITE_HEALTH, 1}, {CHEAT_INFINITE_TERMINAL_HEALTH, 1}});
    const Unit sentinel = g.Sentinel();
    Unit enemy = g.Enemy(1000);
    CHECK(g.Hit(enemy, &sentinel, 400) == 400 && enemy.hp() == 600);
    CHECK(g.Hit(enemy, &sentinel, 600) == 600 && enemy.hp() == 0);
}
void TerminalOnItsOwn(Game& g) {
    const Unit enemy = g.Enemy();
    Unit sentinel = g.Sentinel(), terminal = g.Terminal();
    g.Defend(&terminal);
    Cheat({{CHEAT_INFINITE_HEALTH, 1}});
    CHECK(g.Hit(terminal, &enemy, 100) == 100);
    CHECK(g.Hit(sentinel, &enemy, 100) == 0);
    Cheat({{CHEAT_INFINITE_TERMINAL_HEALTH, 1}});
    CHECK(g.Hit(terminal, &enemy, 100) == 0);
    CHECK(g.Hit(sentinel, &enemy, 100) == 100);
    g.Defend(nullptr);
}
void HealthMatrix(Game& g) {
    constexpr int kHit = 70;
    for (const bool health : {false, true}) {
        for (const bool terminal_health : {false, true}) {
            const About about(std::string("Infinite Health ") + (health ? "on" : "off") + ", Infinite Terminal Health " +
                              (terminal_health ? "on" : "off"));
            CheatValues on;
            if (health) {
                on[CHEAT_INFINITE_HEALTH] = 1;
            }
            if (terminal_health) {
                on[CHEAT_INFINITE_TERMINAL_HEALTH] = 1;
            }
            Cheat(on);
            const Unit attacker = g.Enemy();
            std::vector<Unit> earlier;
            for (const char* when : {"a battle", "the next battle", "back at the title", "another state loaded"}) {
                const About then(when, [&g] { return g.State(); });
                const bool battle = std::string_view(when) != "back at the title";
                Unit sentinel = g.Sentinel(), terminal = g.Terminal(), enemy = g.Enemy(), deployed = g.Make(Class::kDeployable, 0),
                     destroyed = g.Sentinel(0), unknown = g.Sentinel();
                unknown.table() = 0;
                g.Links();
                battle ? g.Defend(&terminal) : g.NoBattle();
                CHECK(g.Hit(sentinel, &attacker, kHit) == (health ? 0 : kHit));
                CHECK(g.Hit(terminal, &attacker, kHit) == (terminal_health && battle ? 0 : kHit));
                CHECK(g.Hit(enemy, &attacker, kHit) == kHit);
                CHECK(g.Hit(enemy, &sentinel, kHit) == kHit);
                CHECK(g.Hit(unknown, &attacker, kHit) == kHit);
                CHECK(g.Hit(deployed, &attacker, kHit) == kHit);
                CHECK(g.Hit(destroyed, &attacker, kHit) == (health ? 0 : kHit));
                CHECK(destroyed.hp() == 0);
                for (Unit& old : earlier) {
                    CHECK(g.Hit(old, &attacker, kHit) == kHit);
                }
                earlier.push_back(std::move(terminal));
            }
            g.Links();
        }
    }
}
void TerminalAfterHealth(Game& g) {
    const Unit enemy = g.Enemy();
    Unit sentinel = g.Sentinel(), terminal = g.Terminal();
    g.Defend(&terminal);
    Cheat({{CHEAT_INFINITE_HEALTH, 1}});
    const std::pair<bool, bool> turns[] = {{true, false}, {false, false}, {false, true}, {true, true}, {false, true}, {true, false}};
    for (int round = 0; round < 2; ++round) {
        for (const auto& [health, terminal_health] : turns) { // switched in the running game, one after the other
            const About about(std::string("health ") + (health ? "on" : "off") + ", terminal health " + (terminal_health ? "on" : "off"));
            cheat_choose(CHEAT_INFINITE_HEALTH, health);
            cheat_choose(CHEAT_INFINITE_TERMINAL_HEALTH, terminal_health);
            CHECK(g.Hit(sentinel, &enemy, 10) == (health ? 0 : 10));
            CHECK(g.Hit(terminal, &enemy, 10) == (terminal_health ? 0 : 10));
        }
    }
    g.Defend(nullptr);
}
void TerminalChanges(Game& g) {
    Cheat({{CHEAT_INFINITE_TERMINAL_HEALTH, 1}});
    const Unit enemy = g.Enemy();
    Unit first = g.Terminal(), second = g.Terminal();
    const auto defends = [&](const Unit* defended) {
        CHECK(g.Damage(first.address(), enemy.address(), 30) == (defended == &first ? 0 : 30));
        CHECK(g.Damage(second.address(), enemy.address(), 30) == (defended == &second ? 0 : 30));
    };
    const Unit* const terminals[] = {&first, &second, nullptr, &second, &first};
    for (const Unit* terminal : terminals) {
        g.Defend(terminal);
        defends(terminal);
    }
    g.Links(); // the battle is over, and `first` was its terminal
    defends(nullptr);
    first.table() = g.Enemy().table(); // an enemy of the next battle in the same place
    first.side() = 1;
    CHECK(g.Damage(first.address(), g.Sentinel().address(), 30) == 30);
    g.Defend(&second);
    defends(&second);
    g.Links();
}
void SourceAndTarget(Game& g) {
    const Unit sentinel = g.Sentinel(), enemy = g.Enemy(5000), terminal = g.Terminal();
    g.Defend(&terminal);
    const struct {
        const char* name;
        CheatValues on;
        int to_enemy, to_sentinel, terminal_to_enemy, enemy_to_terminal;
    } rows[] = {{"no cheat", {}, 40, 40, 40, 40},
                {"Infinite Health", {{CHEAT_INFINITE_HEALTH, 1}}, 40, 0, 40, 40},
                {"Infinite Terminal Health", {{CHEAT_INFINITE_TERMINAL_HEALTH, 1}}, 40, 40, 40, 0},
                {"Damage Multiplier", {{CHEAT_DAMAGE_MULTIPLIER, 4}}, 160, 40, 160, 40},
                {"One Hit Kill", {{CHEAT_ONE_HIT_KILL, 1}}, 5000, 40, 5000, 40},
                {"all", kEverything, 5000, 0, 5000, 0}};
    for (const auto& row : rows) {
        const About about(row.name);
        Cheat(row.on);
        CHECK(g.Damage(enemy.address(), sentinel.address(), 40) == row.to_enemy);
        CHECK(g.Damage(sentinel.address(), enemy.address(), 40) == row.to_sentinel);
        CHECK(g.Damage(enemy.address(), terminal.address(), 40) == row.terminal_to_enemy);
        CHECK(g.Damage(terminal.address(), enemy.address(), 40) == row.enemy_to_terminal);
    }
    g.Defend(nullptr);
}

// What the cheats promise about a hit. It shares nothing with the port's hooks.
struct Party {
    std::optional<Class> kind; // nobody without one
    int side = 0;
    bool defended = false;
};
int Promised(const Party& target, const Party& attacker, int amount, int health, const CheatValues& on) {
    const bool ours = target.kind == Class::kSentinel && target.side == 0;
    const bool theirs = target.kind == Class::kEnemy && target.side == 1 && attacker.kind && attacker.side == 0;
    if ((ours && on.contains(CHEAT_INFINITE_HEALTH)) || (target.defended && on.contains(CHEAT_INFINITE_TERMINAL_HEALTH))) {
        return 0;
    }
    if (theirs && on.contains(CHEAT_ONE_HIT_KILL)) {
        return std::max(amount, health);
    }
    return theirs && on.contains(CHEAT_DAMAGE_MULTIPLIER) ? amount * on.at(CHEAT_DAMAGE_MULTIPLIER) : amount;
}
std::string TellParty(const Party& party) {
    if (!party.kind) {
        return "nobody";
    }
    return std::string(party.defended ? "defended " : "") + kClassNames[size_t(*party.kind)] + " of side " + std::to_string(party.side);
}
constexpr int kNoSuchClass = -1;
struct Hits {
    std::vector<int> dealt; // case by case in the same order on every image
    std::vector<std::string> wrong;
};
Hits EveryHit(Game& g) {
    constexpr int kAmount = 50, kHealth = 640;
    const CheatValues sets[] = {{},
                                {{CHEAT_INFINITE_HEALTH, 1}},
                                {{CHEAT_INFINITE_TERMINAL_HEALTH, 1}},
                                {{CHEAT_DAMAGE_MULTIPLIER, 4}},
                                {{CHEAT_ONE_HIT_KILL, 1}},
                                kEverything};
    std::vector<Party> targets, attackers(1);
    for (int kind = 0; kind < int(Class::kCount); ++kind) {
        for (const int side : {0, 1, 2}) {
            targets.push_back({Class(kind), side, false});
        }
    }
    attackers.insert(attackers.end(), targets.begin(), targets.end());
    targets.push_back({Class::kTerminal, 0, true});
    Hits hits;
    for (const CheatValues& on : sets) {
        Cheat(on);
        for (const Party& target : targets) {
            const Unit unit = g.Make(*target.kind, target.side, kHealth);
            g.Defend(target.defended ? &unit : nullptr);
            for (const Party& attacker : attackers) {
                if (!g.Knows(*target.kind) || (attacker.kind && !g.Knows(*attacker.kind))) {
                    hits.dealt.push_back(kNoSuchClass);
                    continue;
                }
                const Unit from = g.Make(attacker.kind.value_or(Class::kSentinel), attacker.side, kHealth);
                const int dealt = g.Damage(unit.address(), attacker.kind ? from.address() : 0, kAmount);
                const int promised = Promised(target, attacker, kAmount, kHealth, on);
                hits.dealt.push_back(dealt);
                if (dealt != promised) {
                    hits.wrong.push_back(CheatsInEffect() + ": " + std::to_string(kAmount) + " by " + TellParty(attacker) + " on " +
                                         TellParty(target) + " came out as " + std::to_string(dealt) + ", promised " + std::to_string(promised));
                }
            }
        }
    }
    g.Defend(nullptr);
    return hits;
}
void EveryHitAsPromised(Game& g) {
    const Hits hits = EveryHit(g);
    const About about("every attacker on every target", [&hits] { return FirstOf(hits.wrong); });
    CHECK(hits.wrong.empty());
    CHECK(hits.dealt.size() == 6 * 19 * 19);
}
void UnknownUnits(Game& g) {
    const Unit enemy = g.Enemy();
    Unit defended = g.Terminal();
    g.Defend(&defended);
    for (const CheatValues& on : {CheatValues{{CHEAT_INFINITE_HEALTH, 1}, {CHEAT_INFINITE_TERMINAL_HEALTH, 1}}, kEverything}) {
        Cheat(on);
        for (const Class kind : {Class::kDeployable, Class::kDefending, Class::kShot, Class::kTerminal}) {
            for (const int side : {0, 1}) {
                if (g.Knows(kind)) {
                    Unit unit = g.Make(kind, side);
                    CHECK(g.Hit(unit, &enemy, 70) == 70);
                }
            }
        }
        for (const int side : {1, 2, -1}) { // a Sentinel that is not on the player's side
            Unit sentinel = g.Make(Class::kSentinel, side);
            CHECK(g.Hit(sentinel, &enemy, 70) == 70);
        }
    }
    g.Defend(nullptr);
}
void Destroyed(Game& g) {
    Cheat(kEverything);
    const Unit sentinel = g.Sentinel();
    Unit enemy = g.Enemy(0);
    CHECK(g.Hit(enemy, &sentinel, 25) == 25 && enemy.hp() == 0);
    Unit fallen = g.Sentinel(0);
    CHECK(g.Hit(fallen, &enemy, 25) == 0 && fallen.hp() == 0);
}
void OffInBattle(Game& g) {
    const Unit enemy = g.Enemy();
    Unit sentinel = g.Sentinel(1000);
    Cheat({{CHEAT_INFINITE_HEALTH, 1}});
    CHECK(g.Hit(sentinel, &enemy, 100) == 0);
    CHECK(cheat_choose(CHEAT_INFINITE_HEALTH, 0));
    CHECK(g.Hit(sentinel, &enemy, 100) == 100 && sentinel.hp() == 900);
    CHECK(cheat_choose(CHEAT_INFINITE_HEALTH, 1));
    CHECK(g.Hit(sentinel, &enemy, 100) == 0 && sentinel.hp() == 900);
}
void OtherSentinel(Game& g) {
    const Unit enemy = g.Enemy();
    Unit first = g.Sentinel(300), second = g.Sentinel(80);
    Cheat({{CHEAT_INFINITE_HEALTH, 1}});
    for (Unit* unit : {&first, &second, &first}) {
        g.Turn(unit);
        CHECK(g.Hit(first, &enemy, 100) == 0 && g.Hit(second, &enemy, 100) == 0);
    }
    CHECK(first.hp() == 300 && second.hp() == 80);
    g.Turn(nullptr);
}
void BattleAgain(Game& g) {
    Cheat({{CHEAT_INFINITE_HEALTH, 1}, {CHEAT_INFINITE_TERMINAL_HEALTH, 1}, {CHEAT_INFINITE_EP, 1}});
    std::vector<Unit> battles;
    for (int battle = 0; battle < 3; ++battle) {
        const Unit enemy = g.Enemy();
        Unit sentinel = g.Sentinel(), terminal = g.Terminal();
        g.Links();
        g.Defend(&terminal);
        g.Turn(&sentinel);
        CHECK(g.Hit(sentinel, &enemy, 10) == 0 && g.Hit(terminal, &enemy, 10) == 0 && g.Enough(90, 1));
        for (Unit& earlier : battles) { // what was the terminal of an earlier battle is nothing now
            CHECK(g.Hit(earlier, &enemy, 10) == 10);
        }
        battles.push_back(std::move(terminal));
    }
    g.Links();
}
void StoryKills(Game& g) {
    Cheat(kEverything);
    Unit sentinel = g.Sentinel(500), enemy = g.Enemy(500), terminal = g.Terminal(500);
    g.Defend(&terminal);
    CHECK(g.Hit(sentinel, &enemy, 500, true) == 500 && sentinel.hp() == 0);
    CHECK(g.Hit(terminal, &enemy, 500, true) == 500 && terminal.hp() == 0);
    CHECK(g.Hit(enemy, &sentinel, 77, true) == 77 && enemy.hp() == 423);
    g.Defend(nullptr);
}

// ------------------------------------------------------------------------- EP ---

void NormalEp(Game& g) {
    Cheat();
    Unit sentinel = g.Sentinel(1000, 100.0f);
    g.Turn(&sentinel);
    CHECK(g.Spend(sentinel, 30.5f) == 69.5f && g.Spend(sentinel, 69.5f) == 0.0f);
    CHECK(g.Enough(30, 30) && g.Enough(29, 30) && !g.Enough(31, 30));
    g.Turn(nullptr);
}
void FreeEp(Game& g) {
    Cheat({{CHEAT_INFINITE_EP, 1}});
    Unit sentinel = g.Sentinel(1000, 42.25f);
    for (const float cost : {1.0f, 42.25f, 90.0f}) {
        CHECK(g.Spend(sentinel, cost) == 42.25f);
    }
}
void NotEnoughEp(Game& g) {
    Unit sentinel = g.Sentinel(1000, 3.0f);
    g.Turn(&sentinel);
    Cheat();
    CHECK(!g.Enough(50, 3));
    Cheat({{CHEAT_INFINITE_EP, 1}});
    CHECK(g.Enough(50, 3) && g.Enough(50, 0)); // the check allows it, and
    CHECK(g.Spend(sentinel, 50.0f) == 3.0f);   // the use does not leave less than nothing
    g.Turn(nullptr);
}
void MostEp(Game& g) {
    Cheat({{CHEAT_INFINITE_EP, 1}});
    Unit sentinel = g.Sentinel(1000, 100.0f);
    CHECK(g.Spend(sentinel, 10.0f) == 100.0f); // stays at the most, and never goes over it
}
void EpRecovers(Game& g) {
    Cheat({{CHEAT_INFINITE_EP, 1}});
    Unit sentinel = g.Sentinel(1000, 20.0f);
    g.Spend(sentinel, 10.0f);
    sentinel.ep() += 35.0f; // the game's own recovery
    CHECK(g.Spend(sentinel, 10.0f) == 55.0f);
    CHECK(cheat_choose(CHEAT_INFINITE_EP, 0));
    CHECK(g.Spend(sentinel, 10.0f) == 45.0f);
}
void UnavailableWeapon(Game& g) {
    Cheat({{CHEAT_INFINITE_EP, 1}});
    g.Turn(nullptr); // no unit to act: whatever is asked about is not up to the cheat
    CHECK(!g.Enough(50, 3) && g.Enough(3, 50));
    for (const Class kind : {Class::kDeployable, Class::kDefending, Class::kTerminal}) {
        if (g.Knows(kind)) {
            const Unit unit = g.Make(kind, 0);
            g.Turn(&unit);
            CHECK(!g.Enough(50, 3));
        }
    }
    g.Turn(nullptr);
}
void ValidWeapon(Game& g) {
    Unit sentinel = g.Sentinel(1000, 60.0f);
    g.Turn(&sentinel);
    Cheat({{CHEAT_INFINITE_EP, 1}});
    CHECK(g.Enough(60, 60) && g.Spend(sentinel, 60.0f) == 60.0f);
    CHECK(g.Wait(sentinel, 180) == 180.0f); // the weapon's wait is another cheat's
    g.Turn(nullptr);
}
void EnemiesGetNoEp(Game& g) {
    Cheat(kEverything);
    Unit enemy = g.Enemy(1000, 80.0f);
    g.Turn(&enemy);
    CHECK(!g.Enough(90, 80) && g.Enough(70, 80));
    CHECK(g.Spend(enemy, 30.0f) == 50.0f);
    CHECK(g.Wait(enemy, 200) == 200.0f);
    g.Turn(nullptr);
}
void EpInBattle(Game& g) {
    Unit sentinel = g.Sentinel(1000, 50.0f);
    g.Turn(&sentinel);
    Cheat();
    for (int round = 0; round < 3; ++round) {
        CHECK(cheat_choose(CHEAT_INFINITE_EP, 1));
        const float before = sentinel.ep();
        CHECK(g.Enough(99, 1) && g.Spend(sentinel, 10.0f) == before);
        CHECK(cheat_choose(CHEAT_INFINITE_EP, 0));
        CHECK(!g.Enough(99, 1) && g.Spend(sentinel, 10.0f) == before - 10.0f);
    }
    g.Turn(nullptr);
}
void EpOfAnotherUnit(Game& g) {
    Cheat({{CHEAT_INFINITE_EP, 1}});
    Unit first = g.Sentinel(1000, 5.0f), second = g.Sentinel(1000, 70.0f), enemy = g.Enemy(1000, 5.0f);
    g.Turn(&first);
    CHECK(g.Enough(50, 5) && g.Spend(first, 50.0f) == 5.0f);
    g.Turn(&enemy);
    CHECK(!g.Enough(50, 5) && g.Spend(enemy, 5.0f) == 0.0f);
    g.Turn(&second);
    CHECK(g.Enough(99, 70) && g.Spend(second, 50.0f) == 70.0f);
    CHECK(first.ep() == 5.0f);
    g.Turn(nullptr);
}

// ----------------------------------------------------------------- Meta-Chips ---

constexpr int64_t kMost = Game::kMostChips, kShownMost = 999999999;

// The player confirms, and the game looks at its Meta-Chips.
int64_t ConfirmAndLook(Game& g) {
    CHECK(max_chips_request());
    return g.ShownChips();
}
void MostChips(Game& g) {
    Cheat();
    CHECK(CHEAT_CHIPS_LIMIT == kMost);
    for (const int64_t have : {int64_t(0), int64_t(9), int64_t(12345670), kMost - 1}) {
        g.chips() = have;
        CHECK(g.ShownChips() == have / 10); // counted in tenths
        CHECK(ConfirmAndLook(g) == kShownMost && g.chips() == kMost && max_chips_state() == MAX_CHIPS_DONE);
        max_chips_dismiss();
    }
    CHECK(g.StoryChips(kMost - 5, 1000) == kMost); // the game's own most is the same number
}
void OnceOnly(Game& g) {
    Cheat();
    g.chips() = 500;
    ConfirmAndLook(g);
    g.chips() = 500;
    for (int i = 0; i < 100; ++i) {
        CHECK(g.ShownChips() == 50);
    }
    CHECK(g.chips() == 500 && max_chips_state() == MAX_CHIPS_DONE);
    CHECK(!max_chips_request()); // the outcome has to be seen first
    max_chips_dismiss();
    CHECK(ConfirmAndLook(g) == kShownMost);
}
void Confirmed(Game& g) {
    Cheat();
    g.chips() = 500;
    CHECK(max_chips_state() == MAX_CHIPS_IDLE && g.ShownChips() == 50); // nothing without a confirmed request
    CHECK(max_chips_request() && max_chips_state() == MAX_CHIPS_WAITING && g.chips() == 500);
    CHECK(!max_chips_request());
    CHECK(g.ShownChips() == kShownMost);
}
void Cancelled(Game& g) {
    Cheat();
    g.chips() = 500;
    CHECK(max_chips_request());
    max_chips_dismiss();
    CHECK(max_chips_state() == MAX_CHIPS_IDLE && g.ShownChips() == 50 && g.chips() == 500);
}
void NoSave(Game& g) {
    Cheat();
    CHECK(max_chips_request());
    CHECK(max_chips_state() == MAX_CHIPS_WAITING); // no save is loaded: the game does not look at any Meta-Chips
    max_chips_dismiss();
    g.chips() = 70;
    CHECK(g.ShownChips() == 7 && g.chips() == 70);
}
void AlreadyMost(Game& g) {
    Cheat();
    g.chips() = kMost;
    CHECK(ConfirmAndLook(g) == kShownMost && g.chips() == kMost && max_chips_state() == MAX_CHIPS_ALREADY);
}
void ImpossibleChips(Game& g, std::initializer_list<int64_t> amounts) {
    Cheat();
    for (const int64_t have : amounts) {
        g.chips() = have;
        ConfirmAndLook(g);
        CHECK(g.chips() == have && max_chips_state() == MAX_CHIPS_REFUSED);
        max_chips_dismiss();
    }
}
void TooMany(Game& g) {
    ImpossibleChips(g, {kMost + 1, INT64_MAX, int64_t(1) << 62});
    for (const CheatSite site : {CHEAT_SITE_CHIPS_PICKUP, CHEAT_SITE_CHIPS_BONUS}) {
        Cheat({{CHEAT_META_CHIPS_MULTIPLIER, 100}});
        CHECK(g.BattleChips(site, kMost, kMost) == kMost);
        CHECK(g.BattleChips(site, 0, kMost / 3) == kMost);
        CHECK(g.StoryChips(kMost, kMost / 3) == kMost);
    }
}
void TooFew(Game& g) { ImpossibleChips(g, {-1, INT64_MIN, -kMost}); }
void Spending(Game& g) {
    Cheat({{CHEAT_META_CHIPS_MULTIPLIER, 100}});
    g.chips() = 500;
    ConfirmAndLook(g);
    g.chips() -= 123450; // the game takes a price off by itself
    CHECK(g.ShownChips() == kShownMost - 12345 && g.chips() == kMost - 123450);
}
void NormalGain(Game& g) {
    Cheat();
    CHECK(g.BattleChips(CHEAT_SITE_CHIPS_PICKUP, 1000, 250) == 1250 && g.BattleChips(CHEAT_SITE_CHIPS_BONUS, 1000, 250) == 1250);
    CHECK(g.StoryChips(1000, 250) == 1250);
}
void MultipliedGain(Game& g) {
    for (const int factor : {2, 5, 10, 25, 100}) {
        Cheat({{CHEAT_META_CHIPS_MULTIPLIER, factor}});
        CHECK(g.BattleChips(CHEAT_SITE_CHIPS_PICKUP, 1000, 250) == 1000 + 250 * factor);
        CHECK(g.BattleChips(CHEAT_SITE_CHIPS_BONUS, 1000, 250) == 1000 + 250 * factor);
        CHECK(g.StoryChips(1000, 250) == 1000 + 250 * factor);
    }
}
void CostsAsTheyAre(Game& g) {
    Cheat({{CHEAT_META_CHIPS_MULTIPLIER, 100}});
    for (const int64_t change : {int64_t(0), int64_t(-10), int64_t(-5000)}) {
        CHECK(g.BattleChips(CHEAT_SITE_CHIPS_PICKUP, 90000, change) == 90000 + change);
        CHECK(g.StoryChips(90000, change) == 90000 + change);
    }
}
void RewardOnce(Game& g) {
    Cheat({{CHEAT_META_CHIPS_MULTIPLIER, 5}});
    g.chips() = g.BattleChips(CHEAT_SITE_CHIPS_BONUS, 1000, 200);
    CHECK(g.chips() == 2000);
    for (int i = 0; i < 5; ++i) {
        CHECK(g.ShownChips() == 200);
    }
    CHECK(g.chips() == 2000);
}
void OtherSave(Game& g) {
    Cheat();
    g.chips() = 100;
    ConfirmAndLook(g);
    max_chips_dismiss();
    g.chips() = 3210; // another save is loaded
    CHECK(g.ShownChips() == 321 && g.chips() == 3210);
}
void NothingAtStart(Game& g) {
    const Ini ini("cheat_max_meta_chips = 1\nmax_meta_chips = 1\nCheat Max Meta-Chips = 1\n");
    Start(ini);
    g.chips() = 40;
    CHECK(InEffect() == kAllOff && max_chips_state() == MAX_CHIPS_IDLE && g.ShownChips() == 4);
    CHECK(max_chips_request());
    Start(ini); // a request does not outlive the run either
    CHECK(max_chips_state() == MAX_CHIPS_IDLE && g.ShownChips() == 4);
    CHECK(!cheat_choose(CHEAT_MAX_META_CHIPS, 1) && cheat_value(CHEAT_MAX_META_CHIPS) == 0);
}

// ----------------------------------------------------------------- the others ---

void TerminalAlone(Game& g) {
    Cheat({{CHEAT_INFINITE_TERMINAL_HEALTH, 1}});
    const Unit enemy = g.Enemy(), sentinel = g.Sentinel();
    Unit terminal = g.Terminal(400), other = g.Terminal(400);
    g.Defend(&terminal);
    CHECK(g.Hit(terminal, &enemy, 400) == 0 && terminal.hp() == 400);
    CHECK(g.Hit(other, &enemy, 100) == 100);
    CHECK(g.Damage(sentinel.address(), enemy.address(), 100) == 100);
    CHECK(g.Damage(enemy.address(), sentinel.address(), 100) == 100);
    g.Defend(nullptr);
    CHECK(g.Hit(terminal, &enemy, 100) == 100);
}
void TerminalOff(Game& g) {
    CheatValues all_but = kEverything;
    all_but.erase(CHEAT_INFINITE_TERMINAL_HEALTH);
    const Unit enemy = g.Enemy();
    Unit terminal = g.Terminal(400);
    g.Defend(&terminal);
    for (const CheatValues& on : {CheatValues{}, all_but}) {
        Cheat(on);
        terminal.hp() = 400;
        CHECK(g.Hit(terminal, &enemy, 100) == 100 && terminal.hp() == 300);
    }
    g.Defend(nullptr);
}
void Overload(Game& g) {
    Cheat();
    CHECK(g.BrainLoad(400, 90) == 490 && g.BrainLoad(9990, 90) == 10000);
    Cheat({{CHEAT_NO_BRAIN_OVERLOAD, 1}});
    CHECK(g.BrainLoad(0, 90) == 0 && g.BrainLoad(400, 90) == 400 && g.BrainLoad(999, 1) == 999);
}
void StillResting(Game& g) {
    Cheat({{CHEAT_NO_BRAIN_OVERLOAD, 1}});
    CHECK(g.BrainLoad(1000, 90) == 1000 && g.BrainLoad(10000, 90) == 10000); // who has to rest still has to
    CHECK(g.BrainLoad(700, 0) == 700);
}
void WeaponWait(Game& g) {
    const Unit sentinel = g.Sentinel();
    Cheat();
    CHECK(g.Wait(sentinel, 240) == 240.0f);
    Cheat({{CHEAT_INSTANT_WEAPON_COOLDOWN, 1}});
    CHECK(g.Wait(sentinel, 240) == 0.0f && g.Wait(sentinel, 0) == 0.0f);
}
void OtherWaits(Game& g) {
    Cheat({{CHEAT_INSTANT_WEAPON_COOLDOWN, 1}});
    for (const Class kind : {Class::kEnemy, Class::kDeployable, Class::kDefending, Class::kTerminal}) {
        CHECK(!g.Knows(kind) || g.Wait(g.Make(kind, kind == Class::kEnemy), 240) == 240.0f);
    }
    // The one place the cheat changes is a weapon's; moving, defending and the battle's clock have no hook.
    CHECK(cheat_sites_needed(CHEAT_INSTANT_WEAPON_COOLDOWN) == 1u << CHEAT_SITE_WEAPON_WAIT);
}
void MetaSkills(Game& g) {
    Cheat();
    CHECK(g.Takes(CHEAT_SITE_META_USE) && g.Uses(2, 3) == 2 && g.Uses(0, 3) == 0);
    Cheat({{CHEAT_INFINITE_META_SKILLS, 1}});
    CHECK(!g.Takes(CHEAT_SITE_META_USE) && g.Uses(2, 3) == 2 && g.Uses(0, 3) == 1);
    CHECK(g.Uses(0, 0) == 0); // a battle without Meta-Skills stays without
}
void MetaGauge(Game& g) {
    Cheat();
    CHECK(g.Takes(CHEAT_SITE_META_GAUGE) && !g.GaugeFull(3, 9) && g.GaugeFull(9, 9));
    Cheat({{CHEAT_INFINITE_META_SKILLS, 1}});
    CHECK(!g.Takes(CHEAT_SITE_META_GAUGE) && g.GaugeFull(3, 9) && g.GaugeFull(9, 9));
}
void MoreDamage(Game& g) {
    const Unit sentinel = g.Sentinel(), ally = g.Make(Class::kDeployable, 0), shot = g.Make(Class::kShot, 0);
    for (const int factor : {2, 4, 10, 25, 50, 100}) {
        Cheat({{CHEAT_DAMAGE_MULTIPLIER, factor}});
        Unit enemy = g.Enemy(1000000);
        for (const Unit* attacker : {&sentinel, &ally, &shot}) {
            CHECK(g.Hit(enemy, attacker, 123) == 123 * factor);
        }
        CHECK(g.Hit(enemy, &enemy, 123) == 123 && g.Hit(enemy, nullptr, 123) == 123); // by its own side, by nobody
    }
}
void ReceivedDamage(Game& g) {
    const Unit enemy = g.Enemy(), sentinel = g.Sentinel();
    Unit terminal = g.Terminal();
    g.Defend(&terminal);
    for (const CheatValues& on : {CheatValues{{CHEAT_DAMAGE_MULTIPLIER, 100}}, CheatValues{{CHEAT_ONE_HIT_KILL, 1}}}) {
        Cheat(on);
        CHECK(g.Damage(sentinel.address(), enemy.address(), 60) == 60);
        CHECK(g.Damage(sentinel.address(), sentinel.address(), 60) == 60);
        CHECK(g.Damage(terminal.address(), enemy.address(), 60) == 60);
        CHECK(g.Damage(terminal.address(), sentinel.address(), 60) == 60);
    }
    g.Defend(nullptr);
}
void MoreExperience(Game& g) {
    Cheat();
    CHECK(g.Experience(1200, 900000) == 1200);
    for (const int factor : {2, 5, 10, 25, 100}) {
        Cheat({{CHEAT_EXPERIENCE_MULTIPLIER, factor}});
        CHECK(g.Experience(1200, 900000) == 1200 * factor);
        CHECK(g.Experience(0, 900000) == 0);
    }
}
void MostExperience(Game& g) {
    Cheat({{CHEAT_EXPERIENCE_MULTIPLIER, 100}});
    CHECK(g.Experience(1200, 5000) == 5000 && g.Experience(1200, 0) == 0); // what is missing to the last level, and no more
    CHECK(g.Experience(INT32_MAX, 999999) == 999999 && g.Experience(INT32_MAX / 2, 999999) == 999999);
}
void OneHit(Game& g) {
    Cheat({{CHEAT_ONE_HIT_KILL, 1}});
    const Unit sentinel = g.Sentinel();
    for (const int hp : {1, 700, 5000000, 80000000}) {
        Unit enemy = g.Enemy(hp);
        CHECK(g.Hit(enemy, &sentinel, 700) >= 700 && enemy.hp() == 0);
    }
    Unit enemy = g.Enemy(5000);
    CHECK(g.Hit(enemy, &sentinel, 0) == 0 && enemy.hp() == 5000); // a miss is no hit
}
void KillBeforeMultiplier(Game& g) {
    const Unit sentinel = g.Sentinel();
    Unit enemy = g.Enemy(5000);
    Cheat({{CHEAT_ONE_HIT_KILL, 1}, {CHEAT_DAMAGE_MULTIPLIER, 10}});
    CHECK(g.Hit(enemy, &sentinel, 100) == 5000 && enemy.hp() == 0);
    enemy.hp() = 5000;
    CHECK(cheat_choose(CHEAT_ONE_HIT_KILL, 0));
    CHECK(g.Hit(enemy, &sentinel, 100) == 1000);
}

// ---------------------------------------------------------- what is broken, if anything ---

// The rules a player would notice being broken, each checked by itself and known by its name.
std::set<std::string> Faults(Game& g) {
    std::set<std::string> faults;
    const auto rule = [&](const char* name, bool kept) {
        if (!kept) {
            faults.insert(name);
        }
    };
    Unit sentinel = g.Sentinel(1000, 50.0f), enemy = g.Enemy(1000, 50.0f), other = g.Enemy(1000, 50.0f), terminal = g.Terminal();
    const uint64_t us = sentinel.address(), them = enemy.address(), defended = terminal.address();
    g.Defend(&terminal);

    Cheat({{CHEAT_INFINITE_HEALTH, 1}, {CHEAT_INFINITE_EP, 1}});
    rule("health", g.Damage(us, them, 100) == 0);
    rule("enemy health", g.Damage(them, us, 100) == 100);
    rule("terminal without its cheat", g.Damage(defended, them, 100) == 100);
    g.Turn(&sentinel);
    rule("EP", g.Spend(sentinel, 10.0f) == 50.0f);
    rule("EP check", g.Enough(90, 10));
    g.Turn(&enemy);
    rule("enemy EP", g.Spend(enemy, 10.0f) == 40.0f);
    rule("enemy EP check", !g.Enough(90, 10));
    g.Turn(nullptr);
    rule("locked weapon", !g.Enough(90, 10));

    Cheat({{CHEAT_INFINITE_TERMINAL_HEALTH, 1}});
    rule("terminal health", g.Damage(defended, them, 100) == 0);
    rule("health without its cheat", g.Damage(us, them, 100) == 100);

    Cheat({{CHEAT_DAMAGE_MULTIPLIER, 10}, {CHEAT_META_CHIPS_MULTIPLIER, 10}, {CHEAT_INFINITE_META_SKILLS, 1}});
    rule("damage", g.Damage(them, us, 100) == 1000);
    rule("received damage", g.Damage(us, them, 100) == 100);
    rule("heal", g.Damage(us, us, -100) == -100);
    rule("enemy heal", g.Damage(them, us, -100) == -100);
    rule("story", g.Damage(them, us, 100, true) == 100);
    rule("gain of events", g.StoryChips(1000, 100) == 2000);
    rule("gain of enemies", g.BattleChips(CHEAT_SITE_CHIPS_PICKUP, 1000, 100) == 2000);
    rule("cost of events", g.StoryChips(90000, -100) == 89900);
    rule("cost of enemies", g.BattleChips(CHEAT_SITE_CHIPS_PICKUP, 90000, -100) == 89900);
    rule("most Meta-Chips", g.StoryChips(5, kMost - 1) == kMost);
    rule("overflow", g.StoryChips(5, INT64_MAX / 8) == kMost);
    rule("locked Meta-Skills", g.Uses(0, 0) == 0);

    Cheat();
    rule("off: received damage", g.Damage(us, them, 100) == 100);
    rule("off: damage", g.Damage(them, us, 100) == 100);
    rule("off: EP", g.Spend(other, 10.0f) == 40.0f);
    rule("off: gain", g.StoryChips(1000, 100) == 1100);
    rule("off: Meta-Skills", g.Uses(0, 3) == 0);
    g.chips() = 500;
    rule("unasked Meta-Chips", g.ShownChips() == 50);
    max_chips_request();
    g.ShownChips();
    g.chips() = 500;
    rule("one time", g.ShownChips() == 50);
    max_chips_dismiss();
    g.Defend(nullptr);
    return faults;
}
using Set = std::set<std::string>;
std::string Listed(const Set& names) {
    std::string text;
    for (const std::string& name : names) {
        text += (text.empty() ? "" : ", ") + name;
    }
    return names.empty() ? "nothing" : text;
}
void Sound(Game& g) {
    const Set faults = Faults(g);
    const About about("the rules", [&] { return "broken: " + Listed(faults) + "\n" + g.State(); });
    CHECK(faults.empty());
}

void Together(Game& g) {
    Cheat(kEverything);
    Unit sentinel = g.Sentinel(900, 12.0f), enemy = g.Enemy(5000), terminal = g.Terminal();
    g.Turn(&sentinel);
    g.Defend(&terminal);
    CHECK(g.Hit(sentinel, &enemy, 100) == 0);
    CHECK(g.Hit(terminal, &enemy, 100) == 0);
    CHECK(g.Hit(enemy, &sentinel, 3) == 5000);
    CHECK(g.Enough(90, 12));
    CHECK(g.Spend(sentinel, 90.0f) == 12.0f);
    CHECK(g.Wait(sentinel, 300) == 0.0f);
    CHECK(g.BrainLoad(100, 90) == 100);
    CHECK(g.Experience(100, 90000) == 1000);
    CHECK(g.BattleChips(CHEAT_SITE_CHIPS_PICKUP, 0, 100) == 1000 && g.StoryChips(0, 100) == 1000);
    CHECK(!g.Takes(CHEAT_SITE_META_USE) && !g.Takes(CHEAT_SITE_META_GAUGE) && g.GaugeFull(0, 9) && g.Uses(0, 3) == 1);
    g.chips() = 0;
    CHECK(ConfirmAndLook(g) == kShownMost);
    g.Links();
}

// What each cheat changes, as a sign for each of the game's answers.
std::string Signs(Game& g) {
    Unit sentinel = g.Sentinel(1000, 50.0f), terminal = g.Terminal();
    const Unit enemy = g.Enemy(100000);
    g.Turn(&sentinel);
    g.Defend(&terminal);
    std::string signs;
    signs += g.Damage(sentinel.address(), enemy.address(), 10) == 10 ? '.' : 'H';
    signs += g.Spend(sentinel, 10.0f) == 40.0f && !g.Enough(90, 10) ? '.' : 'E';
    signs += g.Damage(terminal.address(), enemy.address(), 10) == 10 ? '.' : 'T';
    signs += g.Wait(sentinel, 100) == 100.0f ? '.' : 'W';
    const int dealt = g.Damage(enemy.address(), sentinel.address(), 10);
    signs += dealt == 10 ? '.' : dealt == 100 ? 'M' : 'K';
    signs += g.BrainLoad(10, 10) == 20 ? '.' : 'B';
    signs += g.Experience(10, 10000) == 10 ? '.' : 'X';
    signs += g.Takes(CHEAT_SITE_META_USE) && g.Takes(CHEAT_SITE_META_GAUGE) && !g.GaugeFull(1, 2) && !g.Uses(0, 2) ? '.' : 'S';
    signs += g.StoryChips(0, 10) == 10 && g.BattleChips(CHEAT_SITE_CHIPS_BONUS, 0, 10) == 10 ? '.' : 'C';
    g.Links();
    return signs;
}
void OneByOne(Game& g) {
    const std::pair<CheatId, const char*> alone[] = {
        {CHEAT_INFINITE_HEALTH, "H........"},      {CHEAT_INFINITE_EP, ".E......."},       {CHEAT_INFINITE_TERMINAL_HEALTH, "..T......"},
        {CHEAT_INSTANT_WEAPON_COOLDOWN, "...W....."}, {CHEAT_DAMAGE_MULTIPLIER, "....M...."}, {CHEAT_ONE_HIT_KILL, "....K...."},
        {CHEAT_NO_BRAIN_OVERLOAD, ".....B..."},    {CHEAT_EXPERIENCE_MULTIPLIER, "......X.."}, {CHEAT_INFINITE_META_SKILLS, ".......S."},
        {CHEAT_META_CHIPS_MULTIPLIER, "........C"}};
    for (const auto& [id, signs] : alone) {
        const About about(cheat_info(id)->name);
        Cheat({{id, kEverything.at(id)}});
        CHECK(Signs(g) == signs);
        Cheat(kEverything); // and turned off among all the others
        CHECK(cheat_choose(id, 0));
        std::string expected = "HETWKBXSC";
        if (id == CHEAT_ONE_HIT_KILL) {
            expected[4] = 'M';
        } else if (id != CHEAT_DAMAGE_MULTIPLIER) {
            expected[std::string_view(signs).find_first_not_of('.')] = '.';
        }
        CHECK(Signs(g) == expected);
    }
}
void AllOffAgain(Game& g) {
    g.Uninstall();
    const std::string game = Signs(g);
    CHECK(game == ".........");
    g.Install();
    Cheat(kEverything);
    CHECK(Signs(g) == "HETWKBXSC");
    for (const auto& [id, value] : kEverything) {
        cheat_choose(id, 0);
    }
    CHECK(Signs(g) == game);
}

// ----------------------------------------------------------- units and memory ---

void Allies(Game& g) {
    Cheat({{CHEAT_INFINITE_HEALTH, 1}, {CHEAT_DAMAGE_MULTIPLIER, 2}});
    const Unit enemy = g.Enemy(), ally = g.Sentinel();
    CHECK(g.Damage(ally.address(), enemy.address(), 9) == 0 && g.Damage(enemy.address(), ally.address(), 9) == 18);
}
void Enemies(Game& g) {
    Cheat({{CHEAT_INFINITE_HEALTH, 1}, {CHEAT_DAMAGE_MULTIPLIER, 2}});
    const Unit enemy = g.Enemy(), other = g.Enemy();
    CHECK(g.Damage(other.address(), enemy.address(), 9) == 9);
    const Unit turned = g.Make(Class::kEnemy, 0); // an enemy that fights for the player: neither
    CHECK(g.Damage(turned.address(), enemy.address(), 9) == 9);
}
void Neutral(Game& g) {
    Cheat(kEverything);
    const Unit sentinel = g.Sentinel();
    for (const int side : {-1, 2, 3, INT32_MAX}) {
        const Unit neutral = g.Make(Class::kEnemy, side);
        CHECK(g.Damage(neutral.address(), sentinel.address(), 9) == 9);
        CHECK(g.Damage(sentinel.address(), neutral.address(), 9) == 0);
    }
}
void Null(Game& g) {
    Cheat(kEverything);
    const Unit sentinel = g.Sentinel(), enemy = g.Enemy();
    CHECK(g.Damage(0, sentinel.address(), 9) == 9 && g.Damage(0, 0, 9) == 9 && g.Damage(enemy.address(), 0, 9) == 9);
    g.Turn(nullptr);
    g.Defend(nullptr);
    CHECK(!g.Enough(9, 1) && g.Damage(0, enemy.address(), 9) == 9);
}
void Broken(Game& g) {
    Cheat(kEverything);
    Unit sentinel = g.Sentinel(), enemy = g.Enemy();
    const uint64_t image = reinterpret_cast<uint64_t>(g.image());
    std::vector<uint64_t> elsewhere(0x100, image); // looks like a table, but is not in the game's image
    for (const uint64_t table : {uint64_t(0), uint64_t(8), uint64_t(-8), image + 4, image + g.size() - 8, image + g.size(), image - 8,
                                 reinterpret_cast<uint64_t>(elsewhere.data())}) {
        const About about("table " + std::to_string(int64_t(table - image)));
        Unit broken = g.Sentinel();
        broken.table() = table;
        CHECK(g.Damage(broken.address(), enemy.address(), 9) == 9);
        broken.side() = 1;
        CHECK(g.Damage(broken.address(), sentinel.address(), 9) == 9);
        g.Turn(&broken);
        CHECK(!g.Enough(9, 1));
    }
    CHECK(g.Damage(sentinel.address() + 4, enemy.address(), 9) == 9); // not where a unit can be
    g.Turn(nullptr);
}
void NoBattle(Game& g) {
    Cheat(kEverything);
    const Unit enemy = g.Enemy(), terminal = g.Terminal();
    g.NoBattle();
    CHECK(!g.Enough(90, 1) && g.Enough(1, 90));
    CHECK(g.Damage(terminal.address(), enemy.address(), 9) == 9);
    g.Links();
    CHECK(!g.Enough(90, 1) && g.Damage(terminal.address(), enemy.address(), 9) == 9); // a battle without them
}
void BattleChanges(Game& g) { BattleAgain(g); }
void Title(Game& g) {
    Unit sentinel = g.Sentinel(), terminal = g.Terminal();
    const Unit enemy = g.Enemy();
    Cheat(kEverything);
    g.Turn(&sentinel);
    g.Defend(&terminal);
    CHECK(g.Enough(90, 1) && g.Damage(terminal.address(), enemy.address(), 9) == 0);
    g.NoBattle(); // the battle is gone with the title screen, the settings of the run stay
    CHECK(!g.Enough(90, 1) && g.Damage(terminal.address(), enemy.address(), 9) == 9);
    CHECK(cheat_value(CHEAT_INFINITE_HEALTH) == 1);
    g.Links();
}
void LoadedSave(Game& g) {
    Cheat({{CHEAT_META_CHIPS_MULTIPLIER, 2}, {CHEAT_NO_BRAIN_OVERLOAD, 1}});
    for (const int64_t have : {int64_t(0), int64_t(777), kMost}) {
        g.chips() = have;
        CHECK(g.ShownChips() == have / 10 && g.chips() == have); // loading a save gives nothing and takes nothing
    }
    CHECK(g.BrainLoad(640, 0) == 640);
}
void OldStateDropped(Game& g) {
    Cheat({{CHEAT_INFINITE_TERMINAL_HEALTH, 1}, {CHEAT_INFINITE_EP, 1}});
    const Unit enemy = g.Enemy();
    Unit terminal = g.Terminal(), next = g.Terminal();
    g.Defend(&terminal);
    CHECK(g.Damage(terminal.address(), enemy.address(), 9) == 0);
    g.Defend(&next);
    CHECK(g.Damage(terminal.address(), enemy.address(), 9) == 9);
    CHECK(g.Damage(next.address(), enemy.address(), 9) == 0);
    Unit unit = g.Sentinel();
    g.Turn(&unit);
    CHECK(g.Enough(90, 1));
    unit.table() = 0; // the place was given back and holds something else now
    CHECK(!g.Enough(90, 1));
    g.Links();
}
void Extremes(Game& g) {
    const Unit sentinel = g.Sentinel(), enemy = g.Enemy(INT32_MAX);
    Cheat({{CHEAT_DAMAGE_MULTIPLIER, 100}});
    CHECK(g.Damage(enemy.address(), sentinel.address(), 99999) == 9999900);
    CHECK(g.Damage(enemy.address(), sentinel.address(), 100000) == CHEAT_DAMAGE_LIMIT);
    CHECK(g.Damage(enemy.address(), sentinel.address(), 9999998) == CHEAT_DAMAGE_LIMIT);
    for (const int already : {CHEAT_DAMAGE_LIMIT, 20000000, INT32_MAX}) { // never less than without the cheat
        CHECK(g.Damage(enemy.address(), sentinel.address(), already) == already);
    }
    Cheat({{CHEAT_ONE_HIT_KILL, 1}});
    CHECK(g.Damage(enemy.address(), sentinel.address(), 1) == INT32_MAX);
}
void Negative(Game& g) {
    Healing(g);
    Cheat(kEverything);
    CHECK(g.Experience(-50, 9000) == -50);
    CHECK(g.StoryChips(90000, INT32_MIN / 1000) == 90000 + INT32_MIN / 1000);
}
void NumericTypes(Game& g) {
    Cheat({{CHEAT_DAMAGE_MULTIPLIER, 2}, {CHEAT_META_CHIPS_MULTIPLIER, 2}, {CHEAT_EXPERIENCE_MULTIPLIER, 2}, {CHEAT_INFINITE_EP, 1}});
    const Unit sentinel = g.Sentinel();
    Unit enemy = g.Enemy(100000), half = g.Sentinel(1000, 0.375f);
    CHECK(g.Hit(enemy, &sentinel, 40000) == 80000 && enemy.hp() == 20000);        // HP: 32 bits, whole
    CHECK(g.StoryChips(4000000000, 1000000000) == 6000000000);                    // Meta-Chips: 64 bits
    CHECK(g.Spend(half, 0.25f) == 0.375f);                                        // EP: with fractions
    CHECK(g.Experience(400000, 999999) == 800000);
}
void TwoThreads(Game& g) {
    Cheat({{CHEAT_DAMAGE_MULTIPLIER, 10}});
    const Unit sentinel = g.Sentinel(), enemy = g.Enemy();
    constexpr unsigned kTurns = 500; // the menu waits for the game in these, and never after them
    std::atomic<unsigned> asked{0}, changed{0};
    std::atomic<bool> done{false};
    std::thread menu([&] {
        for (unsigned i = 1; !done; ++i) {
            while (asked < std::min(i, kTurns + 1) && !done) {
                std::this_thread::yield();
            }
            cheat_set_unavailable(CHEAT_DAMAGE_MULTIPLIER, i % 2 ? nullptr : "test");
            changed = i;
        }
    });
    struct Joined {
        std::atomic<bool>& done;
        std::thread& thread;
        ~Joined() {
            done = true;
            if (thread.joinable()) {
                thread.join();
            }
        }
    } joined{done, menu};

    int wrong = 0;
    const auto hit = [&] { return g.Damage(enemy.address(), sentinel.address(), 7); };
    for (unsigned turn = 1; turn <= kTurns; ++turn) { // every change is there for the game's next hit
        asked = turn;
        while (changed < turn) {
            std::this_thread::yield();
        }
        wrong += hit() != (turn % 2 ? 70 : 7);
    }
    CHECK(wrong == 0);
    asked = kTurns + 1;
    for (int round = 0; round < 100; ++round) { // the menu has changed it again before each
        for (const unsigned before = changed; changed == before;) {
            std::this_thread::yield();
        }
        for (int i = 0; i < 40; ++i) {
            const int damage = hit();
            wrong += damage != 7 && damage != 70;
        }
    }
    CHECK(wrong == 0);
    done = true;
    menu.join();
    cheat_set_unavailable(CHEAT_DAMAGE_MULTIPLIER, nullptr);
    CHECK(hit() == 70);

    for (int round = 0; round < 50; ++round) { // however many ask, one gets it
        CHECK(max_chips_request());
        std::atomic<int> taken{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&] { taken += max_chips_claim(); });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
        CHECK(taken == 1 && max_chips_state() == MAX_CHIPS_RUNNING);
        max_chips_dismiss(); // not while it is being done
        CHECK(max_chips_state() == MAX_CHIPS_RUNNING);
        max_chips_finish(MAX_CHIPS_DONE);
        max_chips_dismiss();
    }
}

using Behaviour = void (*)(Game&);
constexpr std::pair<const char*, Behaviour> kBehaviour[] = {
    {"normal damage", NormalDamage}, {"no damage", NoDamage}, {"fatal damage", FatalDamage}, {"partial damage", PartialDamage},
    {"most health", MostHealth}, {"healing", Healing}, {"repair", Repair}, {"enemies", EnemiesGetNoHealth}, {"terminal", TerminalOnItsOwn},
    {"unknown units", UnknownUnits}, {"destroyed", Destroyed}, {"off in battle", OffInBattle}, {"other Sentinel", OtherSentinel},
    {"battle again", BattleAgain}, {"both health cheats", HealthMatrix}, {"terminal after Infinite Health", TerminalAfterHealth},
    {"terminal changes", TerminalChanges}, {"source and target", SourceAndTarget}, {"every hit", EveryHitAsPromised},
    {"story kills", StoryKills}, {"normal EP", NormalEp}, {"free EP", FreeEp}, {"not enough EP", NotEnoughEp},
    {"most EP", MostEp}, {"EP recovers", EpRecovers}, {"unavailable weapon", UnavailableWeapon}, {"valid weapon", ValidWeapon},
    {"enemies' EP", EnemiesGetNoEp}, {"EP in battle", EpInBattle}, {"EP of another unit", EpOfAnotherUnit}, {"most Meta-Chips", MostChips},
    {"once only", OnceOnly}, {"confirmed", Confirmed}, {"cancelled", Cancelled}, {"no save", NoSave}, {"already the most", AlreadyMost},
    {"too many", TooMany}, {"too few", TooFew}, {"spending", Spending}, {"normal gain", NormalGain}, {"multiplied gain", MultipliedGain},
    {"costs", CostsAsTheyAre}, {"reward once", RewardOnce}, {"other save", OtherSave}, {"nothing at start", NothingAtStart},
    {"terminal alone", TerminalAlone}, {"terminal off", TerminalOff}, {"overload", Overload}, {"still resting", StillResting},
    {"weapon wait", WeaponWait}, {"other waits", OtherWaits}, {"Meta-Skills", MetaSkills}, {"Meta-Skill gauge", MetaGauge},
    {"more damage", MoreDamage}, {"received damage", ReceivedDamage}, {"more experience", MoreExperience}, {"most experience", MostExperience},
    {"one hit", OneHit}, {"kill before multiplier", KillBeforeMultiplier}, {"together", Together}, {"one by one", OneByOne},
    {"all off again", AllOffAgain}, {"allies", Allies}, {"enemies' damage", Enemies}, {"neutral", Neutral}, {"null", Null}, {"broken", Broken},
    {"no battle", NoBattle}, {"title", Title}, {"loaded save", LoadedSave}, {"old state", OldStateDropped}, {"extremes", Extremes},
    {"negative", Negative}, {"numeric types", NumericTypes}, {"sound", Sound}};

template <Behaviour check> void OnMain() {
    Game& g = Main();
    const About about(g.Name(), [&g] { return g.State(); });
    check(g);
}

// ------------------------------------------------------------- registers and flags ---

void Same(const Trace& expected, const Trace& received) {
    std::vector<std::string> different;
    for (const auto& [element, where] : Differences(expected, received)) {
        different.push_back(where);
    }
    const About about("registers, flags and the save", [&different] { return FirstOf(different); });
    CHECK(different.empty());
}
void SameOneByOne(const Trace& expected, const Trace& received) {
    const std::map<std::string, std::string> different = Differences(expected, received);
    CHECK(!different.contains("pieces"));
    for (const std::string& element : Elements()) {
        const auto where = different.find(element);
        const About about(element, [&] { return where->second; });
        CHECK(where == different.end());
    }
}

// Off, a hook changes nothing the game could notice: every register, flag and value is what the code leaves without it.
void LikeTheOriginal(Game& g) {
    g.Uninstall();
    const Trace sites = g.Everything(true), whole = g.Everything(false);
    g.Install();
    Cheat();
    Same(sites, g.Everything(true));
    Same(whole, g.Everything(false));
    g.Uninstall();
    g.Install(); // and as long as the port has not started the cheats
    Same(whole, g.Everything(false));
}
void EachRegister(Game& g) {
    g.Uninstall();
    const Trace sites = g.Everything(true), whole = g.Everything(false);
    g.Install();
    Cheat();
    {
        const About about("right after the replaced instructions");
        SameOneByOne(sites, g.Everything(true));
    }
    const About about("where the game's code goes on");
    SameOneByOne(whole, g.Everything(false));
}
// On, a hook changes the one value: the rest is what the code leaves when it is given that value.
void OnlyTheValue(Game& g) {
    const Unit sentinel = g.Sentinel(), enemy = g.Enemy(5000);
    const auto trace = [&](int damage, int gain, int chips) {
        g.EmptySave(); // what an earlier piece left there is not this one's doing
        return g.Traced([&] {
            g.Damage(enemy.address(), sentinel.address(), damage);
            g.Experience(gain, 100000);
            g.StoryChips(1000, chips);
            g.BattleChips(CHEAT_SITE_CHIPS_PICKUP, 1000, chips);
        });
    };
    g.Uninstall();
    const Trace multiplied = trace(500, 700, 900);
    g.Install();
    Cheat({{CHEAT_DAMAGE_MULTIPLIER, 10}, {CHEAT_EXPERIENCE_MULTIPLIER, 10}, {CHEAT_META_CHIPS_MULTIPLIER, 10}});
    SameOneByOne(multiplied, trace(50, 70, 90));
}

// --------------------------------------------------------------- the real images ---

std::optional<std::string> RealBoot(const fs::path& images, const std::string& key) {
    const std::string boot = ReadWhole(images / key / "boot.bin");
    return OpenGuest(boot) ? std::optional(boot) : std::nullopt;
}
std::string CodeKeyOf(const char* key) { return CodeBuildKey(Find(SupportedBuilds(), key)); }

// The classes of the real image, told apart by the game's own answers, get what they should.
void RealClasses(Game& g) {
    const std::vector<uint64_t> tables = g.UnitTables();
    std::map<std::string, int> kinds;
    const Unit sentinel = g.Sentinel(), enemy = g.Enemy();
    Cheat({{CHEAT_INFINITE_HEALTH, 1}, {CHEAT_DAMAGE_MULTIPLIER, 4}, {CHEAT_INFINITE_EP, 1}, {CHEAT_INSTANT_WEAPON_COOLDOWN, 1}});
    for (const uint64_t table : tables) {
        const auto ask = [&](uint32_t question, const Unit& unit) { return (g.Ask(g.Function(table, g.Question(question)), unit) & 0xff) != 0; };
        for (const int side : {0, 1, 2}) {
            Unit unit = g.Make(Class::kSentinel, side, 640, 8.0f);
            unit.table() = reinterpret_cast<uint64_t>(g.image()) + table;
            const bool players = ask(0xa0, unit), enemys = ask(0xa8, unit), piloted = ask(0xb0, unit), hostile = ask(0xc8, unit);
            const bool protects = piloted && players;
            const About about("class " + Shown(table) + ", side " + std::to_string(side) + ": player's " + std::to_string(players) + ", enemy's " +
                                  std::to_string(enemys) + ", piloted " + std::to_string(piloted) + ", enemy " + std::to_string(hostile),
                              [&g] { return g.State(); });
            CHECK(ask(0x90, unit));
            CHECK(players == (side == 0));
            CHECK(enemys == (side == 1));
            CHECK(g.Damage(unit.address(), enemy.address(), 50) == (protects ? 0 : 50));
            CHECK(g.Damage(unit.address(), sentinel.address(), 50) == (protects ? 0 : hostile && enemys ? 200 : 50));
            CHECK(g.Wait(unit, 60) == (protects ? 0.0f : 60.0f));
            CHECK(g.Spend(unit, 5.0f) == (protects ? 8.0f : 3.0f));
            CHECK(!ask(0x100, unit));
            unit.hp() = 0;
            CHECK(ask(0x100, unit)); // the HP is where the game itself looks for it
            if (side == 0) {
                ++kinds[piloted ? "Sentinel" : hostile ? "enemy" : ask(0xd8, unit) ? "shot" : ask(0xe8, unit) ? "deployable" : "other"];
            }
        }
    }
    const bool first = !g.Knows(Class::kDefending); // the first Japanese version has fewer classes
    CHECK(kinds["Sentinel"] == 2);
    CHECK(kinds["enemy"] == 4);
    CHECK(kinds["deployable"] == (first ? 2 : 4));
    CHECK(kinds["shot"] == (first ? 32 : 34));
    CHECK(kinds["other"] == (first ? 1 : 4));
}

// What was seen on a build's image, for the scenarios that compare images.
struct Watched {
    std::vector<int> hits;                                                // of EveryHit
    std::array<std::pair<bool, bool>, size_t(Class::kCount)> answers{};   // piloted, enemy: from the game's own functions
    int enemy_classes = 0, enemy_hits = 0;
    std::vector<std::string> enemy_hits_wrong;
};
std::map<std::string, Watched> made_up_builds, real_builds;

Watched Watch(Game& g) {
    Watched seen;
    seen.hits = EveryHit(g).dealt;
    for (size_t kind = 0; kind < size_t(Class::kCount); ++kind) {
        if (g.Knows(Class(kind))) {
            seen.answers[kind] = {g.Answer(Class(kind), g.form.layout.is_piloted), g.Answer(Class(kind), g.form.layout.is_enemy)};
        }
    }
    return seen;
}
void WatchEnemies(Game& g, Watched& seen) {
    const Unit sentinel = g.Sentinel(), ally = g.Make(Class::kDeployable, 0), shot = g.Make(Class::kShot, 0);
    for (const uint64_t table : g.UnitTables()) {
        Unit enemy = g.Enemy(100000);
        enemy.table() = reinterpret_cast<uint64_t>(g.image()) + table;
        if (!(g.Ask(g.Function(table, g.Question(0xc8)), enemy) & 0xff)) {
            continue;
        }
        ++seen.enemy_classes;
        for (const int factor : {2, 4, 10, 25, 50, 100}) {
            Cheat({{CHEAT_DAMAGE_MULTIPLIER, factor}});
            for (const Unit* attacker : {&sentinel, &ally, &shot}) {
                ++seen.enemy_hits;
                if (g.Damage(enemy.address(), attacker->address(), 123) != 123 * factor) {
                    seen.enemy_hits_wrong.push_back("class " + Shown(table) + ", " + g.State());
                }
            }
        }
    }
}

using Range = std::pair<uint32_t, uint32_t>;
std::vector<Range> Changed(const std::vector<uint8_t>& before, const std::vector<uint8_t>& after, uint64_t size) {
    std::vector<Range> changed;
    for (uint32_t at = 0; at < size; ++at) {
        if (before[at] != after[at]) {
            if (!changed.empty() && changed.back().second == at) {
                ++changed.back().second;
            } else {
                changed.emplace_back(at, at + 1);
            }
        }
    }
    return changed;
}
bool Overlap(const std::vector<Range>& a, const std::vector<Range>& b) {
    return std::any_of(a.begin(), a.end(), [&](const Range& x) {
        return std::any_of(b.begin(), b.end(), [&](const Range& y) { return x.first < y.second && y.first < x.second; });
    });
}
enum Patch { kResolutionPatch, kIntroPatch, kExitPatch, kLzcntPatch, kReadbackPatch, kCheatsPatch, kTextsPatch, kPatchCount };

// Every feature of the port on one image, one after the other as the loader does it, and what each of them changed.
std::array<std::vector<Range>, kPatchCount> AllPatches(const std::string& boot, const char* key) {
    std::array<std::vector<Range>, kPatchCount> changed;
    Guest guest = *OpenGuest(boot);
    size_t used = 0;
    const auto step = [&](Patch patch, size_t stubs, const std::function<bool(uint8_t* at)>& install) {
        const std::vector<uint8_t> before = guest.bytes;
        CHECK(install(guest.stubs() + used));
        changed[patch] = Changed(before, guest.bytes, guest.size);
        CHECK(!changed[patch].empty());
        used += stubs;
    };
    step(kResolutionPatch, 0, [&](uint8_t*) { return InstallResolution(guest, key) == 1; });
    step(kIntroPatch, skip_intro_stub_bytes(),
         [&](uint8_t* at) { return skip_intro_install(guest.image(), guest.size, guest.entry, key, at, skip_intro_stub_bytes()); });
    step(kExitPatch, exit_game_stub_bytes(), [&](uint8_t* at) {
        const int installed = exit_game_install(guest.image(), guest.size, guest.entry, key, at, exit_game_stub_bytes());
        exit_game_reset();
        return installed;
    });
    step(kLzcntPatch, lzcnt_compat_stub_bytes(), [&](uint8_t* at) {
        return lzcnt_compat_install(guest.image(), guest.size, guest.entry, at, lzcnt_compat_stub_bytes(), nullptr) == LZCNT_COMPAT_OK;
    });
    step(kReadbackPatch, capture_readback_stub_bytes(), [&](uint8_t* at) {
        return capture_readback_install(guest.image(), guest.size, guest.entry, key, at, capture_readback_stub_bytes());
    });
    step(kCheatsPatch, cheat_sites_stub_bytes(), [&](uint8_t* at) {
        return HookImage(guest.image(), guest.size, guest.entry, key, at, cheat_sites_stub_bytes()) == CHEAT_COUNT;
    });
    static WatchedTexts texts;
    step(kTextsPatch, text_watch_stub_bytes(), [&](uint8_t* at) {
        return text_watch_install(guest.image(), guest.size, guest.entry, key, at, text_watch_stub_bytes(), &texts.list);
    });
    text_watch_use(nullptr);
    ReleaseHooks();
    return changed;
}

void InstallsWhole(Game& g) {
    g.Uninstall();
    CHECK(g.Install() == CHEAT_COUNT);
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        CHECK(!cheat_unavailable(CheatId(id)));
    }
    for (int site = 0; site < CHEAT_SITE_ACTIVE_UNIT; ++site) {
        CHECK(g.image()[g.SiteOffset(site)] == 0xe9);
    }
}
void Battery(Game& g) {
    const auto run = [&g](const char* name, Behaviour check) {
        const About about(name, [&g] { return g.State(); });
        Step(g.Name() + ": " + name);
        g.Ready();
        check(g);
    };
    run("installed whole", InstallsWhole);
    run("like the original", LikeTheOriginal);
    run("only the value", OnlyTheValue);
    for (const auto& [name, check] : kBehaviour) {
        run(name, check);
    }
}

// What each cheat does to the value the game itself keeps, off, on and off again, by the game's own code and functions.
void EffectInMemory(Game& g) {
    Unit sentinel = g.Sentinel(), enemy = g.Enemy(), terminal = g.Terminal();
    g.Turn(&sentinel);
    g.Defend(&terminal);
    const auto health = [&](Unit& target, const Unit& attacker, int hp, int amount) {
        target.hp() = hp;
        return g.HealthAfter(target, &attacker, amount, hp);
    };
    const auto ep = [&](Unit& unit, float cost) {
        unit.ep() = 80.0f;
        return g.EpAfter(unit, cost, 100.0f);
    };
    const auto experience = [&](int gain) { return g.Experience(gain, 900000); };
    struct Effect {
        CheatId cheat;
        int value;
        std::function<int64_t()> run;
        int64_t off, on;
    };
    const auto chips = [&](CheatSite site, int64_t have) { return [&g, site, have] { return g.ChipsAfter(site, have, 500); }; };
    const Effect effects[] = {
        {CHEAT_INFINITE_HEALTH, 1, [&] { return health(sentinel, enemy, 1000, 300); }, 700, 1000},
        {CHEAT_INFINITE_HEALTH, 1, [&] { return health(sentinel, enemy, 1000, 5000); }, 0, 1000},
        {CHEAT_INFINITE_HEALTH, 1, [&] { return health(enemy, sentinel, 1000, 300); }, 700, 700},
        {CHEAT_INFINITE_HEALTH, 1, [&] { return health(terminal, enemy, 1000, 300); }, 700, 700},
        {CHEAT_INFINITE_TERMINAL_HEALTH, 1, [&] { return health(terminal, enemy, 1000, 300); }, 700, 1000},
        {CHEAT_INFINITE_TERMINAL_HEALTH, 1, [&] { return health(sentinel, enemy, 1000, 300); }, 700, 700},
        {CHEAT_DAMAGE_MULTIPLIER, 10, [&] { return health(enemy, sentinel, 5000, 123); }, 4877, 3770},
        {CHEAT_DAMAGE_MULTIPLIER, 100, [&] { return health(enemy, sentinel, 5000, 123); }, 4877, 0},
        {CHEAT_DAMAGE_MULTIPLIER, 100, [&] { return health(sentinel, enemy, 5000, 123); }, 4877, 4877},
        {CHEAT_ONE_HIT_KILL, 1, [&] { return health(enemy, sentinel, 2000000000, 1); }, 1999999999, 0},
        {CHEAT_ONE_HIT_KILL, 1, [&] { return health(sentinel, enemy, 1000, 1); }, 999, 999},
        {CHEAT_INFINITE_EP, 1, [&] { return int64_t(ep(sentinel, 30.0f)); }, 50, 80},
        {CHEAT_INFINITE_EP, 1, [&] { return int64_t(ep(enemy, 30.0f)); }, 50, 50},
        {CHEAT_INSTANT_WEAPON_COOLDOWN, 1, [&] { return int64_t(g.WaitAfter(sentinel, 240, 0.0f)); }, 240, 0},
        {CHEAT_INSTANT_WEAPON_COOLDOWN, 1, [&] { return int64_t(g.WaitAfter(enemy, 240, 0.0f)); }, 240, 240},
        {CHEAT_NO_BRAIN_OVERLOAD, 1, [&] { return g.BrainLoadAfter(400, 90); }, 490, 400},
        {CHEAT_NO_BRAIN_OVERLOAD, 1, [&] { return g.BrainLoadAfter(9990, 90); }, 10000, 9990},
        {CHEAT_EXPERIENCE_MULTIPLIER, 25, [&] { return experience(1200); }, 1200, 30000},
        {CHEAT_EXPERIENCE_MULTIPLIER, 100, [&] { return experience(100000); }, 100000, 900000},
        {CHEAT_META_CHIPS_MULTIPLIER, 25, chips(CHEAT_SITE_CHIPS_PICKUP, 1000), 1500, 13500},
        {CHEAT_META_CHIPS_MULTIPLIER, 25, chips(CHEAT_SITE_CHIPS_BONUS, 1000), 1500, 13500},
        {CHEAT_META_CHIPS_MULTIPLIER, 25, chips(CHEAT_SITE_CHIPS_STORY, 1000), 1500, 13500},
        {CHEAT_META_CHIPS_MULTIPLIER, 100, chips(CHEAT_SITE_CHIPS_PICKUP, Game::kMostChips - 9000), Game::kMostChips - 8500, Game::kMostChips},
        {CHEAT_META_CHIPS_MULTIPLIER, 100, chips(CHEAT_SITE_CHIPS_BONUS, Game::kMostChips - 9000), Game::kMostChips - 8500, Game::kMostChips},
        {CHEAT_META_CHIPS_MULTIPLIER, 100, chips(CHEAT_SITE_CHIPS_STORY, Game::kMostChips - 9000), Game::kMostChips - 8500, Game::kMostChips},
        {CHEAT_INFINITE_META_SKILLS, 1, [&] { return g.UsesAfter(3); }, 2, 3},
        {CHEAT_INFINITE_META_SKILLS, 1, [&] { return int64_t(g.GaugeAfter(9, 9)); }, 0, 9},
    };
    for (const Effect& effect : effects) {
        const About about(std::string(cheat_info(effect.cheat)->name) + ", effect " + std::to_string(&effect - effects + 1), [&g] { return g.State(); });
        Cheat();
        CHECK(effect.run() == effect.off);
        Cheat({{effect.cheat, effect.value}});
        CHECK(effect.run() == effect.on);
        CHECK(cheat_choose(effect.cheat, 0) && effect.run() == effect.off);
    }
    Cheat();
    g.chips() = 12345;
    CHECK(max_chips_request());
    g.ShownChips();
    CHECK(g.chips() == Game::kMostChips && max_chips_state() == MAX_CHIPS_DONE);
    max_chips_dismiss();
    g.chips() = 12345;
    g.ShownChips();
    CHECK(g.chips() == 12345); // once for each request
}
// The loader makes a cheat available while the menu, on its own thread, turns it on: neither may undo the other.
void MenuAndLoaderAtOnce() {
    int lost = 0;
    for (int round = 0; round < 20000; ++round) {
        Cheat();
        cheat_set_unavailable(CHEAT_DAMAGE_MULTIPLIER, nullptr);
        std::atomic<int> ready{0};
        const auto together = [&ready] {
            for (++ready; ready < 2;) {
            }
        };
        std::thread loader([&] {
            together();
            cheat_set_unavailable(CHEAT_DAMAGE_MULTIPLIER, nullptr);
        });
        together();
        cheat_choose(CHEAT_DAMAGE_MULTIPLIER, 4);
        loader.join();
        lost += cheat_value(CHEAT_DAMAGE_MULTIPLIER) != 4;
    }
    CHECK(lost == 0);
    cheat_set_unavailable(CHEAT_DAMAGE_MULTIPLIER, "test"); // and what is chosen comes back with the cheat
    CHECK(cheat_value(CHEAT_DAMAGE_MULTIPLIER) == 0 && !cheat_choose(CHEAT_DAMAGE_MULTIPLIER, 2));
    cheat_set_unavailable(CHEAT_DAMAGE_MULTIPLIER, nullptr);
    CHECK(cheat_value(CHEAT_DAMAGE_MULTIPLIER) == 4);
}

void SupportedBuild(const char* key) {
    const std::string code = CodeKeyOf(key);
    const Form& form = FormOf(code);
    CHECK(cheat_sites_known(form.build));
    {
        const About about(std::string(key) + ", made-up image");
        Game made_up(form);
        Battery(made_up);
        made_up_builds[key] = Watch(made_up.Ready());
    }
    const std::optional<std::string> boot = RealBoot(RealImages(), key);
    if (!boot) {
        Skip(std::string(key) + ": " + kNoImages);
        return;
    }
    const About about(std::string(key) + ", the real code");
    const std::string before = Sha256(*boot);
    {
        Game real(form, &*boot);
        Battery(real);
        Step(real.Name() + ": effect in memory");
        EffectInMemory(real.Ready());
        for (int id = 0; id < CHEAT_COUNT; ++id) std::printf("coverage: Cheats: %s | %s\n", cheat_info(CheatId(id))->name, key);
        Step(real.Name() + ": the same with Portuguese (Brazil)");
        const int before_texts = failures;
        CHECK(real.Ready().WatchTexts());
        EffectInMemory(real);
        text_watch_use(nullptr);
        if (failures == before_texts) std::printf("coverage: Cheats beside Portuguese (Brazil): every effect | %s\n", key);
        real.Uninstall();
        Step(real.Name() + ": every class");
        RealClasses(real.Ready());
        Watched seen = Watch(real.Ready());
        WatchEnemies(real.Ready(), seen);
        real_builds[key] = std::move(seen);
    }
    const Guest guest = *OpenGuest(*boot);
    CodeSurvey survey{};
    cheat_sites_survey(guest.bytes.data(), guest.size, &survey);
    CHECK(survey.validated && !survey.problem[0] && Has(survey.like, form.build) && survey.range_count == CHEAT_SITE_ACTIVE_UNIT);
    CHECK(survey.check_count == 8 && std::all_of(survey.checks, survey.checks + survey.check_count,
                                                 [](const CodeCheck& check) { return check.found == check.expected; }));
    CHECK(Sha256(ReadWhole(RealImages() / key / "boot.bin")) == before);
}
void SkipBuildsNotRun() {
    for (const char* key : kBuildKeys) {
        if (!real_builds.contains(key)) {
            Skip(std::string(key) + ": its real code did not run here");
        }
    }
}
void EnemyClassesOfEveryBuild() {
    for (const auto& [key, seen] : real_builds) {
        const About about(key, [&seen] { return FirstOf(seen.enemy_hits_wrong); });
        CHECK(seen.enemy_hits_wrong.empty());
        CHECK(seen.enemy_classes == 4);
        CHECK(seen.enemy_hits == 4 * 6 * 3);
    }
    Game& g = Main();
    int values[CHEAT_COUNT] = {};
    values[CHEAT_DAMAGE_MULTIPLIER] = 3; // not one of the factors, so the cheat stays off
    cheats_start(values);
    cheat_set_unavailable(CHEAT_DAMAGE_MULTIPLIER, nullptr);
    CHECK(cheat_value(CHEAT_DAMAGE_MULTIPLIER) == 0);
    CHECK(g.Damage(g.Enemy().address(), g.Sentinel().address(), 50) == 50);
    SkipBuildsNotRun();
}
void MadeUpLikeReal() {
    for (const auto& [key, real] : real_builds) {
        const About about(key);
        const Watched& made_up = made_up_builds.at(key);
        std::vector<std::string> different;
        REQUIRE(made_up.hits.size() == real.hits.size());
        size_t compared = 0;
        for (size_t i = 0; i < real.hits.size(); ++i) {
            if (made_up.hits[i] == kNoSuchClass || real.hits[i] == kNoSuchClass) {
                continue;
            }
            ++compared;
            if (made_up.hits[i] != real.hits[i]) {
                different.push_back("hit " + std::to_string(i) + ": " + std::to_string(made_up.hits[i]) + " made up, " +
                                    std::to_string(real.hits[i]) + " real");
            }
        }
        const About hits("every hit", [&different] { return FirstOf(different); });
        CHECK(different.empty());
        CHECK(compared >= 6 * 16 * 16);
        for (size_t kind = 0; kind < size_t(Class::kCount); ++kind) {
            const About unit(kClassNames[kind]);
            CHECK(made_up.answers[kind] == real.answers[kind]);
        }
    }
    SkipBuildsNotRun();
}
void AlternateEurope() {
    const GameBuild& europe = LabBuild("CUSA19620-1.01");
    REQUIRE(europe.alternate_eboots.size() == 1);
    for (const size_t packaging : {size_t(0), size_t(1)}) {
        const FileIdentity found = Identify(LabEboot(europe, packaging), europe);
        CHECK(found.accepted() && found.build == &europe && found.packaging == packaging);
        CHECK(cheat_sites_known(CodeBuildKey(*found.build).c_str()));
    }
}
void EquivalentExecutable() {
    for (const char* key : kBuildKeys) {
        const About about(key);
        const GameBuild& lab = LabBuild(key);
        const FileIdentity found = Identify(LabEboot(lab, "another signature"), lab);
        CHECK(found.kind == FileKind::kEquivalent && found.build == &lab && cheat_sites_known(CodeBuildKey(*found.build).c_str()));
    }
}

int InstallAs(Game& g, const char* build) {
    g.Uninstall();
    const std::vector<uint8_t> before(g.image(), g.image() + g.size());
    const int available = g.InstallAs(build);
    if (!available) {
        CHECK(std::equal(before.begin(), before.end(), g.image()));
    }
    return available;
}
void NothingAvailable(const char* reason) {
    for (int i = 0; i < CHEAT_COUNT; ++i) {
        const CheatId id = CheatId(i);
        CHECK(cheat_unavailable(id) && std::string_view(cheat_unavailable(id)) == reason && cheat_value(id) == 0);
        CHECK(cheat_info(id)->kind == CHEAT_ACTION || !cheat_choose(id, cheat_info(id)->values[1]));
    }
    CHECK(!max_chips_request());
}
constexpr char kOtherVersion[] = "Not available for this version of the game.";
constexpr char kOtherCode[] = "Not available: the game's code is not the expected one.";
void UnknownExecutable() {
    const GameBuild& usa = LabBuild(kUsa100);
    CHECK(!Identify(LabEboot(usa, kCodeByte), usa).accepted());
    const Stored all_on = [] {
        Stored values{};
        for (const auto& [id, value] : kEverything) {
            values[id] = value;
        }
        return values;
    }();
    for (const char* build : {static_cast<const char*>(nullptr), "", "CUSA19610", "CUSA19610-1.03", "CUSA99999-1.00"}) {
        Game& g = Main();
        cheats_start(all_on.data());
        CHECK(InstallAs(g, build) == 0); // the same code is no reason to turn them on
        NothingAvailable(kOtherVersion);
    }
}
void AsiaVersion102() {
    CHECK(std::none_of(SupportedBuilds().begin(), SupportedBuilds().end(), [](const GameBuild& build) { return BuildKey(build) == kAsia102; }));
    CHECK(!cheat_sites_known(kAsia102));
    static Game asia(FormOf("CUSA18093-1.00"));
    CHECK(InstallAs(asia, kAsia102) == 0);
    NothingAvailable(kOtherVersion);
    const BuildSurvey survey = SurveyOf(TheEdition());
    CHECK(Is(survey, kSurveyCheats, SurveyState::kMatched));
    CHECK(HasLine(FeatureOf(survey, kSurveyCheats).details, "registered sites that fit: none"));
    CHECK(HasLine(Diagnose(TheEdition()).lines, "  a match is evidence for adding support, not support"));
}

// ---------------------------------------------------------------------- hooks ---

std::vector<short> Pattern(const CheatSnippet& code) {
    std::vector<short> pattern;
    for (size_t at = 0; at < code.bytes.size(); ++at) {
        pattern.push_back(code.exact[at] ? short(code.bytes[at]) : short(CODE_ANY));
    }
    return pattern;
}
using Sites = std::array<CheatSiteFound, CHEAT_SITE_COUNT>;
Sites Locate(const uint8_t* image, uint64_t size, const char* build, CheatSitesLocate expected, std::string* why = nullptr) {
    Sites sites{};
    char text[160] = "";
    CHECK(cheat_sites_locate(image, size, build, sites.data(), text, sizeof(text)) == expected);
    if (why) {
        *why = text;
    }
    return sites;
}
std::vector<uint8_t> Image(const char* build) {
    Game game(FormOf(build));
    return {game.image(), game.image() + game.size()};
}
uint32_t StartOf(const char* build, const Sites& sites, int site) { return sites[site].offset - uint32_t(CheatCode(build, CheatSite(site)).site); }

uint32_t BrokenCheats(const std::set<int>& wrong) {
    uint32_t cheats = 0;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        for (const int site : wrong) {
            cheats |= (cheat_sites_needed(CheatId(id)) >> site & 1) << id;
        }
    }
    return cheats;
}
bool Untouched(const std::vector<uint8_t>& before, const std::vector<uint8_t>& after, const CheatSiteFound& site) {
    return std::equal(before.begin() + site.offset, before.begin() + site.offset + site.length, after.begin() + site.offset);
}
// A cheat that needs a wrong signature is unavailable as a whole and leaves no trace in the image.
void OnlyThose(const std::vector<uint8_t>& image, const char* build, const std::set<int>& wrong) {
    const Sites sites = Locate(image.data(), image.size(), build, CHEAT_SITES_MISMATCH);
    for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
        const About about(std::string("signature of ") + cheat_site_name(CheatSite(site)));
        CHECK(sites[site].right == !wrong.contains(site));
    }
    Copy copy(image);
    const uint32_t broken = BrokenCheats(wrong);
    CHECK(broken != 0);
    CHECK(copy.Install(build) == CHEAT_COUNT - std::popcount(broken));
    uint32_t hooked = 0;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const About about(cheat_info(CheatId(id))->name);
        const bool is_broken = broken >> id & 1;
        CHECK((cheat_unavailable(CheatId(id)) != nullptr) == is_broken);
        CHECK(!is_broken || std::string_view(cheat_unavailable(CheatId(id))) == kOtherCode);
        hooked |= is_broken ? 0 : cheat_sites_needed(CheatId(id));
    }
    for (int site = 0; site < CHEAT_SITE_ACTIVE_UNIT; ++site) {
        const About about(std::string("code at ") + cheat_site_name(CheatSite(site)));
        CHECK(Untouched(image, copy.bytes, sites[site]) == !(hooked >> site & 1));
    }
}
bool HasExact(const char* build, const Sites& sites, int site, uint32_t offset) {
    const CheatSnippet code = CheatCode(build, CheatSite(site));
    const uint32_t start = StartOf(build, sites, site);
    return offset >= start && offset - start < code.bytes.size() && code.exact[offset - start];
}
// Two signatures can share bytes, and what breaks one breaks both.
std::set<int> SignaturesIn(const char* build, const Sites& sites, uint32_t from, uint32_t to) {
    std::set<int> there;
    for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
        for (uint32_t at = from; at < to; ++at) {
            if (HasExact(build, sites, site, at)) {
                there.insert(site);
                break;
            }
        }
    }
    return there;
}
// A byte that counts for this signature and for no other one.
uint32_t OwnByte(const char* build, const Sites& sites, int site) {
    const uint32_t start = StartOf(build, sites, site);
    for (uint32_t at = start; at < start + CheatCode(build, CheatSite(site)).bytes.size(); ++at) {
        if (SignaturesIn(build, sites, at, at + 1) == std::set<int>{site}) {
            return at;
        }
    }
    throw std::runtime_error(std::string("no byte of its own: ") + cheat_site_name(CheatSite(site)));
}

void ValidSignature() {
    for (const Form& form : kForms) {
        const About about(form.build);
        const std::vector<uint8_t> image = Image(form.build);
        std::string why;
        for (const CheatSiteFound& site : Locate(image.data(), image.size(), form.build, CHEAT_SITES_FOUND, &why)) {
            CHECK(site.right && (site.hooked ? site.length >= GUEST_HOOK_MIN_LENGTH && site.length <= GUEST_HOOK_MAX_LENGTH : site.length == 4));
        }
        CHECK(why.empty());
    }
}
void AbsentSignature() {
    for (const char* build : {"CUSA19610-1.00", "CUSA19610-1.02"}) {
        const std::vector<uint8_t> image = Image(build);
        const Sites sites = Locate(image.data(), image.size(), build, CHEAT_SITES_FOUND);
        for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
            const About about(std::string(build) + ", " + cheat_site_name(CheatSite(site)));
            std::vector<uint8_t> changed = image;
            const uint32_t start = StartOf(build, sites, site), length = uint32_t(CheatCode(build, CheatSite(site)).bytes.size());
            std::fill_n(changed.begin() + start, length, 0xcc);
            const std::set<int> wrong = SignaturesIn(build, sites, start, start + length);
            CHECK(wrong.contains(site));
            OnlyThose(changed, build, wrong);
        }
    }
    const std::vector<uint8_t> empty(0x400000, 0xcc);
    std::string why;
    Locate(empty.data(), empty.size(), "CUSA19610-1.02", CHEAT_SITES_MISMATCH, &why);
    CHECK(why == "damage at 0xbb42b: code differs");
}
// In the later form the signatures of a use and of the gauge share two bytes.
void MetaSkillSignatures() {
    constexpr int kFour[] = {CHEAT_SITE_META_USE, CHEAT_SITE_META_GAUGE, CHEAT_SITE_META_READY, CHEAT_SITE_META_COUNT};
    for (const Form& form : kForms) {
        const About about(form.build);
        const std::vector<uint8_t> image = Image(form.build);
        const Sites sites = Locate(image.data(), image.size(), form.build, CHEAT_SITES_FOUND);
        std::vector<uint32_t> shared;
        const uint32_t use = StartOf(form.build, sites, CHEAT_SITE_META_USE);
        for (uint32_t at = use; at < use + CheatCode(form.build, CHEAT_SITE_META_USE).bytes.size(); ++at) {
            if (HasExact(form.build, sites, CHEAT_SITE_META_USE, at) && HasExact(form.build, sites, CHEAT_SITE_META_GAUGE, at)) {
                shared.push_back(at);
            }
        }
        CHECK(shared.size() == (form.layout.health == kLaterLayout.health ? 2 : 0));
        const auto break_at = [&](std::initializer_list<uint32_t> places, const std::set<int>& wrong) {
            std::vector<uint8_t> changed = image;
            for (const uint32_t at : places) {
                changed[at] ^= 0x01;
            }
            OnlyThose(changed, form.build, wrong);
        };
        for (const int site : kFour) {
            const About alone(cheat_site_name(CheatSite(site)));
            break_at({OwnByte(form.build, sites, site)}, {site});
        }
        for (const uint32_t at : shared) {
            const About both("a byte of both");
            break_at({at}, {CHEAT_SITE_META_USE, CHEAT_SITE_META_GAUGE});
        }
        const About two("a use and the count");
        break_at({OwnByte(form.build, sites, CHEAT_SITE_META_USE), OwnByte(form.build, sites, CHEAT_SITE_META_COUNT)},
                 {CHEAT_SITE_META_USE, CHEAT_SITE_META_COUNT});
    }
}
void GroupNeedsEveryPlace() {
    const std::vector<int> groups[] = {{CHEAT_SITE_EP_SPEND, CHEAT_SITE_EP_CHECK, CHEAT_SITE_ACTIVE_UNIT},
                                       {CHEAT_SITE_CHIPS_PICKUP, CHEAT_SITE_CHIPS_BONUS, CHEAT_SITE_CHIPS_STORY},
                                       {CHEAT_SITE_META_USE, CHEAT_SITE_META_GAUGE, CHEAT_SITE_META_READY, CHEAT_SITE_META_COUNT}};
    const char* const build = "CUSA19610-1.02";
    const std::vector<uint8_t> image = Image(build);
    const Sites sites = Locate(image.data(), image.size(), build, CHEAT_SITES_FOUND);
    for (const std::vector<int>& group : groups) {
        for (uint32_t missing = 1; missing < 1u << group.size(); ++missing) {
            std::vector<uint8_t> changed = image;
            std::set<int> wrong;
            for (size_t i = 0; i < group.size(); ++i) {
                if (missing >> i & 1) {
                    changed[OwnByte(build, sites, group[i])] ^= 0x01;
                    wrong.insert(group[i]);
                }
            }
            const About about(std::string(cheat_site_name(CheatSite(group[0]))) + " and what belongs to it, missing " + std::to_string(missing));
            OnlyThose(changed, build, wrong);
        }
    }
    std::vector<uint8_t> half = image; // a changed place would be noticed
    CHECK(Untouched(image, half, sites[CHEAT_SITE_META_READY]));
    half[sites[CHEAT_SITE_META_READY].offset] = 0xe9;
    CHECK(!Untouched(image, half, sites[CHEAT_SITE_META_READY]));
}
void DuplicatedSignature() {
    const char* const build = "CUSA19610-1.02";
    const std::vector<uint8_t> image = Image(build);
    for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
        const About about(cheat_site_name(CheatSite(site)));
        std::vector<uint8_t> changed = image;
        const std::vector<uint8_t> code = CheatCode(build, CheatSite(site)).bytes;
        std::copy(code.begin(), code.end(), changed.begin() + 0x3c0000);
        std::string why;
        Locate(changed.data(), changed.size(), build, CHEAT_SITES_MISMATCH, &why);
        CHECK(why.starts_with(cheat_site_name(CheatSite(site))) && why.ends_with("code found more than once"));
        OnlyThose(changed, build, {site});
    }
}
void ChangedSignature() {
    for (const Form& form : kForms) {
        const std::vector<uint8_t> image = Image(form.build);
        const Sites sites = Locate(image.data(), image.size(), form.build, CHEAT_SITES_FOUND);
        for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
            const About about(std::string(form.build) + ", " + cheat_site_name(CheatSite(site)));
            const CheatSnippet code = CheatCode(form.build, CheatSite(site));
            for (size_t at = 0; at < code.bytes.size(); ++at) { // every byte that is not left open
                if (code.exact[at]) {
                    std::vector<uint8_t> piece(image.begin() + StartOf(form.build, sites, site),
                                               image.begin() + StartOf(form.build, sites, site) + std::ptrdiff_t(code.bytes.size()));
                    piece[at] ^= 0x01;
                    CHECK(!code_signature_matches(piece.data(), Pattern(code).data(), code.bytes.size()));
                }
            }
            std::vector<uint8_t> changed = image;
            const size_t last = size_t(std::find(code.exact.rbegin(), code.exact.rend(), true) - code.exact.rbegin());
            changed[StartOf(form.build, sites, site) + code.bytes.size() - 1 - last] ^= 0x01;
            const Sites found = Locate(changed.data(), changed.size(), form.build, CHEAT_SITES_MISMATCH);
            CHECK(!found[site].right);
        }
    }
}
void CutImage() {
    for (const Form& form : kForms) {
        const std::vector<uint8_t> image = Image(form.build);
        const Sites whole = Locate(image.data(), image.size(), form.build, CHEAT_SITES_FOUND);
        for (const size_t size : {size_t(0), size_t(1), size_t(0x1000), size_t(whole[CHEAT_SITE_EP_SPEND].offset + 3), size_t(0x200000)}) {
            Copy cut(std::vector<uint8_t>(image.begin(), image.begin() + std::ptrdiff_t(size)));
            const Sites sites = Locate(cut.bytes.data(), size, form.build, CHEAT_SITES_MISMATCH);
            std::set<int> missing;
            for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
                CHECK(!sites[site].right || size_t(sites[site].offset) + sites[site].length <= size);
                if (!sites[site].right) {
                    missing.insert(site);
                }
            }
            CHECK(!missing.empty());
            CHECK(cut.Install(form.build) < CHEAT_COUNT);
            for (int id = 0; id < CHEAT_COUNT; ++id) { // nothing works with a place that was cut off
                CHECK(cheat_unavailable(CheatId(id)) || !(BrokenCheats(missing) >> id & 1));
            }
        }
    }
}
void ElsewhereInTheImage() {
    const char* const build = "CUSA10602-1.00";
    const std::vector<uint8_t> image = Image(build);
    const Sites sites = Locate(image.data(), image.size(), build, CHEAT_SITES_FOUND);
    for (int site = 0; site < CHEAT_SITE_COUNT; ++site) { // the right code, once, but in another part of the image
        const About about(cheat_site_name(CheatSite(site)));
        std::vector<uint8_t> changed = image;
        const std::vector<uint8_t> code = CheatCode(build, CheatSite(site)).bytes;
        const auto place = changed.begin() + StartOf(build, sites, site);
        std::fill_n(place, code.size(), 0xcc);
        std::copy(code.begin(), code.end(), changed.begin() + 0x3c0000);
        std::string why;
        Locate(changed.data(), changed.size(), build, CHEAT_SITES_MISMATCH, &why);
        CHECK(why.ends_with("code moved"));
        OnlyThose(changed, build, {site});
    }
}
void LinksOutside() {
    for (const auto& [link, cheat] : {std::pair(CHEAT_SITE_TERMINAL, CHEAT_INFINITE_TERMINAL_HEALTH), std::pair(CHEAT_SITE_ACTIVE_UNIT, CHEAT_INFINITE_EP)}) {
        const char* const build = "CUSA19610-1.02";
        const std::vector<uint8_t> image = Image(build);
        const Sites sites = Locate(image.data(), image.size(), build, CHEAT_SITES_FOUND);
        const uint32_t next = sites[link].offset + 4;
        for (const uint32_t displacement : {0x7ffffff0u, 0x80000000u, uint32_t(image.size()) - next, 0x3f0001u - next, 0u - next - 8}) {
            const About about(std::string(cheat_site_name(link)) + " " + std::to_string(displacement));
            Copy changed(image);
            std::memcpy(changed.bytes.data() + sites[link].offset, &displacement, 4);
            CHECK(changed.Install(build) == CHEAT_COUNT - 1);
            for (int id = 0; id < CHEAT_COUNT; ++id) {
                CHECK((cheat_unavailable(CheatId(id)) != nullptr) == (id == cheat));
            }
        }
    }
}
void PartlyChangedInstruction() {
    const char* const build = "CUSA19610-1.00";
    const std::vector<uint8_t> image = Image(build);
    const Sites sites = Locate(image.data(), image.size(), build, CHEAT_SITES_FOUND);
    for (int site = 0; site < CHEAT_SITE_ACTIVE_UNIT; ++site) {
        const About about(cheat_site_name(CheatSite(site)));
        std::vector<uint8_t> changed = image;
        const CheatSnippet code = CheatCode(build, CheatSite(site));
        size_t at = code.site + code.site_length - 1;
        while (!code.exact[at]) {
            --at;
        }
        changed[StartOf(build, sites, site) + at] ^= 0x10; // as another program's patch would leave it
        OnlyThose(changed, build, {site});
    }
}
void NoCommonBytes() {
    for (const Form& form : kForms) {
        const std::vector<uint8_t> image = Image(form.build);
        Sites sites = Locate(image.data(), image.size(), form.build, CHEAT_SITES_FOUND);
        std::sort(sites.begin(), sites.end(), [](const CheatSiteFound& a, const CheatSiteFound& b) { return a.offset < b.offset; });
        for (size_t i = 1; i < sites.size(); ++i) {
            CHECK(sites[i - 1].offset + sites[i - 1].length <= sites[i].offset);
        }
    }
    std::vector<uint8_t> image(0x1000, 0x90);
    GuestHook hooks[] = {{"a", 0x100, 6, {}, cheat_damage_hook}, {"b", 0x105, 6, {}, cheat_damage_hook}};
    for (GuestHook& hook : hooks) {
        std::fill_n(hook.original, 6, uint8_t(0x90));
    }
    CHECK(guest_hooks_verify(image.data(), image.size(), 0, nullptr, hooks, 2, nullptr) == GUEST_HOOK_OVERLAP);
}
void WithTheOtherPatches(std::initializer_list<Patch> others) {
    for (const char* key : kBuildKeys) {
        const std::optional<std::string> boot = RealBoot(RealImages(), key);
        if (!boot) {
            Skip(std::string(key) + ": " + kNoImages);
            continue;
        }
        const About about(key);
        static std::map<std::string, std::array<std::vector<Range>, kPatchCount>> known;
        auto found = known.find(key);
        if (found == known.end()) {
            found = known.emplace(key, AllPatches(*boot, CodeKeyOf(key).c_str())).first;
        }
        for (const Patch other : others) {
            CHECK(!Overlap(found->second[other], found->second[kCheatsPatch]));
        }
        CHECK(found->second[kCheatsPatch].size() >= CHEAT_SITE_ACTIVE_UNIT);
    }
}
void AllPatchesTogether() { WithTheOtherPatches({kResolutionPatch, kIntroPatch, kExitPatch, kLzcntPatch, kReadbackPatch, kTextsPatch}); }
void AllOrNothing() {
    const char* const build = "CUSA19610-1.02";
    const std::vector<uint8_t> image = Image(build);
    const Sites sites = Locate(image.data(), image.size(), build, CHEAT_SITES_FOUND);
    for (const int site : {CHEAT_SITE_META_COUNT, CHEAT_SITE_EP_CHECK, CHEAT_SITE_CHIPS_STORY}) {
        std::vector<uint8_t> changed = image;
        changed[sites[site].offset] ^= 1;
        OnlyThose(changed, build, {site}); // the other places of the same cheat stay the game's
    }
}
void NoRoom() {
    const char* const build = "CUSA19610-1.02";
    const std::vector<uint8_t> image = Image(build);
    const Sites sites = Locate(image.data(), image.size(), build, CHEAT_SITES_FOUND);
    for (size_t room = 0; room < CHEAT_SITE_ACTIVE_UNIT; ++room) {
        Copy small(image, 0xaa);
        const int available = small.Install(build, room * guest_hook_stub_size());
        CHECK(available < CHEAT_COUNT && (room > 0) == (available > 0));
        CHECK(std::all_of(small.bytes.begin() + std::ptrdiff_t(image.size() + room * guest_hook_stub_size()), small.bytes.end(),
                          [](uint8_t byte) { return byte == 0xaa; }));
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            for (int site = 0; site < CHEAT_SITE_ACTIVE_UNIT; ++site) {
                if (cheat_sites_needed(CheatId(id)) >> site & 1) {
                    CHECK((small.bytes[sites[site].offset] == 0xe9) == !cheat_unavailable(CheatId(id)));
                }
            }
        }
        if (!room) {
            CHECK(std::equal(image.begin(), image.end(), small.bytes.begin()));
        }
    }
}
void EachOnItsOwn() {
    uint32_t needed = 0;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        CHECK(cheat_sites_needed(CheatId(id)) != 0 && cheat_sites_needed(CheatId(id)) >> CHEAT_SITE_COUNT == 0);
        needed |= cheat_sites_needed(CheatId(id));
    }
    CHECK(needed == (1u << CHEAT_SITE_COUNT) - 1); // no place is changed for nothing
    CHECK(cheat_sites_needed(CHEAT_COUNT) == ~0u && !cheat_sites_known("CUSA10602-1.02"));
    CHECK(BrokenCheats({CHEAT_SITE_TERMINAL}) == 1u << CHEAT_INFINITE_TERMINAL_HEALTH);
    CHECK(BrokenCheats({CHEAT_SITE_BRAIN_LOAD}) == 1u << CHEAT_NO_BRAIN_OVERLOAD);
}

// ---------------------------------------------------------------- integration ---

void OtherSettings(std::string_view others) {
    const Ini ini(others);
    LauncherSettings settings(ini.file);
    settings.Set(cheat_info(CHEAT_INFINITE_HEALTH)->key, "1");
    CHECK(settings.Save());
    settings.Set(cheat_info(CHEAT_INFINITE_HEALTH)->key, "0");
    CHECK(settings.Save());
    const std::string text = Read(ini.file);
    for (size_t at = 0; at < others.size();) {
        const size_t end = others.find('\n', at);
        CHECK(Has(text, others.substr(at, end - at)));
        at = end + 1;
    }
    CHECK(StoredIn(ini) == kAllOff);
}
void Diagnostics() {
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    CHECK(HasLine(lines, "  Cheats: MATCHED: every site is there once and they fit together; that they work here is not proven"));
    CHECK(Says(lines, "    Meta-Skills: expected 4, found 4, first at 0x"));
    const Files changed = EditionGame([](FeatureCode& code) { code.Put(FeatureCode::CheatAt(CHEAT_SITE_BRAIN_LOAD), "cc"); });
    const BuildSurvey survey = SurveyOf(changed);
    CHECK(Is(survey, kSurveyCheats, SurveyState::kMissing) && Because(FeatureOf(survey, kSurveyCheats), "not found: brain load"));
    CHECK(Is(survey, kSurveySkipIntro, SurveyState::kMatched) && Is(survey, kSurveyMenuButtons, SurveyState::kMatched));

    const auto line = [](const std::string& ini, const int* cheats) {
        const Ini file(ini);
        const TsrRunSettings run{"label", 1920, 1080, "native", 0, cheats, nullptr};
        return SettingsSummary(LauncherSettings(file.file), &SupportedBuilds().front(), LanguagesOf({}, &SupportedBuilds().front()), &run);
    };
    const std::string on = "cheat_infinite_health = 1\ncheat_damage_multiplier = 25\n";
    Stored effective{};
    CHECK(Has(line("", effective.data()), "Settings: Cheats off\n"));
    CHECK(Has(line(on, effective.data()), "Settings: Cheats Infinite Health On (requested, unavailable), Damage Multiplier 25x (requested, unavailable)\n"));
    effective[CHEAT_INFINITE_HEALTH] = 1;
    CHECK(Has(line(on, effective.data()), "Settings: Cheats Infinite Health On, Damage Multiplier 25x (requested, unavailable)\n"));
    CHECK(Has(line(on, nullptr), "Settings: Cheats Infinite Health On, Damage Multiplier 25x\n"));
}
constexpr char kCheatReport[] = "Settings: Cheats Infinite Health On, Damage Multiplier 25x (requested, unavailable)\n"
                                "Cheats: the code of CUSA19610-1.02 is not the verified one (damage at 0xbb42b: code differs)\n"
                                "Cheats: Damage Multiplier is unavailable\n"
                                "Cheats: 7 of 11 available, 9 hooks (executable code of CUSA19610-1.02)\n"
                                "Cheats: Infinite EP On (this session)\n";
const PrivateFacts kSomebody{{"marina.silva"}, {"THEIR-PC"}, {"C:\\Users\\marina.silva"}, {"D:\\Games\\13S"}};
// Many computers call their account "player": the word stays, the folder does not.
const PrivateFacts kCalledPlayer{{"player"}, {"THEIR-PC"}, {"C:\\Users\\player"}, {"D:\\Games\\13S"}};

void ReportText() {
    CHECK(ScrubText(kCheatReport, kSomebody) == kCheatReport); // nothing in it is private, and nothing a report needs is taken out
    CHECK(!Has(ScrubText("Settings: Cheats off in D:\\Games\\13S of marina.silva\n", kSomebody), "marina"));
    CHECK(!Has(ScrubText("Settings: Cheats off in D:\\Games\\13S of marina.silva\n", kSomebody), "D:\\Games"));
}
void PersonalDataFound() {
    const struct {
        const char *line, *secret, *kept;
        const PrivateFacts& facts;
    } lines[] = {{"Settings: Cheats off, file C:\\Users\\marina.silva\\13S\\user\\tsr.ini\n", "marina", "tsr.ini", kSomebody},
                 {"Settings: Cheats off, file C:\\Users\\player\\13S\\user\\tsr.ini\n", "\\player", "tsr.ini", kCalledPlayer},
                 {"Settings: Cheats off, file C:\\Users\\player\\13S\\user\\tsr.ini\n", "C:\\Users", "Cheats off", kSomebody},
                 {"Settings: Cheats off, file /home/marina/13S/user/tsr.ini\n", "/home/marina", "tsr.ini", kSomebody},
                 {"Cheats: Infinite EP On (this session) by marina.silva\n", "marina.silva", "Infinite EP On (this session)", kSomebody},
                 {"Cheats: Infinite EP On (this session) on THEIR-PC\n", "THEIR-PC", "Infinite EP On (this session)", kSomebody},
                 {"Cheats: write to somebody@mail.example.org\n", "somebody", "Cheats: write to", kSomebody},
                 {"Cheats: token = 0123456789abcdef\n", "0123456789abcdef", "Cheats: token", kSomebody}};
    for (const auto& line : lines) {
        const std::string scrubbed = ScrubText(line.line, line.facts);
        const About about(std::string("without ") + line.secret);
        CHECK(Has(line.line, line.secret));
        CHECK(!Has(scrubbed, line.secret));
        CHECK(Has(scrubbed, line.kept));
    }
    const Ini ini("cheat_infinite_health = 1\n");
    Write(ini.temp.path() / "user" / "savedata" / "CUSA19610" / "SAVE0" / "data.bin", "made-up save");
    const Stored effective = Just(CHEAT_INFINITE_HEALTH, 1);
    const TsrRunSettings run{"label", 1920, 1080, "native", 0, effective.data(), nullptr};
    const std::string summary =
        SettingsSummary(LauncherSettings(ini.file), &SupportedBuilds().front(), LanguagesOf({}, &SupportedBuilds().front()), &run);
    CHECK(Has(summary, "Settings: Cheats Infinite Health On\n"));
    CHECK(!Has(summary, Utf8(ini.temp.path())));
    CHECK(!Has(summary, "made-up save"));
}
void OrdinaryWordsKept() {
    for (const PrivateFacts* facts : {&kSomebody, &kCalledPlayer}) {
        for (const char* text : {"Cheats: Infinite Health protects the player's Sentinels\n", "Runtime: player 1 has the turn\n",
                                 "Runtime: what the player chose lasts until the game closes\n"}) {
            const About about(text);
            CHECK(ScrubText(text, *facts) == text);
        }
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            const std::string text = std::string("Cheats: ") + cheat_info(CheatId(id))->name + ": " + cheat_info(CheatId(id))->description + "\n";
            const About about(cheat_info(CheatId(id))->name);
            CHECK(ScrubText(text, *facts) == text);
        }
    }
}

struct FileChanges {
    std::vector<std::string> created, removed, changed;
};
FileChanges Between(const Snapshot& before, const Snapshot& after) {
    FileChanges found;
    for (const auto& [name, state] : before) {
        const auto now = after.find(name);
        if (now == after.end()) {
            found.removed.push_back(name);
        } else if (!(now->second == state)) {
            found.changed.push_back(name);
        }
    }
    for (const auto& [name, state] : after) {
        if (!before.contains(name)) {
            found.created.push_back(name);
        }
    }
    return found;
}
void FilesUntouched(const Snapshot& before, const fs::path& folder) {
    const FileChanges found = Between(before, Take(folder));
    const About about("the files of the player", [&found] {
        return "created: " + FirstOf(found.created) + "\nremoved: " + FirstOf(found.removed) + "\nchanged: " + FirstOf(found.changed);
    });
    CHECK(found.created.empty());
    CHECK(found.removed.empty());
    CHECK(found.changed.empty());
}
void NothingWritten() {
    const Ini ini("cheat_infinite_health = 1\n");
    Write(ini.temp.path() / "user" / "savedata" / "CUSA19610" / "SAVE0" / "data.bin", "made-up save");
    const Snapshot before = Take(ini.temp.path());
    Start(ini);
    Game& g = Main();
    Start(ini);
    {
        const About about("in the game", [&g] { return g.State(); });
        Together(g);
        AllOffAgain(g);
    }
    FilesUntouched(before, ini.temp.path());
}
void SaveFilesAlone() {
    const Ini ini("cheat_infinite_health = 1\n");
    const fs::path saves = ini.temp.path() / "user" / "savedata" / "CUSA19610";
    Write(saves / "SAVE0" / "data.bin", "made-up save");
    Write(saves / "SAVE1" / "data.bin", "another one");
    const Snapshot before = Take(ini.temp.path());
    Game& g = Main();
    for (const auto& [id, value] : kEverything) {
        const About about(cheat_info(id)->name);
        Start(ini);
        cheat_choose(id, value);
        Signs(g);
        cheat_choose(id, 0);
        FilesUntouched(before, ini.temp.path());
    }
    ConfirmAndLook(g);
    max_chips_dismiss();
    FilesUntouched(before, ini.temp.path());

    const auto now = [&] { return Between(before, Take(ini.temp.path())); };
    const auto names = [](const std::vector<std::string>& files, const char* part) {
        return std::any_of(files.begin(), files.end(), [&](const std::string& file) { return Has(file, part) && Has(file, "data.bin"); });
    };
    Write(saves / "SAVE1" / "data.bin", "another two");
    CHECK(names(now().changed, "SAVE1"));
    CHECK(now().created.empty() && now().removed.empty());
    Write(saves / "SAVE2" / "data.bin", "a third one");
    CHECK(names(now().created, "SAVE2") && !names(now().changed, "SAVE2"));
    fs::remove(saves / "SAVE0" / "data.bin");
    CHECK(names(now().removed, "SAVE0") && !names(now().changed, "SAVE0"));
}

// -------------------------------------------------------------- counterproofs ---
// Each breaks one thing. The rules hold before and after, and in between the ones the defect is about have to notice it.

void Proof(const char* defect, const std::function<void(Game&)>& inject, const std::function<void(const Set&)>& judge) {
    Game& g = Main();
    const About about(defect);
    Step(g.Name() + ": sound, before: " + defect);
    {
        const About before("before the defect");
        Sound(g);
    }
    Step(g.Name() + ": with the defect: " + defect);
    inject(g);
    const Set faults = Faults(g);
    std::printf("noticed %s\n", Listed(faults).c_str());
    {
        const About with("with the defect", [&faults] { return "broken: " + Listed(faults); });
        judge(faults);
    }
    Step(g.Name() + ": sound again, after: " + defect);
    g.Ready();
    const About after("after the defect was taken out");
    Sound(g);
}
// These rules and no other one.
void Breaks(const char* defect, const std::function<void(Game&)>& inject, const Set& rules) {
    Proof(defect, inject, [&rules](const Set& faults) {
        for (const std::string& rule : rules) {
            const About about(rule);
            CHECK(faults.contains(rule));
        }
        for (const std::string& rule : faults) {
            const About about(rule);
            CHECK(rules.contains(rule));
        }
    });
}
// The hooks look in the wrong place, which can break more than the rule it is about.
void Misread(const char* defect, void (*change)(CheatLayout& layout, CheatRegisters& registers), const Set& rules) {
    const auto configure = [change](Game& g, bool wrong) {
        CheatLayout layout = g.form.layout;
        CheatRegisters registers = g.Registers();
        if (wrong) {
            change(layout, registers);
        }
        g.Configure(layout, registers);
    };
    Game& g = Main();
    configure(g, false);
    {
        const About about("the places the test wrote down");
        Sound(g);
    }
    Proof(defect, [&](Game& game) { configure(game, true); }, [&rules](const Set& faults) {
        for (const std::string& rule : rules) {
            const About about(rule);
            CHECK(faults.contains(rule));
        }
    });
}
constexpr uint16_t kAlwaysZero = 0x40; // no unit of the test has anything there

// The port's handlers with one defect each. In MainForm() r12 is the damage, r14 the target.
uint64_t marked_table = 0;
bool IsMarked(uint64_t unit) {
    uint64_t table;
    std::memcpy(&table, reinterpret_cast<const void*>(unit), sizeof(table));
    return table == marked_table;
}
void GUEST_HOOK_ABI ProtectsMarked(GuestRegs* regs) {
    cheat_damage_hook(regs);
    if (cheat_value(CHEAT_INFINITE_HEALTH) && IsMarked(regs->r14)) {
        regs->r12 = 0;
    }
}
void GUEST_HOOK_ABI MultipliesReceived(GuestRegs* regs) {
    const int32_t amount = int32_t(uint32_t(regs->r12));
    cheat_damage_hook(regs);
    if (cheat_value(CHEAT_DAMAGE_MULTIPLIER) && amount > 0 && IsMarked(regs->r14)) {
        regs->r12 = uint32_t(amount * cheat_value(CHEAT_DAMAGE_MULTIPLIER));
    }
}
void GUEST_HOOK_ABI MultipliesHeals(GuestRegs* regs) {
    const int32_t amount = int32_t(uint32_t(regs->r12));
    cheat_damage_hook(regs);
    if (cheat_value(CHEAT_DAMAGE_MULTIPLIER) && amount < 0) {
        regs->r12 = uint32_t(amount * cheat_value(CHEAT_DAMAGE_MULTIPLIER));
    }
}
void GUEST_HOOK_ABI MultipliesStory(GuestRegs* regs) {
    const uint64_t amount = regs->r12;
    cheat_damage_hook(regs);
    if (cheat_value(CHEAT_DAMAGE_MULTIPLIER) && int32_t(uint32_t(amount)) > 0 && regs->r12 == amount && !IsMarked(regs->r14)) {
        regs->r12 = uint32_t(amount * uint64_t(cheat_value(CHEAT_DAMAGE_MULTIPLIER)));
    }
}
void GUEST_HOOK_ABI ProtectsWhileOff(GuestRegs* regs) {
    cheat_damage_hook(regs);
    if (InEffect() == kAllOff) {
        regs->r12 = 0;
    }
}
void GUEST_HOOK_ABI FreeForMarked(GuestRegs* regs) {
    cheat_ep_spend_hook(regs);
    if (cheat_value(CHEAT_INFINITE_EP) && IsMarked(regs->rdi)) {
        std::memcpy(regs->xmm[0], reinterpret_cast<const uint8_t*>(regs->rdi) + kLaterLayout.ep, 4);
    }
}
void GUEST_HOOK_ABI EnoughForAll(GuestRegs* regs) {
    if (cheat_value(CHEAT_INFINITE_EP)) {
        regs->rax = regs->skip = 1;
    }
}
void GUEST_HOOK_ABI MultipliesCosts(GuestRegs* regs) {
    const int64_t gain = int64_t(regs->rcx);
    cheat_chips_story_hook(regs);
    if (cheat_value(CHEAT_META_CHIPS_MULTIPLIER) && gain < 0) {
        regs->rcx = uint64_t(gain * cheat_value(CHEAT_META_CHIPS_MULTIPLIER));
    }
}
void GUEST_HOOK_ABI MultipliesWithoutEnd(GuestRegs* regs) {
    if (cheat_value(CHEAT_META_CHIPS_MULTIPLIER) && int64_t(regs->rcx) > 0) {
        regs->rcx *= uint64_t(cheat_value(CHEAT_META_CHIPS_MULTIPLIER));
    }
}
void GUEST_HOOK_ABI MostChipsEveryTime(GuestRegs* regs) {
    std::memcpy(reinterpret_cast<uint8_t*>(regs->rcx) + kLaterLayout.chips, &kMost, sizeof(kMost));
}
void GUEST_HOOK_ABI MostChipsAfterwards(GuestRegs* regs) {
    cheat_chips_total_hook(regs);
    if (max_chips_state() == MAX_CHIPS_DONE) {
        MostChipsEveryTime(regs);
    }
}
void GUEST_HOOK_ABI SpoilsR9(GuestRegs* regs) {
    cheat_damage_hook(regs);
    regs->r9 ^= 1;
}
std::function<void(Game&)> InPlaceOf(CheatSite site, GuestHookHandler installed, GuestHookHandler other, Class marked = Class::kSentinel) {
    return [=](Game& g) {
        marked_table = Unit(g.Make(marked, 0)).table();
        g.Swap(site, installed, other);
    };
}

void EnemyProtected() {
    Breaks("enemies are protected with the Sentinels", InPlaceOf(CHEAT_SITE_DAMAGE, cheat_damage_hook, ProtectsMarked, Class::kEnemy), {"enemy health"});
    Misread("an enemy is taken for a Sentinel",
            [](CheatLayout& layout, CheatRegisters&) {
                layout.is_piloted = layout.is_enemy;
                layout.side = kAlwaysZero;
            },
            {"enemy health", "health"});
}
void TerminalProtected() {
    Breaks("Infinite Health protects the terminal", InPlaceOf(CHEAT_SITE_DAMAGE, cheat_damage_hook, ProtectsMarked, Class::kTerminal),
           {"terminal without its cheat"});
    Misread("the terminal is taken for a Sentinel", [](CheatLayout& layout, CheatRegisters&) { layout.is_piloted = 0xf8; }, {"terminal without its cheat"});
}
void TerminalNotFound() {
    Misread("the way to the terminal is wrong", [](CheatLayout& layout, CheatRegisters&) { layout.terminal = kAlwaysZero; }, {"terminal health"});
    Misread("the way to the unit whose turn it is is wrong", [](CheatLayout& layout, CheatRegisters&) { layout.active_unit = kAlwaysZero; }, {"EP check"});
}
void EnemyEp() {
    Breaks("enemies spend no EP", InPlaceOf(CHEAT_SITE_EP_SPEND, cheat_ep_spend_hook, FreeForMarked, Class::kEnemy), {"enemy EP"});
    Breaks("everybody has enough EP", InPlaceOf(CHEAT_SITE_EP_CHECK, cheat_ep_check_hook, EnoughForAll), {"enemy EP check", "locked weapon"});
}
void ReceivedMultiplied() {
    Breaks("received damage is multiplied", InPlaceOf(CHEAT_SITE_DAMAGE, cheat_damage_hook, MultipliesReceived), {"received damage"});
    Breaks("what the story orders is multiplied", InPlaceOf(CHEAT_SITE_DAMAGE, cheat_damage_hook, MultipliesStory), {"story"});
    Misread("attacker and target are mixed up", [](CheatLayout&, CheatRegisters& registers) { std::swap(registers.target, registers.attacker); },
            {"damage", "health"});
}
void HealMultiplied() {
    Breaks("healing is multiplied", InPlaceOf(CHEAT_SITE_DAMAGE, cheat_damage_hook, MultipliesHeals), {"heal", "enemy heal"});
}
void CostMultiplied() {
    Breaks("costs are multiplied", InPlaceOf(CHEAT_SITE_CHIPS_STORY, cheat_chips_story_hook, MultipliesCosts), {"cost of events"});
}
void ChipsOverflow() {
    Breaks("the multiplier has no end", InPlaceOf(CHEAT_SITE_CHIPS_STORY, cheat_chips_story_hook, MultipliesWithoutEnd), {"overflow"});
}
void ActionRepeated() {
    Breaks("the most Meta-Chips with every look", InPlaceOf(CHEAT_SITE_CHIPS_TOTAL, cheat_chips_total_hook, MostChipsEveryTime),
           {"unasked Meta-Chips", "one time"});
    Breaks("the most Meta-Chips again after it was done", InPlaceOf(CHEAT_SITE_CHIPS_TOTAL, cheat_chips_total_hook, MostChipsAfterwards), {"one time"});
}
void SessionNotStored() {
    const Ini ini("cheat_infinite_health = 1\n");
    Start(ini);
    CHECK(cheat_choose(CHEAT_ONE_HIT_KILL, 1));
    CHECK(StoredIn(ini) == Just(CHEAT_INFINITE_HEALTH, 1)); // the file is the launcher's alone
    Write(ini.file, "cheat_infinite_health = 1\n" + Line(CHEAT_ONE_HIT_KILL, "1"));
    CHECK(StoredIn(ini) != Just(CHEAT_INFINITE_HEALTH, 1)); // and this would be noticed
}
void TamperedCode() {
    std::vector<uint8_t> image = Image("CUSA19610-1.02");
    const Sites sites = Locate(image.data(), image.size(), "CUSA19610-1.02", CHEAT_SITES_FOUND);
    const uint8_t jump[] = {0xe9, 0x10, 0x20, 0x30, 0x00};
    std::memcpy(image.data() + sites[CHEAT_SITE_DAMAGE].offset, jump, sizeof(jump)); // another program was there first
    OnlyThose(image, "CUSA19610-1.02", {CHEAT_SITE_DAMAGE});
}
void SpoiledRegister() {
    Game& g = Main();
    g.Uninstall();
    const Trace original = g.Everything(false);
    g.Ready();
    Same(original, g.Everything(false));
    g.Swap(CHEAT_SITE_DAMAGE, cheat_damage_hook, SpoilsR9);
    const std::map<std::string, std::string> different = Differences(original, g.Everything(false));
    CHECK(different.size() == 1 && different.contains("r9"));
    g.Ready();
    g.Damage(g.Enemy().address(), g.Sentinel().address(), 800000);
    const Unit enemy = g.Enemy(), sentinel = g.Sentinel();
    g.EmptySave();
    const auto gain = [&] { return g.Traced([&] { g.StoryChips(1000, 250); }); };
    const Trace clean = gain();
    g.Damage(enemy.address(), sentinel.address(), 800000); // leaves something in the save
    const std::map<std::string, std::string> leftover = Differences(clean, gain());
    CHECK(leftover.size() == 1 && leftover.contains("damage shown"));
}
void WrongBuild() {
    for (const Form& image : kForms) {
        for (const Form& named : kForms) {
            const About about(std::string(image.build) + " started as " + named.build);
            const std::vector<uint8_t> bytes = Image(image.build);
            Locate(bytes.data(), bytes.size(), named.build, &image == &named ? CHEAT_SITES_FOUND : CHEAT_SITES_MISMATCH);
        }
    }
    UnknownExecutable();
}
void WrongSave() {
    Game& g = Main();
    Cheat();
    g.chips() = 100;
    CHECK(max_chips_request());
    max_chips_dismiss(); // the menu closed before the game took it
    g.chips() = 200;     // another save is loaded
    CHECK(g.ShownChips() == 20 && g.chips() == 200);
}
void OffLost() {
    Breaks("a hook that is off still protects", InPlaceOf(CHEAT_SITE_DAMAGE, cheat_damage_hook, ProtectsWhileOff),
           {"off: received damage", "off: damage"});
    LikeTheOriginal(Main());
}
void WeaponUnlocked() {
    // Read from where the last hit's damage is, a battle without Meta-Skills seems to have some.
    Misread("a battle without Meta-Skills gets some", [](CheatLayout& layout, CheatRegisters&) { layout.meta_uses_most = 0xbc; }, {"locked Meta-Skills"});
    UnavailableWeapon(Main());
}

// ------------------------------------------------------------- the made-up game itself ---

constexpr void (*kProofs[])() = {EnemyProtected, TerminalProtected, TerminalNotFound, EnemyEp,        ReceivedMultiplied, HealMultiplied,
                                 CostMultiplied, ChipsOverflow,     ActionRepeated,   SpoiledRegister, OffLost,            WeaponUnlocked};

std::vector<uint8_t> WholeImage(Game& g) { return {g.image(), g.image() + g.size() + cheat_sites_stub_bytes()}; }
void AsAfterAStart(Game& g, const std::vector<uint8_t>& image) {
    CHECK(g.HooksAreHere());
    CHECK(InEffect() == kAllOff);
    CHECK(max_chips_state() == MAX_CHIPS_IDLE);
    CHECK(WholeImage(g) == image);
}
void CleanBeforeEachProof() {
    Game& g = Main();
    const std::vector<uint8_t> image = WholeImage(g);
    const std::pair<const char*, std::function<void()>> leftovers[] = {
        {"no battle", [&] { g.NoBattle(); }},
        {"a unit that is gone",
         [&] {
             const Unit gone = g.Sentinel();
             g.Turn(&gone);
             g.Defend(&gone);
         }},
        {"the hooks on an image that is gone",
         [] {
             Copy copy(Image("CUSA19610-1.02"));
             copy.Install("CUSA19610-1.02");
         }},
        {"no hooks", [&] { g.Uninstall(); }},
        {"another idea of the game",
         [&] {
             CheatLayout layout = g.form.layout;
             layout.side = kAlwaysZero;
             g.Configure(layout, g.Registers());
         }},
        {"another handler", [&] { g.Swap(CHEAT_SITE_DAMAGE, cheat_damage_hook, ProtectsWhileOff); }},
        {"every cheat on", [] { Cheat(kEverything); }},
        {"a request for Meta-Chips", [] { max_chips_request(); }},
        {"a save with everything in it",
         [&] {
             g.chips() = kMost;
             g.BrainLoad(5000, 90);
             g.Experience(1200, 90000);
         }},
        {"a run on another build", [&] { InstallAs(g, "CUSA99999-1.00"); }}};
    for (const auto& [name, leave] : leftovers) {
        const About about(name);
        Step(name);
        leave();
        AsAfterAStart(Main(), image);
        CHECK(g.chips() == 0);
        Sound(g);
    }
}
void CleanAfterEachProof() {
    Game& g = Main();
    const std::vector<uint8_t> image = WholeImage(g);
    for (size_t i = 0; i < 2 * std::size(kProofs); ++i) { // forwards, then backwards
        const size_t proof = i < std::size(kProofs) ? i : 2 * std::size(kProofs) - 1 - i;
        const About about("counterproof " + std::to_string(proof + 1));
        kProofs[proof]();
        CHECK(g.Ready().HooksAreHere());
        AsAfterAStart(g, image);
    }
}
void AnyOrder() {
    Game g(MainForm());
    const auto run = [&g](const char* order, size_t i) {
        const About about(std::string(order) + ": " + kBehaviour[i].first, [&g] { return g.State(); });
        kBehaviour[i].second(g);
    };
    g.Ready();
    for (size_t i = 0; i < std::size(kBehaviour); ++i) { // nothing is cleaned in between
        run("one after the other", i);
    }
    for (size_t i = std::size(kBehaviour); i-- > 0;) {
        run("backwards, twice each", i);
        run("backwards, twice each", i);
    }
    for (size_t i = 0; i < std::size(kBehaviour); i += 7) {
        Game alone(MainForm());
        alone.Ready();
        const About about(std::string("alone: ") + kBehaviour[i].first, [&alone] { return alone.State(); });
        kBehaviour[i].second(alone);
    }
}
void TerminalWithoutHistory() {
    for (const Form& form : kForms) {
        const About about(form.build);
        Game game(form); // without Ready()
        CHECK(game.Install() == CHEAT_COUNT);
        TerminalOnItsOwn(game);
        game.Uninstall();
        CHECK(game.Install() == CHEAT_COUNT);
        TerminalOnItsOwn(game);
    }
}
void GoneWithItsHooks() {
    Game& g = Main();
    {
        Game gone(MainForm());
        CHECK(gone.Install() == CHEAT_COUNT);
        CHECK(gone.HooksAreHere() && !g.HooksAreHere());
        TerminalOnItsOwn(gone);
    }
    CHECK(hooked_image == nullptr);
    Sound(Main());
    {
        const Game idle(MainForm()); // one that has no hooks takes none away
    }
    CHECK(g.HooksAreHere());
    {
        Copy copy(Image("CUSA19610-1.02"));
        CHECK(copy.Install("CUSA19610-1.02") == CHEAT_COUNT);
        CHECK(hooked_image == copy.bytes.data());
    }
    CHECK(hooked_image == nullptr);
    Sound(Main());
}
void AddressUsedAgain() {
    std::set<const uint8_t*> before;
    int again = 0;
    for (int i = 0; i < 12; ++i) {
        Game game(FormOf(i % 2 ? "CUSA19610-1.02" : "CUSA10602-1.04"));
        again += !before.insert(game.image()).second;
        CHECK(hooked_image == nullptr || hooked_image != game.image());
        CHECK(!game.HooksAreHere());
        Sound(game.Ready());
    }
    std::printf("images at an address used before: %d of 12\n", again);
}
void OffLostAgain() {
    for (int round = 0; round < 3; ++round) {
        const About about("round " + std::to_string(round + 1));
        AllOrNothing();
        CHECK(hooked_image == nullptr);
        OffLost();
        OffLost();
    }
}
void ImagesComeAndGo() {
    Main().Uninstall();
    CHECK(hooked_image == nullptr);
    for (const Form& form : kForms) {
        const About about(form.build);
        Step(std::string(form.build) + ": image made, hooked, left and freed");
        Game first(form), second(form);
        const std::vector<uint8_t> original = WholeImage(first);
        CHECK(!first.HooksAreHere());
        CHECK(first.Install() == CHEAT_COUNT);
        CHECK(first.HooksAreHere());
        CHECK(second.Install() == CHEAT_COUNT);
        CHECK(second.HooksAreHere() && !first.HooksAreHere());
        Sound(first.Ready());
        CHECK(first.HooksAreHere() && !second.HooksAreHere());
        first.Uninstall();
        CHECK(hooked_image == nullptr);
        CHECK(std::equal(original.begin(), original.begin() + std::ptrdiff_t(first.size()), first.image()));
    }
    CHECK(hooked_image == nullptr);
}
void AskingChangesNothing() {
    Game& g = Main();
    Cheat({{CHEAT_INFINITE_HEALTH, 1}, {CHEAT_DAMAGE_MULTIPLIER, 10}});
    const Unit sentinel = g.Sentinel(), enemy = g.Enemy(), terminal = g.Terminal();
    g.Turn(&sentinel);
    g.Defend(&terminal);
    g.chips() = 770;
    CHECK(max_chips_request());
    CHECK(g.Damage(enemy.address(), sentinel.address(), 7) == 70);
    const std::vector<uint8_t> image = WholeImage(g);
    const std::vector<uint64_t> unit = enemy.bytes();
    const Stored cheats = InEffect();
    const std::string first = g.State(), second = g.State();
    CHECK(first == second);
    for (const char* part : {"CUSA19610-1.02", "Infinite Health On", "Damage Multiplier 10x", "Max Meta-Chips waiting", "7 by Sentinel (side 0",
                             "on enemy (side 1", "came out as 70", "damage in r12", "terminal terminal (side 0", "turn of Sentinel (side 0"}) {
        const About about(std::string("tells: ") + part);
        CHECK(Has(first, part));
    }
    CHECK(WholeImage(g) == image);
    CHECK(enemy.bytes() == unit);
    CHECK(InEffect() == cheats);
    CHECK(max_chips_state() == MAX_CHIPS_WAITING);
    CHECK(g.chips() == 770);
    CHECK(g.HooksAreHere());
    CHECK(g.Damage(enemy.address(), sentinel.address(), 7) == 70);
    CHECK(g.Enough(1, 2));
}

GuestRegs witnessed;
uint64_t witnessed_frame = 0;
void GUEST_HOOK_ABI Witness(GuestRegs* regs) { // volatile: it must use no vector register itself
    const volatile uint8_t* from = reinterpret_cast<const volatile uint8_t*>(regs);
    volatile uint8_t* to = reinterpret_cast<volatile uint8_t*>(&witnessed);
    for (size_t i = 0; i < sizeof(witnessed); ++i) {
        to[i] = from[i];
    }
    witnessed_frame = reinterpret_cast<uint64_t>(__builtin_frame_address(0));
    regs->skip = 1;
}
void SameOnBothSystems() {
    constexpr uint16_t kPlaces[] = {offsetof(GuestRegs, rax), offsetof(GuestRegs, rbx), offsetof(GuestRegs, rcx), offsetof(GuestRegs, rdx),
                                    offsetof(GuestRegs, rsi), offsetof(GuestRegs, rdi), offsetof(GuestRegs, rbp), offsetof(GuestRegs, r8),
                                    offsetof(GuestRegs, r9),  offsetof(GuestRegs, r10), offsetof(GuestRegs, r11), offsetof(GuestRegs, r12),
                                    offsetof(GuestRegs, r13), offsetof(GuestRegs, r14), offsetof(GuestRegs, r15), offsetof(GuestRegs, rflags)};
    static_assert(std::size(kPlaces) == std::size(kRegisters));
    constexpr GuestHookHandler kHandlers[] = {cheat_damage_hook,       cheat_ep_spend_hook,     cheat_ep_check_hook,    cheat_weapon_wait_hook,
                                              cheat_brain_load_hook,   cheat_experience_hook,   cheat_chips_battle_hook, cheat_chips_battle_hook,
                                              cheat_chips_story_hook,  cheat_chips_total_hook,  cheat_meta_spend_hook,  cheat_meta_spend_hook,
                                              cheat_meta_ready_hook,   cheat_meta_count_hook};
    static_assert(std::size(kHandlers) == CHEAT_SITE_ACTIVE_UNIT);
    GuestState given;
    std::memset(&given, 0, sizeof(given));
    for (size_t i = 0; i < std::size(kRegisters); ++i) {
        given.*kRegisters[i].second = 0x0101010101010101 * (i + 1);
    }
    given.rflags = 0xad7;
    for (int n = 0; n < 16; ++n) {
        for (int b = 0; b < 16; ++b) {
            given.xmm[n][b] = uint8_t(16 * n + b);
        }
    }
    Game& g = Main();
    for (int site = 0; site < CHEAT_SITE_ACTIVE_UNIT; ++site) {
        const About about(cheat_site_name(CheatSite(site)));
        Step(g.Name() + ": a witness at " + cheat_site_name(CheatSite(site)));
        g.Swap(CheatSite(site), kHandlers[site], Witness);
        std::memset(&witnessed, 0, sizeof(witnessed));
        const GuestState left = g.Through(CheatSite(site), given);
        for (size_t i = 0; i < std::size(kRegisters); ++i) {
            const About reg(kRegisters[i].first);
            uint64_t seen;
            std::memcpy(&seen, reinterpret_cast<const uint8_t*>(&witnessed) + kPlaces[i], 8);
            CHECK(seen == given.*kRegisters[i].second);
        }
        CHECK(std::memcmp(witnessed.xmm, given.xmm, sizeof(witnessed.xmm)) == 0);
        CHECK(witnessed.skip == 0);
        CHECK(witnessed_frame % 16 == 0); // the stack as the calling convention wants it
        SameOneByOne({{"", given, given}}, {{"", given, left}});
    }
    g.Ready();
}
void FixtureNotPrepared() {
    Game& g = Main();
    const std::vector<uint8_t> image = WholeImage(g);
    const auto refused = [](const std::string& boot, const char* why) {
        try {
            const Game game(MainForm(), &boot);
        } catch (const BadFixture& problem) {
            return Has(problem.what(), why);
        }
        return false;
    };
    std::string boot(112 + 0x10000, '\0');
    SetValue<uint64_t>(boot, 8, 0x10000);
    CHECK(refused(boot, "its code is not the verified one"));
    CHECK(refused(boot.substr(0, 4096), "its boot image is not whole"));
    SetValue<uint64_t>(boot, 8, uint64_t(1) << 47); // more than a process can have
    CHECK(refused(boot, "no memory for its image"));
    AsAfterAStart(g, image);
    Sound(g);
}
void NothingAfterTheEnd() {
    Game& g = Main();
    const Unit enemy = g.Enemy(), sentinel = g.Sentinel(1000, 5.0f);
    const auto runs = [&] {
        try {
            g.Damage(enemy.address(), sentinel.address(), 5);
        } catch (const StaleHooks&) {
            return false;
        }
        return true;
    };
    CHECK(runs());
    {
        Copy copy(Image("CUSA19610-1.02"));
        copy.Install("CUSA19610-1.02");
        CHECK(!runs());
    }
    CHECK(!runs());
    // Called directly, with every cheat on, the handlers find no game to look at.
    Cheat(kEverything);
    CHECK(hooked_image == nullptr);
    GuestRegs regs;
    std::memset(&regs, 0, sizeof(regs));
    cheat_ep_check_hook(&regs);
    CHECK(regs.skip == 0 && regs.rax == 0);
    regs.rdi = sentinel.address();
    cheat_ep_spend_hook(&regs);
    cheat_weapon_wait_hook(&regs);
    CHECK(std::all_of(regs.xmm[0], regs.xmm[0] + 16, [](uint8_t byte) { return byte == 0; }));
    Main();
    CHECK(runs());
}
void MissingImage() {
    const TempFolder temp;
    const fs::path images = temp.path();
    CHECK(!RealBoot(images, "CUSA19610-1.00")); // no folder
    Write(images / "CUSA19610-1.00" / "boot.bin", "");
    CHECK(!RealBoot(images, "CUSA19610-1.00"));
    Write(images / "CUSA19610-1.00" / "boot.bin", std::string(4096, 'x'));
    CHECK(!RealBoot(images, "CUSA19610-1.00"));
    for (const auto& [key, seen] : real_builds) {
        CHECK(RealBoot(RealImages(), key).has_value());
    }
    std::printf("builds whose real code ran: %zu of %zu\n", real_builds.size(), std::size(kBuildKeys));
}

constexpr Scenario kScenarios[] = {
    {1, "every cheat off by default", OffByDefault},
    {2, "no settings file", NoFile},
    {3, "settings file from before the cheats", OldFile},
    {4, "damaged settings file", InvalidFile},
    {5, "persistence", Persistence},
    {6, "Reset to defaults", ResetToDefaults},
    {7, "values out of range", OutOfRange},
    {8, "invalid multipliers", WrongMultipliers},
    {9, "started without the launcher", WithoutLauncher},
    {10, "state after a restart", Restart},
    {11, "Infinite Health off", OnMain<NormalDamage>},
    {12, "Infinite Health on", OnMain<NoDamage>},
    {13, "fatal damage", OnMain<FatalDamage>},
    {14, "partial damage", OnMain<PartialDamage>},
    {15, "most HP", OnMain<MostHealth>},
    {16, "healing", OnMain<Healing>},
    {17, "repair", OnMain<Repair>},
    {18, "enemies not protected", OnMain<EnemiesGetNoHealth>},
    {19, "terminal on its own", OnMain<TerminalOnItsOwn>},
    {20, "unknown units", OnMain<UnknownUnits>},
    {21, "destroyed units", OnMain<Destroyed>},
    {22, "turned off in a battle", OnMain<OffInBattle>},
    {23, "another Sentinel", OnMain<OtherSentinel>},
    {24, "battle started again", OnMain<BattleAgain>},
    {25, "kills the story orders", OnMain<StoryKills>},
    {26, "Infinite EP off", OnMain<NormalEp>},
    {27, "Infinite EP on", OnMain<FreeEp>},
    {28, "not enough EP", OnMain<NotEnoughEp>},
    {29, "most EP", OnMain<MostEp>},
    {30, "EP recovers", OnMain<EpRecovers>},
    {31, "weapon that is not there", OnMain<UnavailableWeapon>},
    {32, "weapon that is there", OnMain<ValidWeapon>},
    {33, "enemies pay EP", OnMain<EnemiesGetNoEp>},
    {34, "EP switched in a battle", OnMain<EpInBattle>},
    {35, "EP of another unit", OnMain<EpOfAnotherUnit>},
    {36, "the game's most Meta-Chips", OnMain<MostChips>},
    {37, "applied once", OnMain<OnceOnly>},
    {38, "confirmed", OnMain<Confirmed>},
    {39, "cancelled", OnMain<Cancelled>},
    {40, "no save loaded", OnMain<NoSave>},
    {41, "already the most", OnMain<AlreadyMost>},
    {42, "too many Meta-Chips", OnMain<TooMany>},
    {43, "less than none", OnMain<TooFew>},
    {44, "spending", OnMain<Spending>},
    {45, "gains with the multiplier off", OnMain<NormalGain>},
    {46, "gains multiplied", OnMain<MultipliedGain>},
    {47, "costs not multiplied", OnMain<CostsAsTheyAre>},
    {48, "a reward given once", OnMain<RewardOnce>},
    {49, "another save", OnMain<OtherSave>},
    {50, "nothing by itself at the start", OnMain<NothingAtStart>},
    {51, "Infinite Terminal Health alone", OnMain<TerminalAlone>},
    {52, "terminal with the cheat off", OnMain<TerminalOff>},
    {53, "No Brain Overload", OnMain<Overload>},
    {54, "pilots who have to rest", OnMain<StillResting>},
    {55, "Instant Weapon Cooldown", OnMain<WeaponWait>},
    {56, "other waits", OnMain<OtherWaits>},
    {57, "Meta-Skill uses", OnMain<MetaSkills>},
    {58, "Meta-Skill gauge", OnMain<MetaGauge>},
    {59, "Damage Multiplier", OnMain<MoreDamage>},
    {60, "damage received", OnMain<ReceivedDamage>},
    {61, "healing not multiplied", OnMain<Healing>},
    {62, "Experience Multiplier", OnMain<MoreExperience>},
    {63, "level limit", OnMain<MostExperience>},
    {64, "One Hit Kill", OnMain<OneHit>},
    {65, "One Hit Kill before Damage Multiplier", OnMain<KillBeforeMultiplier>},
    {66, "all cheats together", OnMain<Together>},
    {67, "each on and off by itself", OnMain<OneByOne>},
    {68, "all off again", OnMain<AllOffAgain>},
    {69, "allies", OnMain<Allies>},
    {70, "enemies", OnMain<Enemies>},
    {71, "neither side", OnMain<Neutral>},
    {72, "destroyed", OnMain<Destroyed>},
    {73, "null pointers", OnMain<Null>},
    {74, "broken units", OnMain<Broken>},
    {75, "no battle", OnMain<NoBattle>},
    {76, "another battle", OnMain<BattleChanges>},
    {77, "back to the title", OnMain<Title>},
    {78, "a save is loaded", OnMain<LoadedSave>},
    {79, "another save slot", OnMain<OtherSave>},
    {80, "old state dropped", OnMain<OldStateDropped>},
    {81, "outside the image", OnMain<Broken>},
    {82, "extreme values", OnMain<Extremes>},
    {83, "negative values", OnMain<Negative>},
    {84, "the game's number types", OnMain<NumericTypes>},
    {85, "menu and game at the same time", OnMain<TwoThreads>},
    {86, "CUSA19610 1.00", [] { SupportedBuild("CUSA19610-1.00"); }},
    {87, "CUSA19610 1.01", [] { SupportedBuild("CUSA19610-1.01"); }},
    {88, "CUSA19610 1.02", [] { SupportedBuild("CUSA19610-1.02"); }},
    {89, "CUSA19620 1.00", [] { SupportedBuild("CUSA19620-1.00"); }},
    {90, "CUSA19620 1.01", [] { SupportedBuild("CUSA19620-1.01"); }},
    {91, "CUSA10602 1.00", [] { SupportedBuild("CUSA10602-1.00"); }},
    {92, "CUSA10602 1.03", [] { SupportedBuild("CUSA10602-1.03"); }},
    {93, "CUSA10602 1.04", [] { SupportedBuild("CUSA10602-1.04"); }},
    {94, "CUSA18093 VERSION 01.01", [] { SupportedBuild("CUSA18093-1.00"); }},
    {95, "other packaging of CUSA19620", AlternateEurope},
    {96, "equivalent executables", EquivalentExecutable},
    {97, "unknown executable", UnknownExecutable},
    {98, "CUSA18093 VERSION 01.02 not supported", AsiaVersion102},
    {99, "signatures found", ValidSignature},
    {100, "signature absent", AbsentSignature},
    {101, "signature there twice", DuplicatedSignature},
    {102, "signature changed", ChangedSignature},
    {103, "image cut off", CutImage},
    {104, "signature in another place", ElsewhereInTheImage},
    {105, "links out of the image", LinksOutside},
    {106, "instruction partly changed", PartlyChangedInstruction},
    {107, "the cheats' places apart", NoCommonBytes},
    {108, "apart from the port's other patches", AllPatchesTogether},
    {109, "all places of a cheat or none", AllOrNothing},
    {110, "nothing half written without room", NoRoom},
    {111, "registers", OnMain<OnlyTheValue>},
    {112, "flags", OnMain<LikeTheOriginal>},
    {113, "each cheat available by itself", EachOnItsOwn},
    {114, "off is the original game", OnMain<LikeTheOriginal>},
    {141, "Skip Intro", [] { WithTheOtherPatches({kIntroPatch}); }},
    {142, "Exit Game", [] { WithTheOtherPatches({kExitPatch}); }},
    {143, "Render Resolution", [] { WithTheOtherPatches({kResolutionPatch}); }},
    {144, "save thumbnails", [] { WithTheOtherPatches({kReadbackPatch}); }},
    {145, "mods", [] { OtherSettings("enabled_mods = second, first\nskip_intro = 1\n"); }},
    {146, "Russian translation", [] { OtherSettings("enabled_mods = russian\ntext_language = russian\ncontroller_icons = xbox\n"); }},
    {147, "Brazilian Portuguese", [] { OtherSettings("enabled_mods = pt-br\ntext_language = pt-br\njapanese_menu_buttons = 1\n"); }},
    {148, "diagnosis of a build", Diagnostics},
    {149, "Bug Report", ReportText},
    {150, "no file written", NothingWritten},
    {151, "counterproof: enemy protected", EnemyProtected},
    {152, "counterproof: terminal protected", TerminalProtected},
    {153, "counterproof: free EP for enemies", EnemyEp},
    {154, "counterproof: received damage multiplied", ReceivedMultiplied},
    {155, "counterproof: healing multiplied", HealMultiplied},
    {156, "counterproof: cost multiplied", CostMultiplied},
    {157, "counterproof: Meta-Chips overflow", ChipsOverflow},
    {158, "counterproof: action repeated", ActionRepeated},
    {159, "counterproof: session change stored", SessionNotStored},
    {160, "counterproof: tampered code", TamperedCode},
    {161, "counterproof: signature there twice", DuplicatedSignature},
    {162, "counterproof: wrong build", WrongBuild},
    {163, "counterproof: pointer from before a load", OnMain<OldStateDropped>},
    {164, "counterproof: wrong save", WrongSave},
    {165, "counterproof: half a cheat", AllOrNothing},
    {166, "counterproof: off is not the original", OffLost},
    {167, "counterproof: weapon or Meta-Skill unlocked", WeaponUnlocked},
    {168, "counterproof: invalid settings used", [] { InvalidFile(); OutOfRange(); WrongMultipliers(); }},
    {170, "counterproof: no real image is no success", MissingImage},
    {171, "terminal protected on its own from the first moment", TerminalWithoutHistory},
    {172, "terminal protected on its own after Infinite Health", OnMain<TerminalAfterHealth>},
    {173, "another terminal in the same session", OnMain<TerminalChanges>},
    {174, "source and target of a hit exchanged", OnMain<SourceAndTarget>},
    {175, "the four enemy classes of every build", EnemyClassesOfEveryBuild},
    {176, "made-up images behave as the real code", MadeUpLikeReal},
    {177, "each register kept by itself", OnMain<EachRegister>},
    {178, "Meta-Skill signatures each by itself", MetaSkillSignatures},
    {179, "no place changed when one of the group is missing", GroupNeedsEveryPlace},
    {180, "personal data found in a Bug Report", PersonalDataFound},
    {181, "the word player kept in ordinary text", OrdinaryWordsKept},
    {182, "save files checked by themselves", SaveFilesAlone},
    {183, "clean state before each counterproof", CleanBeforeEachProof},
    {184, "clean state after each counterproof", CleanAfterEachProof},
    {185, "a made-up game that ends with its hooks in place", GoneWithItsHooks},
    {186, "an address used again by another image", AddressUsedAgain},
    {187, "scenario 166 again and again", OffLostAgain},
    {188, "test images made and freed", ImagesComeAndGo},
    {192, "diagnosis that changes nothing", AskingChangesNothing},
    {193, "the same registers and stack on Windows and Linux", SameOnBothSystems},
    {194, "a made-up game that cannot be prepared", FixtureNotPrepared},
    {195, "nothing used after its image is gone", NothingAfterTheEnd},
    {196, "every behaviour alone, in any order and repeated", AnyOrder},
    {197, "both health cheats on everything that can be hit", OnMain<HealthMatrix>},
    {198, "every attacker on every target", OnMain<EveryHitAsPromised>},
    {199, "counterproof: the terminal or the turn not found", TerminalNotFound},
    {201, "the menu and the loader change a cheat at once", MenuAndLoaderAtOnce},
    {200, "counterproof: a register spoiled, or a leftover in the save", SpoiledRegister},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("cheats", argc, argv); }
