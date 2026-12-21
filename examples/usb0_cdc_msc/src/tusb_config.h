#ifndef AM335X_USB0_CDC_MSC_TUSB_CONFIG_H_
#define AM335X_USB0_CDC_MSC_TUSB_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

// Target platform: AM335x (custom C++ DCD adapter in src/hal/USB/tusb_dcd_am335x.cpp)
#define CFG_TUSB_MCU              OPT_MCU_NONE
#define TUP_RHPORT_HIGHSPEED      1
#define TUP_DCD_ENDPOINT_MAX      16

#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS               OPT_OS_FREERTOS
#endif

#if defined(DEBUG)
#define CFG_TUSB_DEBUG            1
#define CFG_TUSB_DEBUG_PRINTF     am335x_tusb_printf
#else
#define CFG_TUSB_DEBUG            0
#endif

// USB0 (mini-B port on BeagleBone Black) is rhport 0 in Device mode.
// AM335X_USB0_HS_NEGOTIATION (examples/CMakeLists.txt, default ON) selects HS (480 Mbps) or FS (12 Mbps).
#if defined(AM335X_USB0_HS_NEGOTIATION) && AM335X_USB0_HS_NEGOTIATION
#define CFG_TUSB_RHPORT0_MODE     (OPT_MODE_DEVICE | OPT_MODE_HIGH_SPEED)
#else
#define CFG_TUSB_RHPORT0_MODE     (OPT_MODE_DEVICE | OPT_MODE_FULL_SPEED)
#endif

#define CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_ALIGN        __attribute__((aligned(64)))
#define CFG_TUD_MEM_DCACHE_ENABLE 0

// Device stack configuration
#define CFG_TUD_ENABLED           1
#define CFG_TUD_ENDPOINT0_SIZE    64
#define CFG_TUD_TASK_QUEUE_SZ     64

// Composite Device classes: CDC ACM Virtual COM Port + Dual-LUN MSC (LUN0 microSD, LUN1 eMMC)
#define CFG_TUD_CDC               1
#define CFG_TUD_MSC               1
#define CFG_TUD_HID               0
#define CFG_TUD_MIDI              0
#define CFG_TUD_VENDOR            0

// CDC FIFO buffer sizes
#define CFG_TUD_CDC_RX_BUFSIZE    1024
#define CFG_TUD_CDC_TX_BUFSIZE    1024
#define CFG_TUD_CDC_EP_BUFSIZE    512

// MSC I/O chunk (not the hardware endpoint packet size). Keep a whole number of sectors.
#ifndef AM335X_USB0_MSC_BUFFER_SIZE
#define AM335X_USB0_MSC_BUFFER_SIZE 4096
#endif
#define CFG_TUD_MSC_EP_BUFSIZE    AM335X_USB0_MSC_BUFFER_SIZE

#ifdef __cplusplus
}
#endif

#endif  // AM335X_USB0_CDC_MSC_TUSB_CONFIG_H_
