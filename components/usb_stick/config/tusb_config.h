#pragma once

#define CFG_TUSB_OS OPT_OS_FREERTOS
#define CFG_TUSB_OS_INC_PATH freertos/
#define CFG_TUSB_RHPORT0_MODE (OPT_MODE_DEVICE | OPT_MODE_FULL_SPEED)

#define CFG_TUD_ENABLED 1
#define CFG_TUD_ENDPOINT0_SIZE 64
#define CFG_TUD_MSC 1
// Must be a multiple of 512. The chip counts at most 127 packets of 64 bytes in
// one transfer; with 8192 it crashes (github.com/hathach/tinyusb/issues/3825).
#define CFG_TUD_MSC_EP_BUFSIZE 4096
