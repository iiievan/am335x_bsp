#ifndef AM335X_BOOT_DDR_LAB_PROFILE_HPP
#define AM335X_BOOT_DDR_LAB_PROFILE_HPP

#include "regs/EMIF.hpp"
#include <cstdint>

namespace BootDdrLab
{
    // Edit only after collecting repeatable windows. Values are ten-bit CS0 ratios.
    struct Lane
    {
        uint16_t rd_dqs;
        uint16_t fifo_we;
        uint16_t wr_dqs;
        uint16_t wr_data;
    };

    inline constexpr Lane baseline{
        REGS::EMIF::DDR3_DATA0_RD_DQS_SLAVE_RATIO,
        REGS::EMIF::DDR3_DATA0_FIFO_WE_SLAVE_RATIO,
        REGS::EMIF::DDR3_DATA0_WR_DQS_SLAVE_RATIO,
        REGS::EMIF::DDR3_DATA0_WR_DATA_SLAVE_RATIO,
    };
    inline constexpr Lane lanes[2] = {baseline, baseline};

    constexpr bool valid(const Lane& lane) noexcept
    {
        return lane.rd_dqs <= 0x3ffu && lane.fifo_we <= 0x3ffu &&
               lane.wr_dqs <= 0x3ffu && lane.wr_data <= 0x3ffu;
    }

    static_assert(valid(lanes[0]) && valid(lanes[1]), "Invalid DDR PHY ratio");
}

#endif
