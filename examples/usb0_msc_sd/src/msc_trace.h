#ifndef AM335X_MSC_TRACE_H_
#define AM335X_MSC_TRACE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Numeric, metadata-only trace. No formatted logging or FreeRTOS calls in ISR.
typedef enum {
    MSC_TRACE_CBW,
    MSC_TRACE_ARM,
    MSC_TRACE_ARM_BUSY,
    MSC_TRACE_ARM_FAIL,
    MSC_TRACE_DCD_DONE,
    MSC_TRACE_QUEUE,
    MSC_TRACE_QUEUE_FAIL,
    MSC_TRACE_DEQUEUE,
    MSC_TRACE_CLASS,
    MSC_TRACE_IO_BEGIN,
    MSC_TRACE_IO_END,
    MSC_TRACE_CSW_ARM,
    MSC_TRACE_CSW_DONE,
    MSC_TRACE_BOT_RESET,
    MSC_TRACE_CLEAR_HALT,
    MSC_TRACE_BAD_CBW,
    MSC_TRACE_BUS_RESET,
    MSC_TRACE_CLASS_ERROR
} msc_trace_kind_t;

// ep: USB address, or 0 for a class/bus event. a/b/c/d: event-specific metadata.
void am335x_msc_trace(msc_trace_kind_t kind, uint8_t ep, uint32_t a, uint32_t b,
                      uint32_t c, uint32_t d);
void am335x_msc_trace_before_reset(uint32_t irq0, uint32_t irq1);
void am335x_msc_trace_monitor(void);

#ifdef __cplusplus
}
#endif

#endif
