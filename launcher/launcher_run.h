// The launcher with what it takes from the system replaceable, for headless tests. tsr_launcher_run replaces nothing.
#pragma once

#include <chrono>
#include <functional>
#include <memory>

#include "game_files.h"
#include "gpu_probe_process.h"
#include "graphics_probe.h"
#include "tsr_launcher.h"

struct SDL_Renderer;
struct SDL_Window;

namespace trg {
class Launcher;
class SettingsStore;
} // namespace trg

namespace tsr {

struct LauncherSeams {
    std::function<GameCheck(const GamePaths&)> check_game;      // none: CheckGameFiles
    std::function<std::unique_ptr<ProbeProcess>()> spawn_probe; // none: this program again
    std::chrono::milliseconds probe_timeout = kProbeTimeout;
    std::function<SDL_Renderer*(SDL_Window*, const char* name)> create_renderer; // none: SDL
    // After each shown frame; no launcher in the window that only says why the game cannot start.
    std::function<void(trg::Launcher*, trg::SettingsStore&)> frame_shown;
};

TsrLauncherResult RunLauncher(const TsrLauncherConfig& config, const LauncherSeams& seams);

} // namespace tsr
