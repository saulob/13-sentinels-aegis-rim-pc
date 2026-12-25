#include "cheats.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#define VALUES(list) list, (int)(sizeof(list) / sizeof(*list))

static const int kSwitch[] = {0, 1};
static const int kDamage[] = {0, 2, 4, 10, 25, 50, 100};
static const int kGains[] = {0, 2, 5, 10, 25, 100};

static const CheatInfo kCheats[] = {
    {CHEAT_INFINITE_HEALTH, "cheat_infinite_health", "Infinite Health",
     "Your Sentinels take no damage. The terminal has its own cheat.", CHEAT_COMBAT, CHEAT_SWITCH, VALUES(kSwitch), 0},
    {CHEAT_INFINITE_EP, "cheat_infinite_ep", "Infinite EP",
     "Your Sentinels spend no EP and can use any weapon they have, even without enough EP for it.", CHEAT_COMBAT,
     CHEAT_SWITCH, VALUES(kSwitch), 0},
    {CHEAT_INFINITE_TERMINAL_HEALTH, "cheat_infinite_terminal_health", "Infinite Terminal Health",
     "The terminal you defend takes no damage. Time limits and other goals stay as they are.", CHEAT_COMBAT, CHEAT_SWITCH,
     VALUES(kSwitch), 0},
    {CHEAT_INSTANT_WEAPON_COOLDOWN, "cheat_instant_weapon_cooldown", "Instant Weapon Cooldown",
     "Your Sentinels can act again right after using a weapon. Moving and defending take their usual time.", CHEAT_COMBAT,
     CHEAT_SWITCH, VALUES(kSwitch), 0},
    {CHEAT_DAMAGE_MULTIPLIER, "cheat_damage_multiplier", "Damage Multiplier",
     "Multiplies the damage your side does to enemies, up to 9,999,999 a hit.", CHEAT_COMBAT, CHEAT_MULTIPLIER,
     VALUES(kDamage), 0},
    {CHEAT_ONE_HIT_KILL, "cheat_one_hit_kill", "One Hit Kill",
     "Every hit of your side destroys the enemy, except where the story keeps it alive. Used instead of Damage Multiplier "
     "when both are on.",
     CHEAT_COMBAT, CHEAT_SWITCH, VALUES(kSwitch), 0},
    {CHEAT_NO_BRAIN_OVERLOAD, "cheat_no_brain_overload", "No Brain Overload",
     "Battles put no more strain on your pilots' brains. A pilot who is already overloaded still has to rest.", CHEAT_PILOTS,
     CHEAT_SWITCH, VALUES(kSwitch), 0},
    {CHEAT_EXPERIENCE_MULTIPLIER, "cheat_experience_multiplier", "Experience Multiplier",
     "Multiplies the experience pilots earn in battle.", CHEAT_PILOTS, CHEAT_MULTIPLIER, VALUES(kGains), 1},
    {CHEAT_INFINITE_META_SKILLS, "cheat_infinite_meta_skills", "Infinite Meta-Skills",
     "Use the Meta-Skills you have as often as you like, without filling the gauge again.", CHEAT_RESOURCES, CHEAT_SWITCH,
     VALUES(kSwitch), 0},
    {CHEAT_META_CHIPS_MULTIPLIER, "cheat_meta_chips_multiplier", "Meta-Chips Multiplier",
     "Multiplies the Meta-Chips you earn. What things cost does not change.", CHEAT_RESOURCES, CHEAT_MULTIPLIER,
     VALUES(kGains), 1},
    {CHEAT_MAX_META_CHIPS, NULL, "Max Meta-Chips", "Gives you 999,999,999 Meta-Chips, the most the game allows.",
     CHEAT_RESOURCES, CHEAT_ACTION, NULL, 0, 1},
};
_Static_assert(sizeof(kCheats) / sizeof(*kCheats) == CHEAT_COUNT, "one entry for each cheat");

static const char kNotStarted[] = "The game is still starting.";

static struct {
    atomic_int chosen, effective;
    _Atomic(const char *) reason;
} state[CHEAT_COUNT];
static atomic_int started, max_chips;

static int known(CheatId id) { return (unsigned)id < CHEAT_COUNT; }

const CheatInfo *cheat_info(CheatId id) { return known(id) ? &kCheats[id] : NULL; }

const char *cheat_category_name(CheatCategory category) {
    static const char *const kNames[CHEAT_CATEGORY_COUNT] = {"Combat", "Pilots", "Resources"};
    return (unsigned)category < CHEAT_CATEGORY_COUNT ? kNames[category] : "";
}

static int offers(CheatId id, int value) {
    for (int i = 0; known(id) && i < kCheats[id].value_count; ++i) {
        if (kCheats[id].values[i] == value) return 1;
    }
    return 0;
}

const char *cheat_value_name(CheatId id, int value) {
    static const struct {
        int value;
        const char *name;
    } kFactors[] = {{2, "2x"}, {4, "4x"}, {5, "5x"}, {10, "10x"}, {25, "25x"}, {50, "50x"}, {100, "100x"}};
    if (!value || !offers(id, value)) return "Off";
    if (kCheats[id].kind == CHEAT_SWITCH) return "On";
    for (size_t i = 0; i < sizeof(kFactors) / sizeof(*kFactors); ++i) {
        if (kFactors[i].value == value) return kFactors[i].name;
    }
    return "On";
}

int cheat_parse(CheatId id, const char *text) {
    if (!known(id) || !text || *text < '0' || *text > '9') return 0;
    char *end;
    const long value = strtol(text, &end, 10);
    return !*end && value <= 1000 && offers(id, (int)value) ? (int)value : 0;
}

static void publish(CheatId id) {
    atomic_store(&state[id].effective, cheat_unavailable(id) ? 0 : atomic_load(&state[id].chosen));
}

void cheats_start(const int stored[CHEAT_COUNT]) {
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const int value = stored && offers((CheatId)id, stored[id]) ? stored[id] : 0;
        atomic_store(&state[id].chosen, value);
        cheat_set_unavailable((CheatId)id, kNotStarted);
    }
    atomic_store(&max_chips, MAX_CHIPS_IDLE);
    atomic_store(&started, 1);
}

void cheat_set_unavailable(CheatId id, const char *reason) {
    if (!known(id)) return;
    atomic_store(&state[id].reason, reason);
    publish(id);
}

const char *cheat_unavailable(CheatId id) {
    return known(id) && atomic_load(&started) ? atomic_load(&state[id].reason) : kNotStarted;
}

int cheat_value(CheatId id) { return atomic_load_explicit(&state[id].effective, memory_order_relaxed); }

int cheat_choose(CheatId id, int value) {
    if (cheat_unavailable(id) || !offers(id, value) || atomic_load(&state[id].chosen) == value) return 0;
    atomic_store(&state[id].chosen, value);
    publish(id);
    printf("Cheats: %s %s (this session)\n", kCheats[id].name, cheat_value_name(id, value));
    return 1;
}

MaxChipsState max_chips_state(void) { return (MaxChipsState)atomic_load_explicit(&max_chips, memory_order_relaxed); }

static int advance(MaxChipsState from, MaxChipsState to) {
    int expected = from;
    return atomic_compare_exchange_strong(&max_chips, &expected, to);
}

int max_chips_request(void) {
    return !cheat_unavailable(CHEAT_MAX_META_CHIPS) && advance(MAX_CHIPS_IDLE, MAX_CHIPS_WAITING);
}

void max_chips_dismiss(void) {
    const MaxChipsState now = max_chips_state();
    if (now != MAX_CHIPS_RUNNING) advance(now, MAX_CHIPS_IDLE);
}

int max_chips_claim(void) { return advance(MAX_CHIPS_WAITING, MAX_CHIPS_RUNNING); }

void max_chips_finish(MaxChipsState result) { advance(MAX_CHIPS_RUNNING, result); }
