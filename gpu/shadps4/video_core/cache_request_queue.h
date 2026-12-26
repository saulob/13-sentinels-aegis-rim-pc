// SPDX-License-Identifier: GPL-2.0-or-later
// tsr: the queue behind the pipeline cache's IO thread.

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <utility>

namespace Storage {

class RequestQueue {
public:
    using Task = std::function<void()>;

    void Open() {
        std::scoped_lock lock{mutex};
        closed = false;
    }

    /// False once the queue is closed; the task is then not kept.
    bool Submit(Task task) {
        {
            std::scoped_lock lock{mutex};
            if (closed) {
                return false;
            }
            tasks.push_back(std::move(task));
        }
        cv.notify_one();
        return true;
    }

    /// The worker loop; ends once closed and empty, or past the time Close gave. Returns how many
    /// tasks were left undone.
    std::size_t Run() {
        for (;;) {
            Task task;
            {
                std::unique_lock lock{mutex};
                cv.wait(lock, [this] { return closed || !tasks.empty(); });
                if (closed && (tasks.empty() || Clock::now() >= deadline)) {
                    const std::size_t undone = tasks.size();
                    tasks.clear();
                    return undone;
                }
                task = std::move(tasks.front());
                tasks.pop_front();
                running = true;
            }
            task();
            std::scoped_lock lock{mutex};
            running = false;
        }
    }

    /// Queued tasks and the one being run.
    std::size_t Pending() {
        std::scoped_lock lock{mutex};
        return tasks.size() + (running ? 1 : 0);
    }

    /// No more tasks are accepted; the worker finishes the queued ones for at most `drain`.
    void Close(std::chrono::milliseconds drain) {
        {
            std::scoped_lock lock{mutex};
            closed = true;
            deadline = Clock::now() + drain;
        }
        cv.notify_all();
    }

private:
    using Clock = std::chrono::steady_clock;

    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Task> tasks;
    Clock::time_point deadline{};
    bool closed{true};
    bool running{};
};

} // namespace Storage
