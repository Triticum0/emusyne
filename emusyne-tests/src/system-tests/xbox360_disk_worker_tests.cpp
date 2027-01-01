// The Xbox 360's hard disk on a thread of its own (system/xbox360/xbox360_disk_worker.h): a write is not waited for, a read after it sees
// it, a failure is the drive's answer, and all that was asked for is done before the disk goes.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>

#include "system/xbox360/xbox360_disk_worker.h"

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) ++failures, std::printf("FAIL: %s\n", what);
}
struct disk {
    std::vector<u8> bytes = std::vector<u8>(1 << 20);
    std::atomic<int> came{}, flushes{}, writes{};
    std::atomic<bool> fails{};
};
bool read_it(void *d, u64 at, u8 *out, u64 n) { return std::memcpy(out, static_cast<disk *>(d)->bytes.data() + at, n), true; }
bool write_it(void *d, u64 at, const u8 *in, u64 n) { // slow, as one that allocates
    auto &k = *static_cast<disk *>(d);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (k.fails) return false;
    std::memcpy(k.bytes.data() + at, in, n);
    return ++k.writes, true;
}
bool flush_it(void *d) { return ++static_cast<disk *>(d)->flushes, true; }
} // namespace

int main() {
    using clock = std::chrono::steady_clock;
    disk d;
    XBOX360::disk_worker w;
    w.open({&read_it, &write_it, &flush_it}, [](void *k) { ++static_cast<disk *>(k)->came; }, &d);
    const auto wait = [&](u8 *out, u64 n) {
        for (const auto end = clock::now() + std::chrono::seconds(10); clock::now() < end; std::this_thread::yield())
            if (const disc_answers a = w.take(out, n); a != DA_started) return a;
        return DA_started;
    };
    std::vector<u8> in(4096, 0x5a), out(4096);
    const auto began = clock::now();
    check(w.idle() && w.write(8192, in.data(), in.size()) == DA_started, "a write is begun");
    in.assign(in.size(), 0); // (the drive has its own copy)
    check(clock::now() - began < std::chrono::milliseconds(15) && !w.idle(), "and not waited for");
    check(w.take(nullptr, 0) == DA_started && wait(nullptr, 0) == DA_done && d.bytes[8192] == 0x5a && d.bytes[12287] == 0x5a && d.came == 1, "it is over, and said so once");
    in.assign(in.size(), 0x77);
    (void)w.write(8192, in.data(), in.size());
    (void)w.read(8192, out.size()); // the guest no longer waits for the write (a reset): it is written first all the same
    check(wait(out.data(), out.size()) == DA_done && out == in && d.writes == 2, "a read after a write sees it");
    check(w.flush() == DA_started && wait(nullptr, 0) == DA_done && d.flushes == 1, "a flush");
    d.fails = true;
    (void)w.write(0, in.data(), in.size());
    check(wait(nullptr, 0) == DA_failed, "a write that fails is the drive's answer");
    d.fails = false;
    for (u32 n = 0; n < 5; ++n) (void)w.write(n * 4096, in.data(), in.size());
    w.close();
    check(d.writes == 7 && d.bytes[4 * 4096] == 0x77, "all asked for is written before the disk goes");
    if (failures) return std::printf("%d failure(s)\n", failures), 1;
    std::printf("xbox360 disk worker: all passed\n");
    return 0;
}
