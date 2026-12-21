#include "BoardInit.hpp"

bool init_board() noexcept {
    return EXAMPLES::InitPioBoard(EXAMPLES::PioMemory::kMmuOff);
}
