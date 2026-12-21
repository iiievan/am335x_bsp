#include "init.h"

#include "BoardInit.hpp"

bool init_board() {
    return EXAMPLES::InitBaremetalBoard("=== AM335x SD raw block test starting ===",
                                        EXAMPLES::BaremetalPeripherals::kUartEcho);
}
