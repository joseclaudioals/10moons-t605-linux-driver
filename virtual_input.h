#ifndef T605_VIRTUAL_INPUT_H
#define T605_VIRTUAL_INPUT_H

#include "config.h"

#include <linux/input.h>
#include <stddef.h>

enum { PEN_COORDINATE_MAX = 4096 };

extern const unsigned int virtual_input_modifier_keys[MODIFIER_COUNT];

bool virtual_input_write(int fd, const struct input_event *events, size_t count);

struct virtual_input_grabs {
    int *fds;
    size_t count;
};

struct virtual_input {
    int pen_fd;
    int keyboard_fd;
    struct virtual_input_grabs grabs;
};

bool virtual_input_open(struct virtual_input *input, const char *tablet, bool swap_axes,
                        const struct shortcut *shortcuts, size_t count);
void virtual_input_close(struct virtual_input *input);

#endif
