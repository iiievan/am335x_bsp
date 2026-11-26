#include "ddr_calibration.hpp"
#include "ddr_lab_profile.hpp"
#include "log/log.h"
#include "regs/CONTROL_MODULE.hpp"
#include "regs/EMIF.hpp"
#include "startup/cp15.h"

namespace
{
    using namespace REGS::EMIF;

    constexpr char tag[] = "ddr_lab";
    constexpr unsigned lane_count = 2;
    constexpr unsigned ratio_count = 4;
    constexpr unsigned radius = 96;
    constexpr unsigned ratio_max = 0x3ff;
    constexpr unsigned probe_words = 256;
    constexpr unsigned stress_words = 16 * 1024;

    enum Ratio : unsigned { read_dqs, fifo_we, write_dqs, write_data };
    enum Stage : uint32_t
    {
        idle, baseline_test, sweep, candidate_test, restoring, complete, failed
    };
    constexpr const char* ratio_names[] = {"RD_DQS", "FIFO_WE", "WR_DQS", "WR_DATA"};
    unsigned seed(const unsigned lane, const Ratio ratio) noexcept
    {
        const auto& profile = BootDdrLab::lanes[lane];
        switch (ratio)
        {
        case read_dqs: return profile.rd_dqs;
        case fifo_we: return profile.fifo_we;
        case write_dqs: return profile.wr_dqs;
        case write_data: return profile.wr_data;
        }
        __builtin_unreachable();
    }

    struct Window
    {
        uint16_t low;
        uint16_t high;
        uint16_t chosen;
        bool clipped;
    };

    struct Failure
    {
        uint32_t address;
        uint32_t expected;
        uint32_t actual;
    };

    struct Report
    {
        uint32_t stage;
        uint32_t lane;
        uint32_t ratio;
        uint32_t tap;
        bool all_edges_found;
        Window windows[lane_count][ratio_count];
        Failure fault;
    };

    constexpr uint32_t probe_offsets[] = {0x00010000u, 0x02010000u};
    constexpr uint32_t stress_offsets[] = {
        0x00010000u, 0x00410000u, 0x02010000u, 0x06010000u, 0x0f010000u
    };
    constexpr uint32_t probe_patterns[] = {0x96c35aa5u, 0x693ca55au};
    constexpr uint32_t patterns[] = {0x00000000u, 0xffffffffu, 0xaaaaaaaau, 0x55555555u,
                                    0x96c35aa5u, 0x693ca55au};
    static_assert(stress_offsets[4] + 4u * stress_words <= 0x10000000u);

}

// Give the report a stable linker name for the Ozone Watch window.
extern "C"
{
    volatile Report ddr_lab_report{};
}

namespace
{
    volatile uint32_t* ratio_register(const unsigned lane, const Ratio ratio) noexcept
    {
        auto& phy = *AM335x_DDR23mPHY;
        switch (ratio)
        {
        case read_dqs:
            return lane == 0 ? &phy.DATA0_RD_DQS_SLAVE_RATIO_0.reg : &phy.DATA1_RD_DQS_SLAVE_RATIO_0.reg;
        case fifo_we:
            return lane == 0 ? &phy.DATA0_FIFO_WE_SLAVE_RATIO_0.reg : &phy.DATA1_FIFO_WE_SLAVE_RATIO_0.reg;
        case write_dqs:
            return lane == 0 ? &phy.DATA0_WR_DQS_SLAVE_RATIO_0.reg : &phy.DATA1_WR_DQS_SLAVE_RATIO_0.reg;
        case write_data:
            return lane == 0 ? &phy.DATA0_WR_DATA_SLAVE_RATIO_0.reg : &phy.DATA1_WR_DATA_SLAVE_RATIO_0.reg;
        }
        __builtin_unreachable();
    }

    void set_ratio(volatile uint32_t* const reg, const unsigned tap) noexcept
    {
        // The PHY ratio registers are write-only (AM335x TRM 7.3.6).
        cp15_DSB_barrier();
        *reg = tap;
        cp15_DSB_barrier();
        for (unsigned i = 0; i < 128u; ++i)
        {
            __asm volatile("nop");
        }
    }

    uint32_t word_pattern(const uint32_t address, const uint32_t pattern) noexcept
    {
        return ((address >> 2u) * 0x9e3779b1u) ^ pattern;
    }

    void fill(const uint32_t offset, const unsigned words, const uint32_t pattern) noexcept
    {
        const uint32_t address = DDR_START + offset;
        auto* const dst = reinterpret_cast<volatile uint32_t*>(address);
        for (unsigned i = 0; i < words; ++i)
        {
            dst[i] = word_pattern(address + i * 4u, pattern);
        }
        cp15_DSB_barrier();
    }

    bool verify(const uint32_t offset, const unsigned words, const uint32_t pattern) noexcept
    {
        const uint32_t base = DDR_START + offset;
        auto* const src = reinterpret_cast<const volatile uint32_t*>(base);
        for (unsigned i = 0; i < words; ++i)
        {
            const uint32_t address = base + i * 4u;
            const uint32_t expected = word_pattern(address, pattern);
            const uint32_t actual = src[i];
            if (actual != expected)
            {
                ddr_lab_report.fault.address = address;
                ddr_lab_report.fault.expected = expected;
                ddr_lab_report.fault.actual = actual;
                return false;
            }
        }
        return true;
    }

    bool stress(const char* const phase) noexcept
    {
        for (const auto pattern : patterns)
        {
            for (const auto offset : stress_offsets)
                fill(offset, stress_words, pattern);
            for (const auto offset : stress_offsets)
            {
                if (!verify(offset, stress_words, pattern))
                {
                    LOG_E(tag, "%s error at %08x: expected %08x, got %08x", phase,
                          unsigned(ddr_lab_report.fault.address),
                          unsigned(ddr_lab_report.fault.expected),
                          unsigned(ddr_lab_report.fault.actual));
                    return false;
                }
            }
        }
        LOG_I(tag, "%s: PASS (5 regions x 64 KiB x 6 patterns)", phase);
        return true;
    }

    bool probe(volatile uint32_t* const reg, const unsigned anchor, const unsigned tap,
               const bool reading) noexcept
    {
        ddr_lab_report.tap = tap;
        bool passed = true;
        for (const uint32_t pattern : probe_patterns)
        {
            for (const auto offset : probe_offsets)
                fill(offset, probe_words, reading ? pattern : ~pattern);

            set_ratio(reg, tap);
            if (!reading)
            {
                for (const auto offset : probe_offsets)
                    fill(offset, probe_words, pattern);
                set_ratio(reg, anchor);
            }
            for (const auto offset : probe_offsets)
            {
                if (!verify(offset, probe_words, pattern))
                {
                    passed = false;
                    break;
                }
            }
            if (reading)
                set_ratio(reg, anchor);
            if (!passed)
                return false;
        }
        return true;
    }

    bool sweep_axis(const unsigned lane, const Ratio ratio) noexcept
    {
        const auto* const name = ratio_names[ratio];
        const unsigned anchor = seed(lane, ratio);
        const unsigned limit_low = anchor > radius ? anchor - radius : 0;
        const unsigned limit_high = anchor + radius < ratio_max ? anchor + radius : ratio_max;
        const bool reading = ratio == read_dqs || ratio == fifo_we;
        auto* const reg = ratio_register(lane, ratio);
        ddr_lab_report.lane = lane;
        ddr_lab_report.ratio = ratio;
        LOG_I(tag, "Scan DATA%u %s seed=%03x span=%03x..%03x", lane, name, anchor, limit_low, limit_high);
        if (!probe(reg, anchor, anchor, reading))
        {
            LOG_E(tag, "DATA%u %s no passing seed at %03x", lane, name, anchor);
            return false;
        }

        // Walk the contiguous passing interval around the current, known-good seed.
        unsigned low = anchor;
        while (low > limit_low && probe(reg, anchor, low - 1u, reading))
            --low;
        unsigned high = anchor;
        while (high < limit_high && probe(reg, anchor, high + 1u, reading))
            ++high;

        const bool clipped = low == limit_low || high == limit_high;
        const unsigned chosen = clipped ? anchor : low + (high - low) / 2u;
        auto& window = ddr_lab_report.windows[lane][ratio];
        window.low = low;
        window.high = high;
        window.chosen = chosen;
        window.clipped = clipped;
        ddr_lab_report.all_edges_found = ddr_lab_report.all_edges_found && !clipped;
        set_ratio(reg, chosen);
        LOG_I(tag, "DATA%u %s pass=%03x..%03x width=%u chosen=%03x%s", lane, name,
              low, high, high - low + 1u, chosen, clipped ? " (edge clipped, seed kept)" : "");
        return true;
    }

    void restore_seeds() noexcept
    {
        for (unsigned lane = 0; lane < lane_count; ++lane)
        {
            for (unsigned index = 0; index < ratio_count; ++index)
            {
                const auto ratio = static_cast<Ratio>(index);
                set_ratio(ratio_register(lane, ratio), seed(lane, ratio));
            }
        }
    }
}

bool ddr_run_calibration() noexcept
{
    using namespace REGS::CONTROL_MODULE;
    auto& emif = *AM335x_EMIF0;
    uint32_t sctlr;
    __asm volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    if ((sctlr & 5u) != 0u)
    {
        LOG_E(tag, "DDR lab requires MMU and data cache off (SCTLR=%08x)", unsigned(sctlr));
        ddr_lab_report.stage = failed;
        return false;
    }

    LOG_I(tag, "AM335x DDR lab, target DDR clock 400 MHz; destructive scratch test");
    LOG_I(tag, "EMIF CFG=%08x REF=%08x PHY1=%08x VTP=%08x",
          unsigned(emif.SDRAM_CONFIG.reg), unsigned(emif.SDRAM_REF_CTRL.reg),
          unsigned(emif.DDR_PHY_CTRL_1.reg), unsigned(AM335x_CONTROL_MODULE->vtp_ctrl.reg));
    for (unsigned lane = 0; lane < lane_count; ++lane)
    {
        LOG_I(tag, "Seed DATA%u: RD_DQS=%03x FIFO_WE=%03x WR_DQS=%03x WR_DATA=%03x", lane,
              seed(lane, read_dqs), seed(lane, fifo_we), seed(lane, write_dqs), seed(lane, write_data));
    }

    ddr_lab_report.all_edges_found = true;
    ddr_lab_report.stage = baseline_test;
    if (!stress("Baseline"))
    {
        ddr_lab_report.stage = failed;
        return false;
    }
    ddr_lab_report.stage = sweep;
    bool passed = true;
    for (unsigned index = 0; index < ratio_count && passed; ++index)
    {
        for (unsigned lane = 0; lane < lane_count && passed; ++lane)
            passed = sweep_axis(lane, static_cast<Ratio>(index));
    }
    if (passed)
    {
        ddr_lab_report.stage = candidate_test;
        passed = stress("Combined candidate");
    }

    ddr_lab_report.stage = restoring;
    restore_seeds();
    const bool restored = stress("Restored baseline");
    ddr_lab_report.stage = passed && restored ? complete : failed;
    LOG_I(tag, "DDR lab finished: scan=%s restore=%s edges=%s",
          passed ? "PASS" : "FAIL", restored ? "PASS" : "FAIL",
          ddr_lab_report.all_edges_found ? "bounded" : "incomplete");
    return passed && restored;
}
