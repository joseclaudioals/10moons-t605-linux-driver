#ifndef T605_TABLET_H
#define T605_TABLET_H

#include <stdbool.h>
#include <stddef.h>

enum { TABLET_PHYSICAL_PATH_SIZE = 256 };

/* Open an explicit device node, or discover the pen interface if node is NULL. */
int tablet_open(const char *node);

/* Return the USB path without the interface suffix for grouping evdev nodes. */
bool tablet_get_parent_path(int fd, char tablet[static TABLET_PHYSICAL_PATH_SIZE]);

enum capture_mode { CAPTURE_PEN, CAPTURE_BUTTONS, CAPTURE_RAW };

int tablet_capture(int fd, enum capture_mode mode);

enum { TABLET_BARREL_1 = 0x02, TABLET_BARREL_2 = 0x04 };

struct tablet_pen_report {
    unsigned int x;
    unsigned int y;
    unsigned int pressure;
    unsigned int barrel_buttons;
    bool proximity;
    bool tip;
    bool has_tilt;
    int tilt_x;
    int tilt_y;
};

bool tablet_decode_pen_report(const unsigned char *report, size_t size,
                              struct tablet_pen_report *pen);

struct tablet_keyboard_report {
    unsigned char usages[5];
};

bool tablet_decode_keyboard_report(const unsigned char *report, size_t size,
                                   struct tablet_keyboard_report *keyboard);
bool tablet_keyboard_has_usage(const struct tablet_keyboard_report *keyboard,
                               unsigned char usage);

#endif
