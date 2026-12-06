#ifndef T605_CONFIG_H
#define T605_CONFIG_H

#include <stdbool.h>

enum { PEN_PRESSURE_MAX = 2047, MODIFIER_COUNT = 4 };

struct shortcut {
    const char *name;
    unsigned char usage;
    unsigned int key;
    unsigned int modifiers;
};

enum { TABLET_BUTTONS = 6, PEN_BUTTON_1 = TABLET_BUTTONS, PEN_BUTTON_2, SHORTCUT_COUNT };

struct pen_settings {
    int swap_axes;
    int invert_x;
    int invert_y;
    int pressure_min;
    int pressure_max;
};

/* Initialize both outputs with defaults, then apply any file overrides. */
bool load_config(const char *path, struct pen_settings *pen,
                 struct shortcut shortcuts[SHORTCUT_COUNT]);

#endif
