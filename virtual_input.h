#ifndef T605_VIRTUAL_INPUT_H
#define T605_VIRTUAL_INPUT_H

#include "config.h"

#include <linux/input.h>
#include <stddef.h>

enum { PEN_COORDINATE_MAX = 4096 };

extern const unsigned int virtual_input_modifier_keys[MODIFIER_COUNT];

bool virtual_input_setup_pen(int fd, bool swap_axes);
bool virtual_input_setup_shortcuts(int fd, const struct shortcut *shortcuts, size_t count);

bool virtual_input_write(int fd, const struct input_event *events, size_t count);

struct virtual_input_grabs {
    int *fds;
    size_t count;
};

/* Pass an empty grab state. Failure releases any partial grabs. */
bool virtual_input_grab_tablet(const char *tablet, struct virtual_input_grabs *grabs);
void virtual_input_release_grabs(struct virtual_input_grabs *grabs);

#endif
