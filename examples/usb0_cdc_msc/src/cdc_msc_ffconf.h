/*---------------------------------------------------------------------------/
/  FatFs Functional Configurations for the AM335x BSP usb0_cdc_msc example
/
/  Targets ChaN's FatFs R0.16, vendored under thirdparty/ff16.
/  Enables f_mkfs(), f_setlabel(), FAT12/16/32 and exFAT across up to 4 MBR
/  partitions on each of the two physical drives (pdrv 0 = MMC0 microSD,
/  pdrv 1 = MMC1 eMMC).
/---------------------------------------------------------------------------*/

#ifndef FFCONF_AM335X_USB0_CDC_MSC_H
#define FFCONF_AM335X_USB0_CDC_MSC_H

#define FFCONF_DEF 80386 /* Revision ID of FatFs R0.16 */

/* Function Configurations */
#define FF_FS_READONLY  0
#define FF_FS_MINIMIZE  0
#define FF_USE_FIND     0
#define FF_USE_MKFS     1
#define FF_USE_FASTSEEK 0
#define FF_USE_EXPAND   0
#define FF_USE_CHMOD    0
#define FF_USE_LABEL    1
#define FF_USE_FORWARD  0

#define FF_USE_STRFUNC  0
#define FF_PRINT_LLI    0
#define FF_PRINT_FLOAT  0
#define FF_STRF_ENCODE  3

/* Locale and Namespace Configurations */
#define FF_CODE_PAGE    437
#define FF_USE_LFN      1
#define FF_MAX_LFN      255
#define FF_LFN_UNICODE  2
#define FF_LFN_BUF      765
#define FF_SFN_BUF      34
#define FF_FS_RPATH     0
#define FF_PATH_DEPTH   10

/* Drive/Volume Configurations
 * Volumes 0..3 -> pdrv 0 (MMC0 microSD) MBR partitions 1..4
 * Volumes 4..7 -> pdrv 1 (MMC1 eMMC)    MBR partitions 1..4
 */
#define FF_VOLUMES          8
#define FF_STR_VOLUME_ID    0
#define FF_VOLUME_STRS      "SD1", "SD2", "SD3", "SD4", "EM1", "EM2", "EM3", "EM4"
#define FF_MULTI_PARTITION  1

#define FF_MIN_SS       512
#define FF_MAX_SS       512
#define FF_LBA64        0
#define FF_MIN_GPT      0x10000000
#define FF_USE_TRIM     0

/* System Configurations */
#define FF_FS_TINY      0
#define FF_FS_EXFAT     1

#define FF_FS_NORTC     1
#define FF_NORTC_MON    12
#define FF_NORTC_MDAY   18
#define FF_NORTC_YEAR   2026
#define FF_FS_CRTIME    0

#define FF_FS_NOFSINFO  0
#define FF_FS_LOCK      0

/* FatFs calls are serialized exclusively inside CdcConsoleTask while holding
 * the target storage mutex and requiring the target USB MSC LUN to be EJECTED. */
#define FF_FS_REENTRANT 0
#define FF_FS_TIMEOUT   1000

#endif /* FFCONF_AM335X_USB0_CDC_MSC_H */
