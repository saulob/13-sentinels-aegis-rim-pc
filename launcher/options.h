// What the Display page offers and how it labels it.
#pragma once

#include <string>
#include <vector>

#include "tsr_aspect.h"
#include "tsr_displays.h"
#include "tsr_keys.h"
#include "tsr_resolution.h"
#include "trg/settings.h"

namespace tsr {

struct WindowSize {
    int width = 0;
    int height = 0;
    bool operator==(const WindowSize&) const = default;
};

// In pixels. The game's own picture is 1920 x 1080.
inline constexpr int kWindowHeights[] = {720, 900, 1080, 1440, 1800, 2160};
inline constexpr WindowSize kGamePictureSize{1920, 1080};

std::vector<WindowSize> WindowSizes();
// The same for a shape of tsr_aspects (tsr_aspect.h); Automatic takes the display's own.
std::vector<WindowSize> WindowSizes(int aspect, const Display* display);

// The size a window gets when the shape changes: about as high as it was, among those that fit the display.
WindowSize WindowSizeFor(int aspect, const Display* display, WindowSize current);

// The size the settings name, and the picture's shape for it (TsrAspectKind). A borderless window covers the display.
WindowSize SavedWindowSize(const trg::SettingsStore& settings);
TsrAspectKind PictureKind(const trg::SettingsStore& settings, const Display* display);

enum class PageId { kPlay, kDisplay, kGraphics, kGameplay, kCheats, kControls, kMods, kTrophies, kBugReport, kAbout };

inline constexpr PageId kPageOrder[] = {PageId::kPlay,     PageId::kDisplay, PageId::kGraphics,  PageId::kGameplay,
                                        PageId::kCheats,   PageId::kControls, PageId::kMods,     PageId::kTrophies,
                                        PageId::kBugReport, PageId::kAbout};

const char* PageName(PageId page);

// The window a requested size becomes on this display: unchanged when it fits, else shrunk to fit, keeping its shape.
WindowSize FitGameWindow(WindowSize requested, const Display& display);

// Whether the size fits the display, so the game window is not larger than the screen.
bool WindowSizeFits(WindowSize size, const Display& display);

// "Native (1080p) — 1920 × 1080".
std::string ResolutionLabel(const TsrResolution& resolution);

// "1920 × 1080", with a note on the game's own picture size.
std::string WindowSizeLabel(WindowSize size);

// "Display 2 (primary)   2560 × 1440   Name". Monitor settings are 1-based.
std::string MonitorLabel(int monitor, const std::vector<Display>& displays);

// The Controls page's bindings, stored one key name per action in the settings (tsr_keys.h).
// "Space", "Left Shift", "Enter", "F10".
std::string KeyDisplayName(int scancode);
// The saved key of an action; the default when the setting is missing or names no usable key.
int SavedKey(const trg::SettingsStore& settings, TsrKeyAction action);
void SetKey(trg::SettingsStore& settings, TsrKeyAction action, int scancode);
// Puts every keyboard control and port hotkey back to its default and nothing else.
void ResetKeys(trg::SettingsStore& settings);

} // namespace tsr
