#include "init.h"

#include "BoardInit.hpp"

bool init_board() {
    return EXAMPLES::InitBaremetalBoard("=== AM335x SD FatFs test starting ===",
                                        EXAMPLES::BaremetalPeripherals::kUartEcho);
}
