#pragma once

#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "component/misc/ata/ata.h"
#include "helpers/int.h"

namespace XBOX360 {

// The hard disk's work on the host's file, on a thread of its own: a read, a write or a flush is asked for and the guest's thread goes on,
// as beside a real drive; `came` is called, on this thread, as the newest one asked for is over, and its answer taken then. In the order
// asked for, also one the guest no longer waits for (a reset): a write given to the drive is written. What a write allocates in the disk's
// file is put in order there before anything refers to it, milliseconds each, which a hardware thread had stood still for with the machine's
// lock held.
class disk_worker {
public:
    struct work { // the disk's file (each may take as long as it likes)
        bool (*read)(void *, u64 offset, u8 *out, u64 bytes);
        bool (*write)(void *, u64 offset, const u8 *in, u64 bytes);
        bool (*flush)(void *);
    };
    ~disk_worker() { close(); }

    void open(const work &does, void (*when_came)(void *), void *on) {
        close();
        file = does, came = when_came, context = on;
        asked = over = 0, stopping = false;
        thread = std::thread([this] { run(); });
    }
    // All that was asked for done first.
    void close() {
        if (!thread.joinable()) return;
        {
            const std::lock_guard held(lock);
            stopping = true;
        }
        more.notify_one();
        thread.join();
        jobs.clear();
    }
    // Nothing asked for and not over.
    [[nodiscard]] bool idle() {
        const std::lock_guard held(lock);
        return over == asked;
    }

    disc_answers read(u64 offset, u64 bytes) { return ask({kinds::read, offset, std::vector<u8>(static_cast<size_t>(bytes))}); }
    disc_answers write(u64 offset, const u8 *in, u64 bytes) { return ask({kinds::write, offset, std::vector<u8>(in, in + bytes)}); }
    disc_answers flush() { return ask({kinds::flush, 0, {}}); }

    // The newest one's answer, once it is over.
    disc_answers take(u8 *out, u64 bytes) {
        const std::lock_guard held(lock);
        if (over != asked) return DA_started;
        if (!good) return DA_failed;
        if (out) {
            if (given.size() != bytes) return DA_failed;
            std::memcpy(out, given.data(), given.size());
        }
        return DA_done;
    }

private:
    enum class kinds : u8 { read, write, flush };
    struct job {
        kinds kind;
        u64 offset;
        std::vector<u8> bytes;
    };
    disc_answers ask(job &&j) {
        {
            const std::lock_guard held(lock);
            jobs.push_back(std::move(j));
            ++asked;
        }
        more.notify_one();
        return DA_started;
    }
    void run() {
        std::unique_lock held(lock);
        for (;;) {
            more.wait(held, [&] { return stopping || !jobs.empty(); });
            if (jobs.empty()) return;
            job j = std::move(jobs.front());
            jobs.pop_front();
            held.unlock();
            const bool ok = j.kind == kinds::read    ? file.read(context, j.offset, j.bytes.data(), j.bytes.size())
                            : j.kind == kinds::write ? file.write(context, j.offset, j.bytes.data(), j.bytes.size())
                                                     : file.flush(context);
            held.lock();
            ++over;
            good = ok;
            if (j.kind == kinds::read) given = std::move(j.bytes);
            if (over != asked || stopping) continue; // another is asked for already, or nobody asks any more
            held.unlock();
            came(context);
            held.lock();
        }
    }

    work file{};
    void (*came)(void *){};
    void *context{};
    std::thread thread;
    std::mutex lock;
    std::condition_variable more;
    std::deque<job> jobs;
    std::vector<u8> given;
    u64 asked{}, over{};
    bool good{}, stopping{};
};

} // namespace XBOX360
