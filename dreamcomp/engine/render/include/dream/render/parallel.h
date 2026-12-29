#pragma once
// parallel_for (dreamcomp): the pieces of one job spread over a few threads that stay around. The
// caller works too and returns when all are done; several callers may run at once. Pieces must not
// touch each other's results. Used by the frame blend, which has less than a vblank for a scene.

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace dream::render {

class Workers {
public:
    static Workers& get() {
        static Workers w;
        return w;
    }
    // f(piece) for every piece in [0, pieces).
    void run(std::size_t pieces, const std::function<void(std::size_t)>& f) {
        if (pieces < 2 || threads_.empty()) {
            for (std::size_t i = 0; i < pieces; ++i) f(i);
            return;
        }
        // Held by every thread that looks at it: a late one may wake up after run() has returned,
        // and then finds no piece left and never touches f.
        const auto job = std::make_shared<Job>();
        job->f = &f;
        job->pieces = pieces;
        {
            std::lock_guard lock(m_);
            jobs_.push_back(job);
        }
        cv_.notify_all();
        work(*job);
        std::unique_lock lock(job->m);
        job->cv.wait(lock, [&] { return job->done.load() == job->pieces; });
    }

private:
    struct Job {
        const std::function<void(std::size_t)>* f = nullptr;
        std::size_t pieces = 0;
        std::atomic<std::size_t> next{0}, done{0};
        std::mutex m;
        std::condition_variable cv;
    };
    Workers() {
        const unsigned cores = std::thread::hardware_concurrency();
        const unsigned n = cores > 3 ? std::min(6u, cores / 2 - 1) : 0;
        for (unsigned i = 0; i < n; ++i) threads_.emplace_back([this] { loop(); });
    }
    ~Workers() {
        {
            std::lock_guard lock(m_);
            quit_ = true;
        }
        cv_.notify_all();
        for (std::thread& t : threads_) t.join();
    }
    static void work(Job& job) {
        for (;;) {
            const std::size_t i = job.next.fetch_add(1);
            if (i >= job.pieces)
                return;
            (*job.f)(i);
            if (job.done.fetch_add(1) + 1 == job.pieces) {
                std::lock_guard lock(job.m);
                job.cv.notify_all();
            }
        }
    }
    void loop() {
        std::unique_lock lock(m_);
        for (;;) {
            cv_.wait(lock, [this] { return quit_ || !jobs_.empty(); });
            if (quit_)
                return;
            const std::shared_ptr<Job> job = jobs_.front();
            if (job->next.load() >= job->pieces) {
                jobs_.pop_front();
                continue;
            }
            lock.unlock();
            work(*job);
            lock.lock();
            if (!jobs_.empty() && jobs_.front() == job)
                jobs_.pop_front();
        }
    }
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<std::shared_ptr<Job>> jobs_;
    bool quit_ = false;
    std::vector<std::thread> threads_;
};

// f(from, to) for pieces of [0, count), at least `grain` long.
template <class F>
void parallel_for(std::size_t count, std::size_t grain, F&& f) {
    const std::size_t pieces = std::clamp<std::size_t>(count / std::max<std::size_t>(grain, 1), 1, 32);
    Workers::get().run(pieces, [&](std::size_t i) { f(count * i / pieces, count * (i + 1) / pieces); });
}

}  // namespace dream::render
