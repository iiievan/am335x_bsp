#include <stdbool.h>
#include <stdint.h>

#include "edma_test.h"
#include "hal/PERF.hpp"
#include "init.h"
#include "log/log.h"

#define TAG "main"

int main() {
    if (!init_board()) {
        LOG_E(TAG, "Board initialization failed");

        while (true) {
            __asm volatile("wfi");
        }
    }

    LOG_I(TAG, "Board initialization done");
    LOG_I(TAG, "Starting standalone EDMA test");

    edma_test();

    LOG_I(TAG, "EDMA test finished");

    while (true) {
        __asm volatile("wfi");
    }
}
