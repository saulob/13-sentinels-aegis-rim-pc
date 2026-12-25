/* What the cheats do at their sites (cheat_sites.h) on the game's own threads. Off, or for anything that is not
 * recognized, a hook leaves the game's values as they are. */
#ifndef TSR_CHEAT_HOOKS_H
#define TSR_CHEAT_HOOKS_H

#include <stddef.h>
#include <stdint.h>

#include "guest_hook.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The most damage a hit shows and the most Meta-Chips a save holds, which counts them in tenths. */
#define CHEAT_DAMAGE_LIMIT 9999999
#define CHEAT_CHIPS_LIMIT INT64_C(9999999990)

/* Byte offsets in the game's objects; `is_` ones are places in a unit's table of virtual functions. */
typedef struct {
    uint16_t side, health, ep;
    uint16_t is_piloted, is_enemy;
    uint16_t battle, terminals, terminal;    /* game object -> battle -> terminals -> terminal */
    uint16_t commands, active_unit;          /* game object -> commands -> unit whose turn it is */
    uint16_t meta_uses, meta_uses_most;
    uint32_t chips;
} CheatLayout;

/* Where the game's code keeps its values at the sites: offsets in GuestRegs, or of locals behind rbp. */
typedef struct {
    uint16_t damage, target;
    uint16_t attacker;     /* 0: in attacker_local */
    int16_t attacker_local;
    int16_t scripted_local; /* byte: a kill the game itself orders */
    uint16_t experience;
} CheatRegisters;

typedef struct {
    const CheatLayout *layout;
    const CheatRegisters *registers;
    const uint8_t *image;
    uint64_t size;
    const uint8_t *terminal_root, *active_root; /* where the game keeps the pointer to its game object */
} CheatGame;

void cheat_hooks_configure(const CheatGame *game);

void GUEST_HOOK_ABI cheat_damage_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_ep_spend_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_ep_check_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_weapon_wait_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_brain_load_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_experience_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_chips_battle_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_chips_story_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_chips_total_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_meta_spend_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_meta_ready_hook(GuestRegs *regs);
void GUEST_HOOK_ABI cheat_meta_count_hook(GuestRegs *regs);

#ifdef __cplusplus
}
#endif

#endif
