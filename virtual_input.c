#include "virtual_input.h"

#include <errno.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

bool virtual_input_setup_pen(int fd, bool swap_axes)
{
    struct uinput_setup device = {
        .id = {.bustype = BUS_VIRTUAL, .version = 1},
        .name = "T605 Virtual Pen",
    };
    const unsigned int keys[] = {BTN_TOOL_PEN, BTN_TOUCH, BTN_STYLUS, BTN_STYLUS2};
    const struct uinput_abs_setup axes[] = {
        {.code = ABS_X, .absinfo = {.maximum = PEN_COORDINATE_MAX,
                                   .resolution = swap_axes ? 52 : 77}},
        {.code = ABS_Y, .absinfo = {.maximum = PEN_COORDINATE_MAX,
                                   .resolution = swap_axes ? 77 : 52}},
        {.code = ABS_PRESSURE, .absinfo = {.maximum = PEN_PRESSURE_MAX}},
    };
    if (ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_POINTER) < 0 ||
        ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0 ||
        ioctl(fd, UI_SET_EVBIT, EV_ABS) < 0)
        return false;
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        if (ioctl(fd, UI_SET_KEYBIT, keys[i]) < 0)
            return false;
    }
    for (size_t i = 0; i < sizeof(axes) / sizeof(axes[0]); ++i) {
        if (ioctl(fd, UI_SET_ABSBIT, axes[i].code) < 0 ||
            ioctl(fd, UI_ABS_SETUP, &axes[i]) < 0)
            return false;
    }
    return ioctl(fd, UI_DEV_SETUP, &device) >= 0 && ioctl(fd, UI_DEV_CREATE) >= 0;
}

const unsigned int virtual_input_modifier_keys[MODIFIER_COUNT] = {
    KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_LEFTALT, KEY_LEFTMETA,
};

bool virtual_input_setup_shortcuts(int fd, const struct shortcut *shortcuts, size_t count)
{
    struct uinput_setup device = {
        .id = {.bustype = BUS_VIRTUAL, .version = 1},
        .name = "T605 Virtual Shortcuts",
    };
    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0)
        return false;
    for (unsigned int key = KEY_ESC; key <= KEY_SPACE; ++key) {
        if (ioctl(fd, UI_SET_KEYBIT, key) < 0)
            return false;
    }
    for (size_t i = 0; i < MODIFIER_COUNT; ++i) {
        if (ioctl(fd, UI_SET_KEYBIT, virtual_input_modifier_keys[i]) < 0)
            return false;
    }
    for (size_t i = 0; i < count; ++i) {
        if (shortcuts[i].key != 0 && ioctl(fd, UI_SET_KEYBIT, shortcuts[i].key) < 0)
            return false;
    }
    return ioctl(fd, UI_DEV_SETUP, &device) >= 0 && ioctl(fd, UI_DEV_CREATE) >= 0;
}

bool virtual_input_write(int fd, const struct input_event *events, size_t count)
{
    size_t bytes = count * sizeof(*events);
    ssize_t written;
    do {
        written = write(fd, events, bytes);
    } while (written < 0 && errno == EINTR);
    if (written == (ssize_t)bytes)
        return true;
    if (written < 0)
        perror("write virtual input");
    else
        fputs("Short write to virtual input.\n", stderr);
    return false;
}
