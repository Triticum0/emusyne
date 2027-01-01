#pragma once
#include "helpers/int.h"
#include "component/timing/dynamic_clock.h"

namespace DYNAMIC {
// lets the core's sibling run
inline void relax() {
#if defined(__aarch64__)
    asm volatile("yield");
#elif defined(__x86_64__)
    __builtin_ia32_pause();
#endif
}

struct host_timer {
    u64 (*counter)(){};
    u64 counter_hz{};
    // counter reads the VM's virtual counter (AArch64 cntvct_el0) on the calling vCPU: code that
    // runs there (a JIT's) may read it itself.
    bool counter_is_cntvct{};
    void (*arm)(u64 counter){};
    void (*disarm)(){};
    void (*wait_until)(u64 counter){};
    void (*unprotect_checkpoint)(){};
    u64 watchdog_ticks{};
    u64 hold_spin_ticks{};
    // WHP's local APIC timer: every disarm is a hypervisor intercept.
    bool lazy_unschedule{};
    void (*wake)(){};
    void (*halt_until_event)(u64 counter, const volatile bool *woken){};
    // The VM's counter stops while the Mac sleeps, the host's does not.
    u64 (*thread_counter)(){};
    void (*release)(void *board){};
    // For logs: how long a worker's thread ran on a core of the host between two counters, and over how long that was seen, in
    // ms, and how long it wanted one and had none (negative where the host does not say); false where nothing is known (null: no
    // such count).
    bool (*ran)(unsigned worker, u64 from, u64 to, double &ran_ms, double &seen_ms, double &waited_ms){};

    [[nodiscard]] bool ready() const { return counter && counter_hz && arm && disarm && wait_until; }
    [[nodiscard]] u64 thread_now() const { return thread_counter ? thread_counter() : counter(); }
    [[nodiscard]] u64 spin_limit() const { return hold_spin_ticks ? hold_spin_ticks : counter_hz / 20'000; }
    void spin_until(u64 until) const {
        while (counter() < until) relax();
    }
};

// A bus transaction's duration, which hardware takes in real time and guest code depends on:
// delay ports, a timer's readback.
inline void wait_board(const clock &c, const host_timer &host, u64 ticks) {
    host.spin_until(c.counter_at(c.board_at(host.counter()) + ticks));
}
}
