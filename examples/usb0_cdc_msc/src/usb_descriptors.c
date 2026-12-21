#include <string.h>

#include "tusb.h"

// Distinct PID (0x4003) from standalone CDC (0x4001) and MSC (0x4002)
// so Windows binds usbccgp.sys (Composite Parent) cleanly without stale driver cache.
#define USB_VID 0xCAFEu
#define USB_PID 0x4003u
#define USB_BCD 0x0200u

static tusb_desc_device_t const desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = USB_BCD,
    // IAD device class/subclass/protocol required for Composite CDC + MSC
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = USB_VID,
    .idProduct          = USB_PID,
    .bcdDevice          = 0x0100u,
    .iManufacturer      = 0x01u,
    .iProduct           = 0x02u,
    .iSerialNumber      = 0x03u,
    .bNumConfigurations = 0x01u,
};

uint8_t const* tud_descriptor_device_cb(void) {
    return (uint8_t const*)&desc_device;
}

enum {
    ITF_NUM_CDC = 0,
    ITF_NUM_CDC_DATA,
    ITF_NUM_MSC,
    ITF_NUM_TOTAL
};

#define EPNUM_CDC_NOTIF 0x81u
#define EPNUM_CDC_OUT   0x02u
#define EPNUM_CDC_IN    0x82u
#define EPNUM_MSC_OUT   0x03u
#define EPNUM_MSC_IN    0x83u

// 9 + 66 + 23 = 98 bytes (exercises multi-packet EP0 DATA IN: 64B + 34B)
#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_MSC_DESC_LEN)

static uint8_t const desc_fs_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00u, 100u),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
    TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 5, EPNUM_MSC_OUT, EPNUM_MSC_IN, 64),
};

static uint8_t const desc_hs_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00u, 100u),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 512),
    TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 5, EPNUM_MSC_OUT, EPNUM_MSC_IN, 512),
};

static tusb_desc_device_qualifier_t const desc_device_qualifier = {
    .bLength            = sizeof(tusb_desc_device_qualifier_t),
    .bDescriptorType    = TUSB_DESC_DEVICE_QUALIFIER,
    .bcdUSB             = USB_BCD,
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .bNumConfigurations = 0x01u,
    .bReserved          = 0x00u,
};

uint8_t const* tud_descriptor_device_qualifier_cb(void) {
    return (uint8_t const*)&desc_device_qualifier;
}

static uint8_t desc_other_speed_config[CONFIG_TOTAL_LEN];

uint8_t const* tud_descriptor_other_speed_configuration_cb(uint8_t index) {
    (void)index;
    memcpy(desc_other_speed_config,
           (tud_speed_get() == TUSB_SPEED_HIGH) ? desc_fs_configuration : desc_hs_configuration,
           CONFIG_TOTAL_LEN);
    desc_other_speed_config[1] = TUSB_DESC_OTHER_SPEED_CONFIG;
    return desc_other_speed_config;
}

uint8_t const* tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return (tud_speed_get() == TUSB_SPEED_HIGH) ? desc_hs_configuration : desc_fs_configuration;
}

static char const* const string_desc_arr[] = {
    (const char[]){0x09, 0x04},     // 0: English (0x0409)
    "am335x_bsp",                   // 1: Manufacturer
    "BeagleBone Black CDC+MSC",     // 2: Product
    "BBB-AM335X-CM01",              // 3: Serial (unique per USB MSC spec)
    "AM335x CDC Console",           // 4: CDC Interface
    "AM335x SD/eMMC Mass Storage",  // 5: MSC Interface (LUN0 microSD, LUN1 eMMC)
};

static uint16_t s_desc_str[32 + 1];

uint16_t const* tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    size_t chr_count = 0;

    if (index == 0u) {
        memcpy(&s_desc_str[1], string_desc_arr[0], 2u);
        chr_count = 1u;
    } else {
        if (index >= (sizeof(string_desc_arr) / sizeof(string_desc_arr[0]))) {
            return NULL;
        }
        const char* str = string_desc_arr[index];
        chr_count = strlen(str);
        if (chr_count > 32u) {
            chr_count = 32u;
        }
        for (size_t i = 0; i < chr_count; ++i) {
            s_desc_str[1u + i] = (uint16_t)str[i];
        }
    }

    s_desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2u * chr_count + 2u));
    return s_desc_str;
}
