#include "init.h"

#include "BoardInit.hpp"

bool init_board() {
    return EXAMPLES::InitBaremetalBoard("=== AM335x UART CLI starting ===",
                                        EXAMPLES::BaremetalPeripherals::kUartAndEdma);
}
