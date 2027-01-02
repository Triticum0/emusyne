// The render thread's jobs are numbered from 1 in the order they are given, and by their owner too (xenos_host_renderer): nothing the
// thread does for itself first may take a number. By a stand-in whose start is slow, and by the Xenos renderer itself.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

#include "render/render_worker.h"
#include "render/vk_context.h"
#include "render/xenos_renderer_vk.h"

namespace {
int failed = 0;
void check(bool right, const char *what) {
    if (!right) ++failed;
    std::printf("%s %s\n", right ? "ok" : "FAILED:", what);
}

struct slow_start {
    std::atomic<bool> ready{};
    size_t queued_behind{};
    u64 made{};
    void wait_own() {
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        ready = true;
    }
    bool busy() { return false; }
    void complete(bool) {}
    void complete_within(u64) {}
    u64 submissions_made() { return made; }
    u64 submissions_completed() { return made; }
    void teardown() {}
};
struct slow_worker : render_worker<slow_start> {
    slow_worker() : render_worker(8) {}
    void start() { launch("slow start"); }
    ~slow_worker() { stop(); }
};

// Jobs given to a worker just started: each one's number, and each waited for, the first and the newest too.
template<typename Worker>
bool numbered_from_one(Worker &worker, u64 jobs) {
    std::vector<u64> ran;
    bool right = true;
    for (u64 n = 1; n <= jobs; ++n) right &= worker.run([&ran, n](auto &) { ran.push_back(n); }) == n;
    worker.wait_for(1);
    right &= worker.finished_jobs() >= 1;
    worker.wait_for(jobs);
    right &= worker.finished_jobs() == jobs;
    worker.settle();
    right &= ran.size() == jobs;
    for (u64 n = 0; n < ran.size(); ++n) right &= ran[n] == n + 1;
    return right;
}
} // namespace

int main() {
    {
        slow_worker worker;
        worker.start();
        worker.settle();
        check(worker.settled_renderer().ready, "settled before its first job: the thread's own start is waited for");
        check(numbered_from_one(worker, 40), "jobs after a slow start: from 1, each done");
    }
    {
        slow_worker worker;
        worker.start();
        std::atomic<bool> early{};
        check(worker.run([&early](slow_start &r) { early = !r.ready; }) == 1, "the first job, given while the thread starts: number 1");
        worker.wait_for(1);
        check(!early, "no job before the thread's own start is over");
    }
    {
        vk_context context;
        const bool device = context.init(nullptr, true);
        check(device, "Vulkan context");
        if (device) {
            xenos_render_worker worker;
            check(worker.start(&context, {}, true), "the Xenos renderer starts");
            check(numbered_from_one(worker, 3), "its jobs: from 1, the first and the newest waited for");
            worker.stop();
        }
        context.destroy();
    }
    std::printf("xbox360-render-worker-tests: %s\n", failed ? "FAILED" : "passed");
    return failed ? 1 : 0;
}
