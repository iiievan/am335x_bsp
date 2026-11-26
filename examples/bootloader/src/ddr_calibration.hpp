#ifndef AM335X_BOOT_DDR_CALIBRATION_HPP
#define AM335X_BOOT_DDR_CALIBRATION_HPP

#include <cstdint>

// Runs only in the SRAM-resident DDR lab, before an application is loaded.
bool ddr_run_calibration() noexcept;

#endif
