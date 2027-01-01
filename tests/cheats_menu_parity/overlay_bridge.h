// The program's own overlay without a window: the tests send it events and present frames, and read what it gave the
// renderer. overlay_backends.cpp is built with the video core's flags; this header needs none of them.
#pragma once

#include <SDL3/SDL_events.h>

#include <string>
#include <vector>

struct ImDrawData;

namespace parity {

void Start();
// Whether the overlay took the event, so that the game does not get it.
bool Send(const SDL_Event& event);
// One presented frame: what the overlay gave the renderer, or nullptr when it drew nothing.
const ImDrawData* Present(int width, int height);
void Dialog(bool shown); // the game's text entry
void Loading(bool shown);
void SaveList(const std::string& title, const std::vector<std::string>& items); // until Escape
void DisplayScale(float scale);
void CoverOutside(float kept); // the game asks, while it makes a picture
void PictureShown();           // after each Present of a game picture
bool CapturesInput();

} // namespace parity
