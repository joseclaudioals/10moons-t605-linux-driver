#include "virtual_input.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static bool setup_pen(int fd, bool swap_axes)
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

static bool setup_shortcuts(int fd, const struct shortcut *shortcuts, size_t count)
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

/* Suppress duplicate pen and shortcut events from this tablet. */
static bool grab_tablet_inputs(const glob_t *paths, const char *tablet,
                               struct virtual_input_grabs *grabs)
{
    for (size_t i = 0; i < paths->gl_pathc; ++i) {
        const char *path = paths->gl_pathv[i];
        FILE *file = fopen(path, "r");
        if (file == NULL)
            continue;
        char phys[256];
        bool read_phys = fgets(phys, sizeof(phys), file) != NULL;
        fclose(file);
        if (!read_phys)
            continue;
        char *interface = strrchr(phys, '/');
        if (interface == NULL ||
            (strcmp(interface, "/input1\n") != 0 &&
             strcmp(interface, "/input2\n") != 0))
            continue;
        *interface = '\0';
        if (strcmp(phys, tablet) != 0)
            continue;

        const char *event = path + strlen("/sys/class/input/");
        const char *end = strchr(event, '/');
        char node[64];
        snprintf(node, sizeof(node), "/dev/input/%.*s", (int)(end - event), event);
        int fd = open(node, O_RDONLY);
        if (fd < 0) {
            perror(node);
            return false;
        }

        /* Recheck the physical path in case this event number was reused. */
        char actual[256] = {0};
        *interface = '/';
        phys[strcspn(phys, "\n")] = '\0';
        if (ioctl(fd, EVIOCGPHYS(sizeof(actual) - 1), actual) < 0 ||
            strcmp(actual, phys) != 0) {
            fprintf(stderr, "%s changed while opening the tablet.\n", node);
            close(fd);
            return false;
        }

        struct input_absinfo axis;
        bool absolute = ioctl(fd, EVIOCGABS(ABS_X), &axis) >= 0 &&
                        ioctl(fd, EVIOCGABS(ABS_Y), &axis) >= 0;
        unsigned long relative = 0;
        bool pointer = absolute ||
                       (ioctl(fd, EVIOCGBIT(EV_REL, sizeof(relative)), &relative) >= 0 &&
                        (relative & 3u) == 3u);
        unsigned long events = 0;
        bool shortcut_input = strcmp(interface, "/input2") == 0 &&
                              ioctl(fd, EVIOCGBIT(0, sizeof(events)), &events) >= 0 &&
                              (events & (1ul << EV_KEY));
        if (!pointer && !shortcut_input) {
            close(fd);
            continue;
        }
        if (ioctl(fd, EVIOCGRAB, 1) < 0) {
            perror(node);
            close(fd);
            return false;
        }
        grabs->fds[grabs->count++] = fd;
    }
    return grabs->count > 0;
}

static void release_grabs(struct virtual_input_grabs *grabs)
{
    while (grabs->count > 0)
        close(grabs->fds[--grabs->count]);
    free(grabs->fds);
    grabs->fds = NULL;
}

static bool grab_tablet(const char *tablet, struct virtual_input_grabs *grabs)
{
    glob_t paths = {0};
    int status = glob("/sys/class/input/event*/device/phys", 0, NULL, &paths);
    grabs->fds = status == 0 ? calloc(paths.gl_pathc, sizeof(*grabs->fds)) : NULL;
    bool grabbed = false;
    if (grabs->fds == NULL) {
        fputs("Could not enumerate physical input devices.\n", stderr);
    } else {
        grabbed = grab_tablet_inputs(&paths, tablet, grabs);
        if (!grabbed) {
            fputs("Could not grab the T605 physical input devices.\n", stderr);
            release_grabs(grabs);
        }
    }
    globfree(&paths);
    return grabbed;
}

void virtual_input_close(struct virtual_input *input)
{
    /* Closing uinput descriptors destroys the virtual devices. */
    if (input->keyboard_fd >= 0)
        close(input->keyboard_fd);
    if (input->pen_fd >= 0)
        close(input->pen_fd);
    input->keyboard_fd = -1;
    input->pen_fd = -1;
    release_grabs(&input->grabs);
}

bool virtual_input_open(struct virtual_input *input, const char *tablet, bool swap_axes,
                        const struct shortcut *shortcuts, size_t count)
{
    *input = (struct virtual_input){.pen_fd = -1, .keyboard_fd = -1};

    input->pen_fd = open("/dev/uinput", O_WRONLY);
    if (input->pen_fd < 0) {
        perror("/dev/uinput");
        return false;
    }
    input->keyboard_fd = open("/dev/uinput", O_WRONLY);
    if (input->keyboard_fd < 0) {
        perror("/dev/uinput for shortcuts");
    } else if (!setup_pen(input->pen_fd, swap_axes)) {
        perror("create virtual pen");
    } else if (!setup_shortcuts(input->keyboard_fd, shortcuts, count)) {
        perror("create virtual shortcuts");
    } else if (grab_tablet(tablet, &input->grabs)) {
        return true;
    }

    virtual_input_close(input);
    return false;
}
