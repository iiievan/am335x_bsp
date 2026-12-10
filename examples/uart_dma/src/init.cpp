#include "init.h"

#include "BoardInit.hpp"

bool init_board() {
    return EXAMPLES::InitBaremetalBoard("=== AM335x UART DMA starting ===",
                                        EXAMPLES::BaremetalPeripherals::kUartAndEdma);
}
