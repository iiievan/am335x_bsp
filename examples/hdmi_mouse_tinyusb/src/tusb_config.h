#ifndef AM335X_HDMI_MOUSE_TINYUSB_TUSB_CONFIG_H_
#define AM335X_HDMI_MOUSE_TINYUSB_TUSB_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

// Target platform: AM335x (custom C++ HCD adapter in src/hal/USB/tusb_hcd_am335x.cpp)
#define CFG_TUSB_MCU              OPT_MCU_NONE
#define TUP_RHPORT_HIGHSPEED      1
#define TUP_DCD_ENDPOINT_MAX      16

#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS               OPT_OS_FREERTOS
#endif

// Debug routing: level 1 (errors/warnings) in Debug builds, off in Release/RelWithDebInfo
#if defined(DEBUG)
#define CFG_TUSB_DEBUG            1
#define CFG_TUSB_DEBUG_PRINTF     am335x_tusb_printf
#else
#define CFG_TUSB_DEBUG            0
#endif

// USB1 (Type-A port on BeagleBone Black) is rhport 1 in Host mode
#if defined(AM335X_USB1_HS_NEGOTIATION) && AM335X_USB1_HS_NEGOTIATION
#define CFG_TUSB_RHPORT1_MODE     (OPT_MODE_HOST | OPT_MODE_HIGH_SPEED)
#else
#define CFG_TUSB_RHPORT1_MODE     (OPT_MODE_HOST | OPT_MODE_FULL_SPEED)
#endif

// PIO mode: D-cache maintenance not required on FIFO transfers (ready for Stage 6 DMA)
#define CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_ALIGN        __attribute__((aligned(64)))
#define CFG_TUH_MEM_DCACHE_ENABLE 0

// Host stack configuration
#define CFG_TUH_ENABLED             1
#define CFG_TUH_ENUMERATION_BUFSIZE 512
#define CFG_TUH_HUB                 1
#define CFG_TUH_DEVICE_MAX          4
#define CFG_TUH_ENDPOINT_MAX        16

// Host class drivers
#define CFG_TUH_HID               4
#define CFG_TUH_HID_EPIN_BUFSIZE  64
#define CFG_TUH_HID_EPOUT_BUFSIZE 64
#define CFG_TUH_CDC               0
#define CFG_TUH_MSC               0
#define CFG_TUH_VENDOR            0

#ifdef __cplusplus
}
#endif

#endif  // AM335X_HDMI_MOUSE_TINYUSB_TUSB_CONFIG_H_
