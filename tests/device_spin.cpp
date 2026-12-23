#include "hw.hpp"
#include "ps2/cpu.hpp"
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {
int failed = 0;
void check(bool ok, const char *message) {
    if (!ok) {
        ++failed;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

void poll(std::uint32_t address, std::uint32_t mask, bool other_access, bool wide, bool changing_register = false) {
    ps2::Cpu &c = ps2::g_cpu;
    ps2::set_budget(c, 5000);
    const std::uint64_t before = ps2::hw::spin_skipped_cycles();
    int reads = 0;
    while (c.budget > 8) {
        c.budget -= 8;
        const std::uint64_t value = wide ? ps2::slow_ld64(address) : ps2::slow_ld32(address);
        check((value & mask) != 0, "status stays busy");
        if (other_access) ++ps2::hw::g_slow_seq;
        if (changing_register) ++c.r[1].w[0];
        ++reads;
    }
    const std::uint64_t skipped = ps2::hw::spin_skipped_cycles() - before;
    check(c.budget >= 0, "skip stays within the slice");
    const bool no_skip = other_access || changing_register || std::getenv("PS2_NO_SPIN_SKIP");
    check(no_skip ? skipped == 0 : skipped > 4000 && reads < 100,
          no_skip ? "skipping is prevented" : "busy loop skips most turns");
}
}

int main() {
    namespace hw = ps2::hw;
    hw::reset();
    hw::write32(0x10002000u, 0x70000001u);  // CSC without input remains busy
    check((hw::read32(0x10002010u) & 0x80000000u) != 0, "IPU command is busy");
    poll(0x10002010u, 0x80000000u, false, false);
    poll(0xB0002010u, 0x80000000u, false, true);
    poll(0x10002010u, 0x80000000u, true, false);
    poll(0x10002010u, 0x80000000u, false, false, true);

    hw::write32(0x1000F590u, 0x10000u);  // hold DMA before starting a channel
    hw::write32(0x1000B000u, 0x100u);
    check((hw::read32(0x1000B000u) & 0x100u) != 0, "DMA channel is running");
    poll(0x1000B000u, 0x100u, false, false);
    poll(0xB000B000u, 0x100u, false, true);
    poll(0x1000B000u, 0x100u, true, false);

    ps2::set_budget(ps2::g_cpu, 5000);
    const int budget = ps2::g_cpu.budget;
    for (int i = 0; i < 100; ++i) {
        (void)hw::read32(0x10002010u);
        (void)hw::read32(0x1000B000u);
    }
    check(ps2::g_cpu.budget == budget, "internal device reads do not consume EE budget");

    ps2::set_budget(ps2::g_cpu, 5000);
    const auto before_unknown = hw::spin_skipped_cycles();
    for (int i = 0; i < 100; ++i) {
        ps2::g_cpu.budget -= 8;
        ++hw::g_slow_seq;
        hw::device_spin_watch(0x10008100u, 0x100u);
    }
    check(hw::spin_skipped_cycles() == before_unknown, "non-channel DMA address is not treated as CHCR");

    ps2::set_budget(ps2::g_cpu, 5000);
    const std::uint64_t early = ps2::now() + 800;
    ps2::schedule(hw::kEventVblankEnd, early, [] {});
    while (ps2::g_cpu.budget > 0) {
        ps2::g_cpu.budget -= 8;
        const auto skipped = hw::spin_skipped_cycles();
        (void)ps2::slow_ld32(0x10002010u);
        if (hw::spin_skipped_cycles() != skipped)
            check(ps2::now() < early, "skip stays before an event scheduled during the slice");
    }

    bool fired = false;
    const std::uint64_t deadline = ps2::now() + 5000;
    ps2::schedule(hw::kEventVblankEnd, deadline, [&] {
        fired = true;
        hw::write32(0x10002010u, 0x40000000u);
    });
    ps2::set_budget(ps2::g_cpu, 5000);
    while (ps2::g_cpu.budget > 0) {
        ps2::g_cpu.budget -= 8;
        (void)ps2::slow_ld32(0x10002010u);
        check(!fired, "event does not run inside a read");
    }
    ps2::preempt(ps2::g_cpu);
    check(fired && ps2::now() >= deadline && ps2::now() < deadline + 8, "skip does not pass the next event");
    check((ps2::slow_ld32(0x10002010u) & 0x80000000u) == 0, "event clears the polled busy bit");
    std::printf("device spin: %d failed\n", failed);
    return failed ? 1 : 0;
}
