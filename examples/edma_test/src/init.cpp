#include "init.h"

#include "BoardInit.hpp"

bool init_board() {
    return EXAMPLES::InitBaremetalBoard("=== AM335x EDMA test starting ===",
                                        EXAMPLES::BaremetalPeripherals::kLeds);
}
