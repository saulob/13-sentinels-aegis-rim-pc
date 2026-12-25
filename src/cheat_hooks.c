/* Built with -mgeneral-regs-only (CMakeLists.txt): the stubs save xmm0-7 alone, and the game keeps values in the others. */
#include "cheat_hooks.h"

#include "cheats.h"

typedef uint8_t __attribute__((may_alias)) Byte;
typedef int32_t __attribute__((may_alias)) Int;
typedef uint32_t __attribute__((may_alias)) Word;
typedef int64_t __attribute__((may_alias)) Long;
typedef uint64_t __attribute__((may_alias)) Pointer;
#define AT(type, address) (*(type *)(uintptr_t)(address))

enum { PLAYER_SIDE = 0, ENEMY_SIDE = 1 };

static CheatGame game;

void cheat_hooks_configure(const CheatGame *running) { game = *running; }

static uint64_t *saved(GuestRegs *regs, uint16_t offset) { return (uint64_t *)(void *)((uint8_t *)regs + offset); }

static int in_image(uint64_t address, uint64_t length) {
    const uint64_t offset = address - (uint64_t)(uintptr_t)game.image;
    return offset < game.size && game.size - offset >= length;
}

/* The unit classes tell what they are by virtual functions that only return true or false. */
static int unit_is(uint64_t unit, uint16_t question) {
    if (!unit || unit % 8) return 0;
    const uint64_t table = AT(const Pointer, unit);
    if (!in_image(table, question + 8u) || table % 8) return 0;
    const uint64_t answer = AT(const Pointer, table + question);
    return in_image(answer, 3) && AT(const Byte, answer) == 0xb0 && AT(const Byte, answer + 1) == 1 &&
           AT(const Byte, answer + 2) == 0xc3; /* mov al, 1; ret */
}

static int is_player_sentinel(uint64_t unit) {
    return unit_is(unit, game.layout->is_piloted) && AT(const Int, unit + game.layout->side) == PLAYER_SIDE;
}

static int is_enemy(uint64_t unit) {
    return unit_is(unit, game.layout->is_enemy) && AT(const Int, unit + game.layout->side) == ENEMY_SIDE;
}

static int fights_for_player(uint64_t unit) {
    return unit && unit % 8 == 0 && in_image(AT(const Pointer, unit), 8) &&
           AT(const Int, unit + game.layout->side) == PLAYER_SIDE;
}

static uint64_t follow(const uint8_t *root, const uint16_t *path, int steps) {
    uint64_t object = root ? AT(const Pointer, root) : 0;
    for (int i = 0; object && i < steps; ++i) object = AT(const Pointer, object + path[i]);
    return object;
}

static uint64_t terminal(void) {
    const uint16_t path[] = {game.layout->battle, game.layout->terminals, game.layout->terminal};
    return follow(game.terminal_root, path, 3);
}

static uint64_t active_unit(void) {
    const uint16_t path[] = {game.layout->commands, game.layout->active_unit};
    return follow(game.active_root, path, 2);
}

static int64_t multiplied(int64_t amount, int factor, int64_t limit) {
    if (!factor || amount <= 0 || amount >= limit) return amount;
    return amount > limit / factor ? limit : amount * factor;
}

void GUEST_HOOK_ABI cheat_damage_hook(GuestRegs *regs) {
    const int health = cheat_value(CHEAT_INFINITE_HEALTH), terminal_health = cheat_value(CHEAT_INFINITE_TERMINAL_HEALTH);
    const int kill = cheat_value(CHEAT_ONE_HIT_KILL), factor = cheat_value(CHEAT_DAMAGE_MULTIPLIER);
    if (!health && !terminal_health && !kill && !factor) return;
    const CheatRegisters *at = game.registers;
    uint64_t *const damage = saved(regs, at->damage);
    const int32_t amount = (int32_t)*damage;
    if (amount <= 0 || AT(const Byte, regs->rbp + (uint64_t)(int64_t)at->scripted_local)) return;

    const uint64_t target = *saved(regs, at->target);
    if (health && is_player_sentinel(target)) {
        *damage = 0;
    } else if (terminal_health && target && target == terminal()) {
        *damage = 0;
    } else if ((kill || factor) && is_enemy(target)) {
        const uint64_t attacker =
            at->attacker ? *saved(regs, at->attacker) : AT(const Pointer, regs->rbp + (uint64_t)(int64_t)at->attacker_local);
        if (!fights_for_player(attacker)) return;
        const int32_t left = AT(const Int, target + game.layout->health);
        const int32_t dealt = kill ? (left > amount ? left : amount) : (int32_t)multiplied(amount, factor, CHEAT_DAMAGE_LIMIT);
        *damage = (uint32_t)dealt;
    }
}

/* xmm0 is the EP the unit is left with. */
void GUEST_HOOK_ABI cheat_ep_spend_hook(GuestRegs *regs) {
    if (cheat_value(CHEAT_INFINITE_EP) && is_player_sentinel(regs->rdi))
        AT(Word, regs->xmm[0]) = AT(const Word, regs->rdi + game.layout->ep);
}

void GUEST_HOOK_ABI cheat_ep_check_hook(GuestRegs *regs) {
    if (!cheat_value(CHEAT_INFINITE_EP) || !is_player_sentinel(active_unit())) return;
    regs->rax = 1;
    regs->skip = 1;
}

/* xmm0 is the wait the weapon adds. */
void GUEST_HOOK_ABI cheat_weapon_wait_hook(GuestRegs *regs) {
    if (cheat_value(CHEAT_INSTANT_WEAPON_COOLDOWN) && is_player_sentinel(regs->rdi)) AT(Word, regs->xmm[0]) = 0;
}

void GUEST_HOOK_ABI cheat_brain_load_hook(GuestRegs *regs) {
    if (cheat_value(CHEAT_NO_BRAIN_OVERLOAD) && (int32_t)regs->rbx > 0) regs->rbx = 0;
}

void GUEST_HOOK_ABI cheat_experience_hook(GuestRegs *regs) {
    uint64_t *const gain = saved(regs, game.registers->experience);
    const int factor = cheat_value(CHEAT_EXPERIENCE_MULTIPLIER);
    if (factor) *gain = (uint32_t)multiplied((int32_t)*gain, factor, INT32_MAX);
}

static uint64_t more_chips(uint64_t gain) {
    return (uint64_t)multiplied((int64_t)gain, cheat_value(CHEAT_META_CHIPS_MULTIPLIER), CHEAT_CHIPS_LIMIT);
}

void GUEST_HOOK_ABI cheat_chips_battle_hook(GuestRegs *regs) { regs->rbx = more_chips(regs->rbx); }
void GUEST_HOOK_ABI cheat_chips_story_hook(GuestRegs *regs) { regs->rcx = more_chips(regs->rcx); }

/* rcx is the object the game keeps its save's values in; the code that follows reads the Meta-Chips from it. */
void GUEST_HOOK_ABI cheat_chips_total_hook(GuestRegs *regs) {
    if (max_chips_state() != MAX_CHIPS_WAITING || !max_chips_claim()) return;
    Long *const chips = &AT(Long, regs->rcx + game.layout->chips);
    if (*chips < 0 || *chips > CHEAT_CHIPS_LIMIT) {
        max_chips_finish(MAX_CHIPS_REFUSED);
    } else if (*chips == CHEAT_CHIPS_LIMIT) {
        max_chips_finish(MAX_CHIPS_ALREADY);
    } else {
        *chips = CHEAT_CHIPS_LIMIT;
        max_chips_finish(MAX_CHIPS_DONE);
    }
}

/* The call that takes a use, or the one that empties the gauge. */
void GUEST_HOOK_ABI cheat_meta_spend_hook(GuestRegs *regs) {
    if (cheat_value(CHEAT_INFINITE_META_SKILLS)) regs->skip = 1;
}

void GUEST_HOOK_ABI cheat_meta_ready_hook(GuestRegs *regs) {
    if (!cheat_value(CHEAT_INFINITE_META_SKILLS)) return;
    regs->rax = 1;
    regs->skip = 1;
}

/* A battle that allows no Meta-Skills has no most uses either, and stays without them. */
void GUEST_HOOK_ABI cheat_meta_count_hook(GuestRegs *regs) {
    if (!cheat_value(CHEAT_INFINITE_META_SKILLS) || AT(const Int, regs->rdi + game.layout->meta_uses) > 0 ||
        AT(const Int, regs->rdi + game.layout->meta_uses_most) <= 0)
        return;
    regs->rax = 1;
    regs->skip = 1;
}
