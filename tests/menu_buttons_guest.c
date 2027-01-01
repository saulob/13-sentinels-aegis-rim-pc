#define _GNU_SOURCE
#include <pthread.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <SDL3/SDL.h>
#include "tsr_sdl_compat.h"

#include "menu_buttons_guest.h"

GuestPad guest_pads[4];
bool guest_keys[512];
uint64_t guest_clock_us = 1000000;

static GuestPad *opened(SDL_Gamepad *gamepad) { return (GuestPad *)(void *)gamepad; }
static SDL_JoystickID *fake_gamepads(int *count) {
    SDL_JoystickID *ids = SDL_malloc(5 * sizeof(*ids));
    *count = 0;
    for (int i = 0; ids && i < 4; ++i) if (guest_pads[i].connected) ids[(*count)++] = (SDL_JoystickID)(i + 1);
    if (ids) ids[*count] = 0;
    return ids;
}
static SDL_Gamepad *fake_open(SDL_JoystickID id) { return (SDL_Gamepad *)(void *)&guest_pads[id - 1]; }
static void fake_close(SDL_Gamepad *gamepad) { (void)gamepad; }
static bool fake_connected(SDL_Gamepad *gamepad) { return opened(gamepad)->connected; }
static SDL_JoystickID fake_id(SDL_Gamepad *gamepad) { return (SDL_JoystickID)(opened(gamepad) - guest_pads + 1); }
static uint16_t fake_vendor(SDL_Gamepad *gamepad) { return opened(gamepad)->vendor; }
static uint16_t fake_product(SDL_Gamepad *gamepad) { return opened(gamepad)->product; }
static const char *fake_name(SDL_Gamepad *gamepad) { (void)gamepad; return "made-up controller"; }
static bool fake_button(SDL_Gamepad *gamepad, SDL_GamepadButton button) { return opened(gamepad)->connected && opened(gamepad)->buttons[button]; }
static int16_t fake_axis(SDL_Gamepad *gamepad, SDL_GamepadAxis axis) { return opened(gamepad)->connected ? opened(gamepad)->axes[axis] : 0; }
static int fake_touchpads(SDL_Gamepad *gamepad) { return opened(gamepad)->fingers != 0; }
static int fake_fingers(SDL_Gamepad *gamepad, int touchpad) { (void)gamepad; (void)touchpad; return 2; }
static bool fake_finger(SDL_Gamepad *gamepad, int touchpad, int finger, bool *down, float *x, float *y, float *pressure) {
    (void)touchpad; (void)pressure;
    *down = opened(gamepad)->fingers >> finger & 1;
    *x = *y = 0.5f;
    return true;
}
static const bool *fake_keyboard(int *count) { (void)count; return guest_keys; }
static SDL_InitFlags fake_was_init(SDL_InitFlags flags) { return flags; }
static int fake_clock(int id, struct timespec *t) {
    (void)id;
    t->tv_sec = (time_t)(guest_clock_us / 1000000);
    t->tv_nsec = (long)(guest_clock_us % 1000000 * 1000);
    return 0;
}

#define SDL_GetGamepads fake_gamepads
#define SDL_OpenGamepad fake_open
#define SDL_CloseGamepad fake_close
#define SDL_GamepadConnected fake_connected
#define SDL_GetGamepadID fake_id
#define SDL_GetGamepadVendor fake_vendor
#define SDL_GetGamepadProduct fake_product
#define SDL_GetGamepadName fake_name
#define SDL_GetGamepadButton fake_button
#define SDL_GetGamepadAxis fake_axis
#define SDL_GetNumGamepadTouchpads fake_touchpads
#define SDL_GetNumGamepadTouchpadFingers fake_fingers
#define SDL_GetGamepadTouchpadFinger fake_finger
#define SDL_GetKeyboardState fake_keyboard
#define SDL_WasInit fake_was_init
#define clock_gettime fake_clock
#ifndef TSR_RUNTIME_PAD
#define TSR_RUNTIME_PAD "../src/runtime_pad.c"
#endif
#include TSR_RUNTIME_PAD

static const struct { const char *nid, *symbol; } import_names[] = {
#include "import_names.inc"
};
uintptr_t runtime_lookup(const RuntimeExport *table, size_t count, const char *name) {
    for (size_t i = 0; strchr(name, '#') && i < sizeof(import_names) / sizeof(*import_names); ++i)
        if (!strcmp(name, import_names[i].nid)) { name = import_names[i].symbol; break; }
    for (size_t i = 0; i < count; ++i) if (!strcmp(name, table[i].name)) return (uintptr_t)table[i].function;
    return 0;
}

void *guest_service(const char *name) { return (void *)runtime_services_resolve(name); }

void guest_pad_start(const char *settings_file, const char *pad_spec, const char *key_spec) {
    static ButtonMap default_pad_map;
    static bool saved;
    if (!saved) default_pad_map = pad_map;
    saved = true;
    memset(guest_pads, 0, sizeof(guest_pads));
    memset(guest_keys, 0, sizeof(guest_keys));
    memset(slots, 0, sizeof(slots));
    memset(hidden_keys, 0, sizeof(hidden_keys));
    guest_clock_us += 1000000;
    runtime_pad_set_settings(settings_file);
    load_button_maps();
    pad_map = default_pad_map;
    load_key_map();
    apply_button_map(&pad_map, pad_spec, false);
    apply_button_map(&key_map, key_spec, true);
    pad_init();
    pad_open(1, 0, 0, NULL);
}

GuestInput guest_pad_read_all(void) {
    PadData data;
    guest_clock_us += 16000;
    if (pad_read_state(1, &data)) return (GuestInput){0};
    return (GuestInput){data.buttons, {data.left_x, data.left_y, data.right_x, data.right_y}, data.l2, data.r2, data.touch_count};
}
uint32_t guest_pad_read(void) { return guest_pad_read_all().buttons; }

/* Services the pad and the dialogs do not need here. */
int runtime_savedata_param(int32_t user, const char *dir, void *param) { (void)user; (void)dir; (void)param; return 1; }
int runtime_savedata_icon(int32_t user, const char *dir, char *out, size_t size) { (void)user; (void)dir; (void)out; (void)size; return 1; }
int runtime_file_translate(const char *guest, char *out, size_t size) { (void)guest; (void)out; (void)size; return -1; }
int64_t runtime_file_open(const char *path, int flags, int mode) { (void)path; (void)flags; (void)mode; return -1; }
int64_t runtime_file_close(int fd) { (void)fd; return -1; }
int64_t runtime_file_read(int fd, void *buffer, uint64_t size) { (void)fd; (void)buffer; (void)size; return -1; }
void runtime_log_mark_clean_exit(void) {}
void runtime_log_finalize(void) {}
int tsrgpu_latency_trace_enabled(void) { return 0; }
uint64_t tsrgpu_latency_press_ns(void) { return 0; }
