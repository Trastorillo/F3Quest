// Un hilo que espera y hace un encargo cada vez: para repartir en dos un trabajo de cada fotograma sin crear un hilo en cada uno.
#pragma once
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace f3x {

class SideTask {
public:
    SideTask() = default;
    ~SideTask() {
        if (!thread_.joinable()) return;
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        thread_.join();
    }
    SideTask(const SideTask&) = delete;
    SideTask& operator=(const SideTask&) = delete;

    // Encarga job. Lo que use tiene que seguir vivo hasta wait()
    void run(std::function<void()> job) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            job_ = std::move(job);
            busy_ = true;
            if (!thread_.joinable()) thread_ = std::thread([this] { loop(); });
        }
        cv_.notify_all();
    }
    void wait() {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait(lk, [this] { return !busy_; });
    }

private:
    void loop() {
        std::unique_lock<std::mutex> lk(mu_);
        for (;;) {
            cv_.wait(lk, [this] { return stop_ || busy_; });
            if (stop_) return;
            lk.unlock();
            job_();
            lk.lock();
            busy_ = false;
            cv_.notify_all();
        }
    }

    std::mutex mu_;
    std::condition_variable cv_;
    std::thread thread_;
    std::function<void()> job_;
    bool busy_ = false, stop_ = false;
};

}  // namespace f3x
