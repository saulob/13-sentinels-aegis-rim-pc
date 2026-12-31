// The program's own overlay without a window: the tests send it events and present frames, and read what it gave the
// renderer. overlay_backends.cpp is built with the video core's flags; this header needs none of them.
#pragma once

#include <SDL3/SDL_events.h>

struct ImDrawData;

namespace parity {

void Start();
// Whether the overlay took the event, so that the game does not get it.
bool Send(const SDL_Event& event);
// One presented frame: what the overlay gave the renderer, or nullptr when it drew nothing.
const ImDrawData* Present(int width, int height);
void Dialog(bool shown); // the game's text entry
void Loading(bool shown);
void DisplayScale(float scale);
bool CapturesInput();

} // namespace parity
