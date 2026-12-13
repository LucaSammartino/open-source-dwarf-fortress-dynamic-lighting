// df-lighting: runs compose jobs on a thread of their own. Plain C++.
//
// There is room for one waiting job and one finished snapshot; newer ones
// replace older ones, so nothing ever queues up. Only the owner thread calls the
// public functions. Destroying the worker joins the thread.
#pragma once

#include "compose.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace compose {

class Worker {
public:
    struct Result {
        std::uint64_t epoch = 0;
        std::uint64_t input_revision = 0;
        std::shared_ptr<Snapshot> snapshot; // null on composition failure
        double compose_ms = 0;
    };

    Worker() : thread([this] { loop(); }) {}

    ~Worker() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        wake.notify_one();
        thread.join();
    }

    Worker(const Worker &) = delete;
    Worker &operator=(const Worker &) = delete;

    // Replaces a job that has not been started. Returns the new job's number.
    std::uint64_t submit(Job job) {
        std::uint64_t number;
        {
            std::lock_guard<std::mutex> lock(mutex);
            pending = std::move(job);
            number = ++submitted;
        }
        wake.notify_one();
        return number;
    }

    // Waits until that job, or a later one, is done. False on timeout.
    bool wait(std::uint64_t number, std::chrono::milliseconds limit) {
        std::unique_lock<std::mutex> lock(mutex);
        return done.wait_for(lock, limit, [&] { return completed >= number; });
    }

    // The newest finished snapshot not yet taken.
    std::optional<Result> take() {
        std::lock_guard<std::mutex> lock(mutex);
        std::optional<Result> out = std::move(result);
        result.reset();
        return out;
    }

private:
    void loop() {
        Cache cache;
        std::unique_lock<std::mutex> lock(mutex);
        while (true) {
            wake.wait(lock, [&] { return stopping || pending; });
            if (stopping)
                return;
            Job job = std::move(*pending);
            pending.reset();
            const std::uint64_t number = submitted;
            lock.unlock();
            Result finished{job.epoch, job.input_revision, nullptr};
            const auto start = std::chrono::steady_clock::now();
            try {
                finished.snapshot = run(job, cache);
            } catch (...) { // out of memory: skip this one, and trust no cache
                cache = {};
            }
            finished.compose_ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            lock.lock();
            result = std::move(finished);
            completed = number;
            done.notify_all();
        }
    }

    std::mutex mutex;
    std::condition_variable wake, done;
    std::optional<Job> pending;
    std::optional<Result> result;
    std::uint64_t submitted = 0, completed = 0;
    bool stopping = false;
    std::thread thread; // last: it uses the members above
};

} // namespace compose
