#include <drivers/usb/mouse/mouse.h>
#include <drivers/usb/core/hid.h>
#include <drivers/input/mouse.h>
#include <graphics/rysowanie.h>

#define USB_MOUSE_MAX_DRAIN 8

static uint8_t usb_mouse_buttons;
static uint32_t usb_mouse_reports;   /* licznik odebranych raportów*/

static void mouse_callback(int8_t dx, int8_t dy, int8_t dz, uint8_t buttons) {
    usb_mouse_reports++;
    usb_mouse_buttons = buttons;
    mouse_process_event((int)dx, (int)dy, (int)dz, buttons);
}

int usb_mouse_init(void) {
    int registered = 0;

    usb_mouse_buttons = 0;
    usb_mouse_reports = 0;

    for (int i = 0; i < usb_device_count(); i++) {
        usb_device_t *dev = usb_device_get(i);
        if (!dev || !dev->configured) continue;
        if (dev->dev_class != USB_CLASS_HID) continue;
        if (hid_register_mouse(dev, mouse_callback) == 0) registered++;
    }
    return registered > 0 ? 1 : 0;
}

void usb_mouse_poll(void) {
    for (int i = 0; i < USB_MOUSE_MAX_DRAIN; i++) {
        uint32_t before = usb_mouse_reports;
        hid_poll();
        if (usb_mouse_reports == before) break;   /* nic nowego, kończymy */
    }
}

void usb_mouse_pozycja(int *x, int *y) {
    kursor_graficzny_pozycja(x, y);
}