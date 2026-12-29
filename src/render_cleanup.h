#pragma once

#include <chrono>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

namespace overlay {

// Keep allocation failures from escaping the game's render hook. The caller
// must discard partially populated caches before another frame uses them.
template<class Draw, class Reset>
bool try_draw(Draw draw, Reset reset) noexcept {
    try {
        draw();
        return true;
    } catch (...) {
        reset();
        return false;
    }
}

// DFHack keeps a copy of each render callback until it clears the entire batch.
// Only the owner thread queues work and waits. The render thread drops tickets.
class Cleanup {
    std::shared_ptr<int> ticket = std::make_shared<int>(0);
    std::mutex hooks;
    std::atomic<uint64_t> generation{0};

public:
    // Keep counting outstanding callbacks across reloads. Only hook removal
    // must finish before restart returns; never hold this lock while waiting.
    void restart() {
        std::lock_guard<std::mutex> lock(hooks);
        ++generation;
    }

    uint64_t current() const { return generation.load(); }

    template<class Remove>
    void remove_if_current(uint64_t id, Remove remove) {
        std::lock_guard<std::mutex> lock(hooks);
        if (id == current())
            remove();
    }

    template<class Queue, class Release>
    void enqueue(Queue queue, Release release) {
        queue([keep = ticket, release] { release(); });
    }

    bool drained() const { return ticket.use_count() == 1; }

    bool wait(std::chrono::milliseconds limit) const {
        const auto until = std::chrono::steady_clock::now() + limit;
        while (!drained()) {
            if (std::chrono::steady_clock::now() >= until)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }
};

} // namespace overlay
