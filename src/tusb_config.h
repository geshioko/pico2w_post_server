#ifndef TUSB_CONFIG_H
#define TUSB_CONFIG_H

#include "lwipopts.h"

// CFG_TUSB_MCU / CFG_TUSB_OS are provided by the Pico SDK.

#define CFG_TUD_ENABLED        1
#define CFG_TUSB_RHPORT0_MODE  OPT_MODE_DEVICE
#define CFG_TUD_MAX_SPEED      OPT_MODE_FULL_SPEED

#ifndef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG         0
#endif

#define CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_ALIGN     __attribute__((aligned(4)))

#define CFG_TUD_ENDPOINT0_SIZE 64

// CDC-NCM: supported natively by macOS, Linux and Windows 10 (2004+)/11
#define CFG_TUD_NCM            1
#define CFG_TUD_ECM_RNDIS      0
#define CFG_TUD_CDC            0
#define CFG_TUD_MSC            0
#define CFG_TUD_HID            0
#define CFG_TUD_MIDI           0
#define CFG_TUD_VENDOR         0

#define CFG_TUD_NCM_IN_NTB_MAX_SIZE  (2 * TCP_MSS + 100)
#define CFG_TUD_NCM_OUT_NTB_MAX_SIZE (2 * TCP_MSS + 100)
#define CFG_TUD_NCM_OUT_NTB_N        1
#define CFG_TUD_NCM_IN_NTB_N         1

#endif
