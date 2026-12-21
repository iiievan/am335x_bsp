#ifndef __AM335X_REGISTERS_H
#define __AM335X_REGISTERS_H

#define     __R     volatile const       // 'read only' register
#define     __W     volatile             // 'write only' register
#define     __RW    volatile             // 'read / write' register

#define BIT(x) (1u << (x))

#include "PRCM.hpp"
#include "CONTROL_MODULE.hpp"
#include "EMIF.hpp"
#include "INTC.hpp"
#include "DMTIMER.hpp"
#include "DMTIMER1MS.hpp"
#include "WDT.hpp"
#include "RTC.hpp"
#include "UART.hpp"
#include "MMCHS.hpp"
#include "GPIO.hpp"
#include "EDMA.hpp"
#include "I2C.hpp"
#include "MCSPI.hpp"
#include "LCDC.hpp"
#include "USB.hpp"
#include "USB_CPPI.hpp"

#define AM335X_CACHELINE_SIZE_MAX  (64)

#endif //__AM335X_REGISTERS_H
