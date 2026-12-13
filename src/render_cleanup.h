#pragma once

#include <chrono>
#include <memory>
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

public:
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
