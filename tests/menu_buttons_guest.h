/* The pad and system services of the port as the guest calls them, on made-up controllers, a made-up keyboard and a clock
 * the test moves. */
#ifndef TSR_TESTS_MENU_BUTTONS_GUEST_H
#define TSR_TESTS_MENU_BUTTONS_GUEST_H

#include <stdint.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int connected;
    uint16_t vendor, product;
    uint8_t buttons[32]; /* by SDL_GamepadButton */
    int16_t axes[6];     /* by SDL_GamepadAxis */
    uint8_t fingers;     /* on its touchpad, a bit for each */
} GuestPad;

extern GuestPad guest_pads[4];
extern bool guest_keys[512]; /* by SDL_Scancode */
extern uint64_t guest_clock_us;

/* A new run: no controller, no key down, the pad opened by the game, and these mappings (TSR_PAD_MAP and TSR_KEY_MAP values). */
void guest_pad_start(const char *settings_file, const char *pad_map, const char *key_map);
/* The buttons the game reads for player 1. */
uint32_t guest_pad_read(void);
/* All the game reads for player 1. */
typedef struct {
    uint32_t buttons;
    uint8_t sticks[4], l2, r2, touches;
} GuestInput;
GuestInput guest_pad_read_all(void);

/* What an import of the game ("NID#library") or a service name resolves to; NULL when the services lack it. */
void *guest_service(const char *name);

#ifdef __cplusplus
}
#endif

#endif
