#ifndef AM335X_EXAMPLES_BOARD_INIT_HPP_
#define AM335X_EXAMPLES_BOARD_INIT_HPP_

namespace EXAMPLES {

[[nodiscard]] bool InitBootBoard();
[[nodiscard]] bool InitFreeRtosBoard();

enum class BaremetalPeripherals { kLeds, kUartAndEdma, kUartEcho };
[[nodiscard]] bool InitBaremetalBoard(const char* banner, BaremetalPeripherals peripherals);

enum class PioMemory { kMmuOff, kFlatUncached, kFlatCached };
[[nodiscard]] bool InitPioBoard(PioMemory memory) noexcept;

}  // namespace EXAMPLES

#endif  // AM335X_EXAMPLES_BOARD_INIT_HPP_
