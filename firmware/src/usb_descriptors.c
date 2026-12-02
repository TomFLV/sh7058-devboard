/* Composite: 2 x CDC-ACM. VID/PID = pid.codes test pair 1209:0001 (lab use only; get a real PID
 * before distributing). Serial number = RP2350 unique board id. */
#include <string.h>
#include "tusb.h"
#include "pico/unique_id.h"

#define USB_VID 0x1209
#define USB_PID 0x0001

static const tusb_desc_device_t desc_device = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC, .bDeviceSubClass = MISC_SUBCLASS_COMMON, .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE, .idVendor = USB_VID, .idProduct = USB_PID, .bcdDevice = 0x0100,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1};

uint8_t const *tud_descriptor_device_cb(void) { return (uint8_t const *)&desc_device; }

enum { ITF_CDC0 = 0, ITF_CDC0_DATA, ITF_CDC1, ITF_CDC1_DATA, ITF_TOTAL };
#define EP_N0 0x81
#define EP_O0 0x02
#define EP_I0 0x82
#define EP_N1 0x83
#define EP_O1 0x04
#define EP_I1 0x84
#define CFG_LEN (TUD_CONFIG_DESC_LEN + 2 * TUD_CDC_DESC_LEN)

static const uint8_t desc_cfg[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_TOTAL, 0, CFG_LEN, 0x00, 100),
    TUD_CDC_DESCRIPTOR(ITF_CDC0, 4, EP_N0, 8, EP_O0, EP_I0, 64),
    TUD_CDC_DESCRIPTOR(ITF_CDC1, 5, EP_N1, 8, EP_O1, EP_I1, 64),
};
uint8_t const *tud_descriptor_configuration_cb(uint8_t index) { (void)index; return desc_cfg; }

static const char *strs[] = {NULL, "sh7058-devboard", "SH7058 devboard debug engine", NULL,
                             "shdev control", "shdev SCI1 bridge (raw pass-through)"};
static uint16_t desc_str[40];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    const char *s;
    uint8_t n;
    if (index == 0) { desc_str[1] = 0x0409; n = 1; desc_str[0] = (uint16_t)(TUSB_DESC_STRING << 8 | (2 * n + 2)); return desc_str; }
    if (index == 3) { pico_get_unique_board_id_string(serial, sizeof serial); s = serial; }
    else if (index < sizeof strs / sizeof strs[0]) s = strs[index];
    else return NULL;
    n = (uint8_t)strlen(s);
    if (n > 39) n = 39;
    for (uint8_t i = 0; i < n; i++) desc_str[1 + i] = (uint8_t)s[i];
    desc_str[0] = (uint16_t)(TUSB_DESC_STRING << 8 | (2 * n + 2));
    return desc_str;
}
