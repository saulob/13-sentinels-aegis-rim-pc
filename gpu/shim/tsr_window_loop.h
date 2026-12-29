// The game window's thread from the first event to the end of the process. There is no way back to the launcher from here:
// however the window is closed, the whole process ends, once.
#pragma once

namespace TsrWindowLoop {

/// What happens when the window is closed, in this order. `exit` does not return in the game.
struct Ending {
    void (*wait)();
    void (*closed)();
    void (*finish_log)();
    void (*exit)(int code);
};

template <typename Window> void Run(Window& window, const Ending& ending) {
    while (window.PollEvents()) {
        ending.wait();
    }
    ending.closed();
    ending.finish_log();
    ending.exit(0);
}

} // namespace TsrWindowLoop
