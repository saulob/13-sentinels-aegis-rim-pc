#include <cstdint>

#include "tsr_options_input.h"
#include "tsrgpu.h"

// The port's side of the pad service: the menus alone hold the input here, no dialog of the game.
extern "C" {
int tsrgpu_text_input_begin(const char*, const char*) { return 0; }
int tsrgpu_text_input_poll(char*, uint64_t) { return 0; }
int tsrgpu_choice_begin(const char*, const char* const*, const char* const*, int, int) { return 0; }
int tsrgpu_choice_poll(void) { return -2; }
void tsrgpu_choice_set_input(uint32_t (*)(void)) {}
void tsrgpu_dialog_set_bindings(uint32_t (*)(int), uint32_t (*)(int)) {}
int tsrgpu_overlay_captures_input(void) { return TsrOptionsInput::Open(); }
uint32_t tsrgpu_overlay_captures(void) { return TsrOptionsInput::Openings(); }
}
