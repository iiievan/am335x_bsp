#include "boot_from_sd.hpp"
#include "boot_image.hpp"

#include "ff.h"
#include "hal/INTC.hpp"
#include "hal/sysTimer.hpp"
#include "log/log.h"
#include "startup/cp15.h"

namespace
{
    constexpr char tag[] = "sd_boot";
    constexpr char drive[] = "0:";
    constexpr char image_path[] = "0:/APP.BIN";
    constexpr UINT chunk_size = 4096u;

    struct Volume
    {
        FATFS fs{};
        ~Volume() { (void)f_mount(nullptr, drive, 0); }
    };

    bool read_image(FIL& file) noexcept
    {
        Boot::Image::Header header{};
        UINT bytes = 0;
        FRESULT result = f_read(&file, &header, sizeof(header), &bytes);
        if (result != FR_OK || bytes != sizeof(header) ||
            !Boot::Image::valid_header(header, f_size(&file)))
        {
            LOG_E(tag, "Invalid APP.BIN header or length (FatFs %u)", unsigned(result));
            return false;
        }

        auto* const target = reinterpret_cast<uint8_t*>(Boot::Image::load_address);
        uint32_t loaded = 0;
        LOG_I(tag, "Loading APP.BIN: %u bytes to 0x%08x",
              unsigned(header.size), unsigned(Boot::Image::load_address));
        while (loaded < header.size)
        {
            const UINT remaining = header.size - loaded;
            const UINT requested = remaining < chunk_size ? remaining : chunk_size;
            result = f_read(&file, target + loaded, requested, &bytes);
            if (result != FR_OK || bytes != requested)
            {
                LOG_E(tag, "Read failed at payload offset %u (FatFs %u)",
                      unsigned(loaded), unsigned(result));
                return false;
            }
            loaded += bytes;
        }

        cp15_DSB_barrier();
        if (Boot::Image::crc32(target, loaded) != header.crc32)
        {
            LOG_E(tag, "APP.BIN CRC-32 mismatch");
            return false;
        }

        return true;
    }

    bool load_application() noexcept
    {
        Volume volume;
        LOG_I(tag, "Mounting microSD on MMC0");
        FRESULT result = f_mount(&volume.fs, drive, 1);
        if (result != FR_OK)
        {
            LOG_E(tag, "microSD mount failed (FatFs %u)", unsigned(result));
            return false;
        }

        LOG_I(tag, "FAT mounted; opening %s", image_path);
        FIL file{};
        result = f_open(&file, image_path, FA_READ);
        if (result != FR_OK)
        {
            LOG_E(tag, "Cannot open %s (FatFs %u)", image_path, unsigned(result));
            return false;
        }

        const bool loaded = read_image(file);
        result = f_close(&file);
        if (result != FR_OK)
        {
            LOG_E(tag, "Cannot close APP.BIN (FatFs %u)", unsigned(result));
            return false;
        }
        return loaded;
    }

    [[noreturn]] void jump_to_application() noexcept
    {
        using namespace HAL::TIMERS;
        HAL::INTC::master_IRQ_disable();
        HAL::INTC::master_FIQ_disable();
        sys_time.sys_interrupt_disable();
        sys_time.IRQ_disable(REGS::DMTIMER::IRQ_OVF);
        sys_time.disable();
        sys_time.IRQ_clear(REGS::DMTIMER::IRQ_OVF);

        // init_board() left the MMU and caches off. Startup installs its own stacks and vectors.
        cp15_DSB_ISB_sync_barrier();
        __asm volatile("bx %0" :: "r"(Boot::Image::load_address) : "memory");
        __builtin_unreachable();
    }
}

void Boot::start_from_sd() noexcept
{
    if (!load_application())
        return;

    LOG_I(tag, "APP.BIN CRC OK; starting application at 0x80000000");
    jump_to_application();
}
