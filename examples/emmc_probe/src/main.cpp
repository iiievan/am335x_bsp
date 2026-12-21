#include <cstdint>
#include <cstring>

#include "BoardInit.hpp"
#include "hal/MMCSD/Card.hpp"
#include "log/log.h"

namespace {
using namespace HAL::MMCSD;
using namespace REGS::MMCHS;

constexpr char kTag[] = "emmc";

struct Sample {
    uint32_t sectors{};
    uint8_t revision{};
    alignas(4) uint8_t first_two[2u * BLOCK_SIZE]{};
    alignas(4) uint8_t last[BLOCK_SIZE]{};
};

bool probe(e_BUS_WIDTH width, Sample& sample) noexcept {
    LOG_I(kTag, "MMC1 %u-bit SDR probe", unsigned(width));
    mmcsd1_t host;
    if (!host.init()) {
        LOG_E(kTag, "MMC1 controller init failed");
        return false;
    }

    Card card(host);
    if (!card.init_emmc(width)) {
        const auto& regs = host.regs();
        LOG_E(kTag,
              "eMMC init failed: CMD%u ARG=%08lX RSP10=%08lX STAT=%08lX PSTATE=%08lX",
              unsigned(regs.CMD.b.INDX),
              static_cast<unsigned long>(regs.ARG.reg),
              static_cast<unsigned long>(host.response_get_r1()),
              static_cast<unsigned long>(regs.STAT.reg),
              static_cast<unsigned long>(regs.PSTATE.reg));
        return false;
    }

    sample.sectors = card.block_count();
    sample.revision = card.ext_csd_revision();
    if (sample.sectors < 2u) {
        LOG_E(kTag, "Invalid eMMC capacity");
        return false;
    }
    LOG_I(kTag,
          "EXT_CSD rev=%u, sectors=%lu, capacity=%lu MiB",
          unsigned(sample.revision),
          static_cast<unsigned long>(sample.sectors),
          static_cast<unsigned long>(card.capacity_bytes() >> 20));

    alignas(4) uint8_t sector0[BLOCK_SIZE];
    const uint32_t last = sample.sectors - 1u;
    const Status single = card.read_blocks(0u, sector0, 1u);
    if (single != Status::OK) {
        LOG_E(kTag, "CMD17 LBA0 failed (%u)", unsigned(single));
        return false;
    }
    const Status multi = card.read_blocks(0u, sample.first_two, 2u);
    if (multi != Status::OK) {
        LOG_E(kTag, "CMD18 LBA0..1 failed (%u)", unsigned(multi));
        return false;
    }
    if (std::memcmp(sector0, sample.first_two, BLOCK_SIZE) != 0) {
        LOG_E(kTag, "CMD17 and CMD18 disagree on LBA0");
        return false;
    }
    const Status last_status = card.read_blocks(last, sample.last, 1u);
    if (last_status != Status::OK) {
        LOG_E(kTag, "CMD17 final sector failed (%u)", unsigned(last_status));
        return false;
    }
    LOG_I(kTag, "Read OK: LBA0..1 and LBA%lu", static_cast<unsigned long>(last));
    return true;
}

bool matches(const Sample& reference, const Sample& other) noexcept {
    return reference.sectors == other.sectors && reference.revision == other.revision &&
           std::memcmp(reference.first_two, other.first_two, sizeof(other.first_two)) == 0 &&
           std::memcmp(reference.last, other.last, sizeof(other.last)) == 0;
}
}  // namespace

int main() {
    if (!EXAMPLES::InitPioBoard(EXAMPLES::PioMemory::kFlatCached)) return 1;
    Sample reference;
    Sample candidate;
    if (!probe(WIDTH_1BIT, reference)) return 1;

    bool ok = true;
    constexpr e_BUS_WIDTH widths[] = {WIDTH_4BIT, WIDTH_8BIT};
    for (auto width : widths) {
        if (!probe(width, candidate)) {
            ok = false;
        } else if (!matches(reference, candidate)) {
            LOG_E(kTag, "%u-bit result differs from 1-bit", unsigned(width));
            ok = false;
        } else {
            LOG_I(kTag, "%u-bit data matches 1-bit", unsigned(width));
        }
    }
    if (ok) LOG_I(kTag, "MMC1 eMMC probe passed");
    return ok ? 0 : 1;
}
