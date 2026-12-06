#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

enum { PEN_COORDINATE_MAX = 4096, PEN_PRESSURE_MAX = 2047 };

static unsigned int le16(const unsigned char *bytes){ return bytes[0] | ((unsigned int)bytes[1] << 8);}

enum capture_mode { CAPTURE_PEN, CAPTURE_BUTTONS, CAPTURE_RAW };

static int capture(int fd, enum capture_mode mode){
    unsigned char report[4096];

    for (;;) {
        ssize_t size = read(fd, report, sizeof(report));
        if (size < 0) {
            if (errno == EINTR)
                continue;
            perror("read tablet");
            return 1;
        }
        if (size == 0) return 0;

        bool full = size == 10 && report[0] == 0x09;
        bool compact = size == 8 && report[0] == 0x05;
        if (mode != CAPTURE_PEN) {
            /* Interface 2 describes vendor, keyboard and consumer reports. */
            if (mode == CAPTURE_BUTTONS &&
                report[0] != 0x01 && report[0] != 0x02 && report[0] != 0x04)
                continue;
            printf("id=%02x bytes=", report[0]);
            for (ssize_t i = 1; i < size; ++i)
                printf("%s%02x", i == 1 ? "" : " ", report[i]);
        } else {
            if (!full && !compact)
                continue;
            printf("id=%02x x=%u y=%u pressure=%u proximity=%u tip=%u barrel1=%u barrel2=%u",
                   report[0], le16(report + 2), le16(report + 4), le16(report + 6),
                   (report[1] >> 6) & 1u, report[1] & 1u,
                   (report[1] >> 1) & 1u, (report[1] >> 2) & 1u);
            if (full) {
                int tilt_x = report[8] < 128 ? report[8] : report[8] - 256;
                int tilt_y = report[9] < 128 ? report[9] : report[9] - 256;
                printf(" tilt_x=%d tilt_y=%d", tilt_x, tilt_y);
            }
        }

        putchar('\n');
        if (fflush(stdout) == EOF) {
            perror("write capture");
            return 1;
        }
    }
}

static bool find_interface2(char *node, size_t size)
{
    glob_t matches = {0};
    int status = glob("/sys/bus/hid/devices/0003:08F2:6811.*/hidraw/hidraw*", 0,
                      NULL, &matches);
    if (status != 0) {
        fputs("Could not list tablet hidraw interfaces in /sys.\n", stderr);
        globfree(&matches);
        return false;
    }

    size_t found = 0;
    for (size_t i = 0; i < matches.gl_pathc; ++i) {
        const char *path = matches.gl_pathv[i];
        const char *raw = strstr(path, "/hidraw/");
        char uevent[512];
        snprintf(uevent, sizeof(uevent), "%.*s/uevent", (int)(raw - path), path);
        FILE *file = fopen(uevent, "r");
        if (file == NULL)
            continue;

        char line[512];
        bool t605 = false;
        bool interface2 = false;
        while (fgets(line, sizeof(line), file) != NULL) {
            if (strncmp(line, "HID_NAME=", 9) == 0)
                t605 = strstr(line, "[T605]") != NULL;
            if (strncmp(line, "HID_PHYS=", 9) == 0) {
                const char *interface = strrchr(line, '/');
                interface2 = interface != NULL && strcmp(interface, "/input2\n") == 0;
            }
        }
        fclose(file);
        if (t605 && interface2) {
            snprintf(node, size, "/dev/%s", strrchr(path, '/') + 1);
            ++found;
        }
    }
    globfree(&matches);

    if (found == 1)
        return true;
    fputs(found == 0 ? "No T605 interface 2 found in /sys.\n" :
          "Multiple T605 tablets found. Specify a /dev/hidrawN path.\n", stderr);
    return false;
}

/* Suppress duplicate pen and shortcut events from this tablet. */
static bool grab_tablet_inputs(const glob_t *paths, const char *tablet, int *grabs,
                          size_t *count)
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
        grabs[(*count)++] = fd;
    }
    return *count > 0;
}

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

static unsigned int limited(unsigned int value, unsigned int max)
{
    return value > max ? max : value;
}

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

static const unsigned int modifier_keys[] = {
    KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_LEFTALT, KEY_LEFTMETA,
};
enum { MODIFIER_COUNT = sizeof(modifier_keys) / sizeof(modifier_keys[0]) };

static bool load_config(const char *path, struct pen_settings *pen,
                        struct shortcut *shortcuts, size_t count)
{
    bool use_default = path == NULL;
    if (use_default)
        path = "settings.conf";
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        if (use_default && errno == ENOENT)
            return true;
        perror(path);
        return false;
    }

    char line[256];
    unsigned int number = 0;
    bool seen[SHORTCUT_COUNT] = {0};
    bool valid = true;
    struct {
        const char *name;
        int *value;
        int maximum;
        bool seen;
    } settings[] = {
        {"swap-axes", &pen->swap_axes, 1, false},
        {"invert-x", &pen->invert_x, 1, false},
        {"invert-y", &pen->invert_y, 1, false},
        {"pressure-min", &pen->pressure_min, PEN_PRESSURE_MAX, false},
        {"pressure-max", &pen->pressure_max, PEN_PRESSURE_MAX, false},
    };
    while (fgets(line, sizeof(line), file) != NULL) {
        ++number;
        if (strchr(line, '\n') == NULL && !feof(file)) {
            valid = false;
            break;
        }
        char *comment = strchr(line, '#');
        if (comment != NULL)
            *comment = '\0';
        char name[32], key_text[32], mask_text[32], extra;
        int fields = sscanf(line, "%31s %31s %31s %c", name, key_text, mask_text, &extra);
        if (fields == EOF)
            continue;
        size_t option = 0;
        size_t options = sizeof(settings) / sizeof(settings[0]);
        while (option < options && strcmp(settings[option].name, name) != 0)
            ++option;
        if (option < options) {
            if (fields != 2 || settings[option].seen) {
                valid = false;
                break;
            }
            char *end;
            long value = strtol(key_text, &end, 10);
            if (*end || value < 0 || value > settings[option].maximum) {
                valid = false;
                break;
            }
            *settings[option].value = (int)value;
            settings[option].seen = true;
            continue;
        }
        if (fields != 3) {
            valid = false;
            break;
        }
        char *key_end, *mask_end;
        long key = strtol(key_text, &key_end, 10);
        long modifiers = strtol(mask_text, &mask_end, 10);

        size_t button = 0;
        while (button < count && strcmp(shortcuts[button].name, name) != 0)
            ++button;
        if (*key_end || *mask_end || button == count || seen[button] ||
            key < 0 || key > KEY_MAX || (key >= BTN_MISC && key <= BTN_TASK) ||
            modifiers < 0 || modifiers >= (1 << MODIFIER_COUNT) ||
            (key == 0 && modifiers != 0)) {
            valid = false;
            break;
        }
        shortcuts[button].key = (unsigned int)key;
        shortcuts[button].modifiers = (unsigned int)modifiers;
        seen[button] = true;
    }
    if (ferror(file))
        valid = false;
    if (!valid)
        fprintf(stderr, "%s:%u: invalid or duplicate configuration entry.\n",
                path, number);
    else if (pen->pressure_min >= pen->pressure_max) {
        fprintf(stderr, "%s: pressure-min must be less than pressure-max.\n", path);
        valid = false;
    }
    fclose(file);
    return valid;
}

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
        if (ioctl(fd, UI_SET_KEYBIT, modifier_keys[i]) < 0)
            return false;
    }
    for (size_t i = 0; i < count; ++i) {
        if (shortcuts[i].key != 0 && ioctl(fd, UI_SET_KEYBIT, shortcuts[i].key) < 0)
            return false;
    }
    return ioctl(fd, UI_DEV_SETUP, &device) >= 0 && ioctl(fd, UI_DEV_CREATE) >= 0;
}

static bool write_events(int fd, const struct input_event *events, size_t count)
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

static bool relay_shortcuts(int fd, const unsigned char *usages,
                            unsigned int pen_buttons,
                            const struct shortcut *shortcuts, size_t count,
                            bool *pressed)
{
    bool next[KEY_CNT] = {0};
    for (size_t i = 0; i < count; ++i) {
        bool held = memchr(usages, shortcuts[i].usage, 5) != NULL;
        if (i >= TABLET_BUTTONS)
            held |= (pen_buttons & (2u << (i - PEN_BUTTON_1))) != 0;
        if (shortcuts[i].key == 0 || !held)
            continue;
        next[shortcuts[i].key] = true;
        for (size_t j = 0; j < MODIFIER_COUNT; ++j) {
            if (shortcuts[i].modifiers & (1u << j))
                next[modifier_keys[j]] = true;
        }
    }

    struct input_event events[KEY_CNT + 1];
    size_t emitted = 0;
    /* Release keys before modifiers and press modifiers before keys. */
    for (int phase = 0; phase < 4; ++phase) {
        bool press = phase >= 2;
        bool modifier_phase = phase == 1 || phase == 2;
        for (unsigned int key = 1; key < KEY_CNT; ++key) {
            if (pressed[key] == next[key] || next[key] != press)
                continue;
            bool modifier = false;
            for (size_t j = 0; j < MODIFIER_COUNT; ++j)
                modifier |= key == modifier_keys[j];
            if (modifier == modifier_phase)
                events[emitted++] = (struct input_event){
                    .type = EV_KEY, .code = (uint16_t)key, .value = press,
                };
        }
    }
    if (emitted == 0)
        return true;
    events[emitted++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
    if (!write_events(fd, events, emitted))
        return false;
    memcpy(pressed, next, sizeof(next));
    return true;
}

static int relay_pen(int source, int output, int keyboard, const struct pen_settings *settings,
                     const struct shortcut *shortcuts, size_t count)
{
    bool pressed[KEY_CNT] = {0};
    unsigned char tablet_usages[5] = {0};
    unsigned int pen_buttons = 0;
    unsigned char report[4096];
    for (;;) {
        ssize_t size = read(source, report, sizeof(report));
        if (size < 0 && errno == EINTR)
            continue;
        if (size == 0 || (size < 0 && (errno == ENODEV || errno == EIO)))
            return 0;
        if (size < 0) {
            perror("read T605 pen");
            return 1;
        }
        if (size == 8 && report[0] == 0x02) {
            memcpy(tablet_usages, report + 3, sizeof(tablet_usages));
            if (!relay_shortcuts(keyboard, tablet_usages, pen_buttons, shortcuts, count, pressed))
                return 1;
            struct input_event events[] = {
                {.type = EV_KEY, .code = BTN_STYLUS,
                 .value = shortcuts[PEN_BUTTON_1].key == 0 &&
                          ((pen_buttons & 2u) || memchr(tablet_usages, shortcuts[PEN_BUTTON_1].usage, 5))},
                {.type = EV_KEY, .code = BTN_STYLUS2,
                 .value = shortcuts[PEN_BUTTON_2].key == 0 &&
                          ((pen_buttons & 4u) || memchr(tablet_usages, shortcuts[PEN_BUTTON_2].usage, 5))},
                {.type = EV_SYN, .code = SYN_REPORT},
            };
            if (!write_events(output, events, sizeof(events) / sizeof(events[0])))
                return 1;
            continue;
        }
        if (size != 8 || report[0] != 0x05)
            continue;

        bool proximity = (report[1] & 0x40) != 0;
        bool tip = proximity && (report[1] & 1) != 0;
        unsigned int buttons = proximity ? report[1] & 6u : 0;
        if (buttons != pen_buttons) {
            pen_buttons = buttons;
            if (!relay_shortcuts(keyboard, tablet_usages, pen_buttons, shortcuts, count, pressed))
                return 1;
        }
        int raw_x = (int)limited(le16(report + 2), PEN_COORDINATE_MAX);
        int raw_y = (int)limited(le16(report + 4), PEN_COORDINATE_MAX);
        int x = settings->swap_axes ? raw_y : raw_x;
        int y = settings->swap_axes ? raw_x : raw_y;
        if (settings->invert_x)
            x = PEN_COORDINATE_MAX - x;
        if (settings->invert_y)
            y = PEN_COORDINATE_MAX - y;
        int pressure = tip ? (int)limited(le16(report + 6), (unsigned int)settings->pressure_max) : 0;
        pressure = pressure <= settings->pressure_min ? 0 :
                   (pressure - settings->pressure_min) * PEN_PRESSURE_MAX /
                   (settings->pressure_max - settings->pressure_min);
        struct input_event events[] = {
            {.type = EV_KEY, .code = BTN_TOUCH, .value = tip},
            {.type = EV_ABS, .code = ABS_X, .value = x},
            {.type = EV_ABS, .code = ABS_Y, .value = y},
            {.type = EV_ABS, .code = ABS_PRESSURE, .value = pressure},
            {.type = EV_KEY, .code = BTN_STYLUS,
             .value = shortcuts[PEN_BUTTON_1].key == 0 &&
                      ((buttons & 2u) || memchr(tablet_usages, shortcuts[PEN_BUTTON_1].usage, 5))},
            {.type = EV_KEY, .code = BTN_STYLUS2,
             .value = shortcuts[PEN_BUTTON_2].key == 0 &&
                      ((buttons & 4u) || memchr(tablet_usages, shortcuts[PEN_BUTTON_2].usage, 5))},
            {.type = EV_KEY, .code = BTN_TOOL_PEN, .value = proximity},
            {.type = EV_SYN, .code = SYN_REPORT},
        };
        if (!write_events(output, events, sizeof(events) / sizeof(events[0])))
            return 1;
    }
}

static int run_driver(int source, const char *config)
{
    struct shortcut shortcuts[SHORTCUT_COUNT] = {
        {"top-left",     0x56, KEY_KPMINUS, 1},
        {"top-right",    0x57, KEY_KPPLUS,  1},
        {"middle-left",  0x2f, KEY_LEFTBRACE,  0},
        {"middle-right", 0x30, KEY_RIGHTBRACE, 0},
        {"bottom-left",  0x2b, KEY_TAB,   0},
        {"bottom-right", 0x2c, KEY_SPACE, 0},
        [PEN_BUTTON_1] = {"pen-1", 0x1c, 0, 0},
        [PEN_BUTTON_2] = {"pen-2", 0x1d, 0, 0},
    };
    size_t shortcut_count = sizeof(shortcuts) / sizeof(shortcuts[0]);
    struct pen_settings settings = {
        .swap_axes = 1, .invert_x = 1, .pressure_max = PEN_PRESSURE_MAX,
    };
    if (!load_config(config, &settings, shortcuts, shortcut_count))
        return 1;

    char tablet[256] = {0};
    if (ioctl(source, HIDIOCGRAWPHYS(sizeof(tablet) - 1), tablet) < 0) {
        perror("read HID physical path");
        return 1;
    }
    char *interface = strrchr(tablet, '/');
    if (interface == NULL || strcmp(interface, "/input2") != 0) {
        fputs("The driver requires T605 USB interface 2.\n", stderr);
        return 1;
    }
    *interface = '\0';

    int output = open("/dev/uinput", O_WRONLY);
    if (output < 0) {
        perror("/dev/uinput");
        return 1;
    }
    int keyboard = open("/dev/uinput", O_WRONLY);
    if (keyboard < 0) {
        perror("/dev/uinput for shortcuts");
        close(output);
        return 1;
    }
    glob_t paths = {0};
    int status = glob("/sys/class/input/event*/device/phys", 0, NULL, &paths);
    int *grabs = status == 0 ? calloc(paths.gl_pathc, sizeof(*grabs)) : NULL;
    int result = 1;
    if (grabs == NULL) {
        fputs("Could not enumerate physical input devices.\n", stderr);
    } else if (!setup_pen(output, settings.swap_axes)) {
        perror("create virtual pen");
    } else if (!setup_shortcuts(keyboard, shortcuts, shortcut_count)) {
        perror("create virtual shortcuts");
    } else {
        size_t count = 0;
        if (grab_tablet_inputs(&paths, tablet, grabs, &count)) {
            puts("T605 virtual pen active. Press Ctrl+C to stop.");
            fflush(stdout);
            result = relay_pen(source, output, keyboard, &settings, shortcuts, shortcut_count);
        } else {
            fputs("Could not grab the T605 physical input devices.\n", stderr);
        }
        ioctl(keyboard, UI_DEV_DESTROY);
        ioctl(output, UI_DEV_DESTROY);
        while (count > 0)
            close(grabs[--count]);
    }
    free(grabs);
    globfree(&paths);
    close(keyboard);
    close(output);
    return result;
}

static void usage(FILE *stream, const char *program)
{
    fprintf(stream, "Usage: %s run [--config FILE] [/dev/hidrawN]\n"
                    "       %s {capture|capture-buttons|capture-raw} [/dev/hidrawN]\n",
            program, program);
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        usage(stdout, argv[0]);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "enable-full-area") == 0) {
        fputs("Full-area switching is disabled because it stops T605 pen input.\n"
              "Unplug and reconnect the tablet, then run capture.\n", stderr);
        return 1;
    }
    bool run = argc >= 2 && strcmp(argv[1], "run") == 0;
    bool buttons = argc >= 2 && strcmp(argv[1], "capture-buttons") == 0;
    bool raw = argc >= 2 && strcmp(argv[1], "capture-raw") == 0;
    const char *config = NULL;
    int node_arg = 2;
    if (run && argc >= 4 &&
        (strcmp(argv[2], "--config") == 0 || strcmp(argv[2], "--shortcuts") == 0)) {
        config = argv[3];
        node_arg = 4;
    }
    if (argc < 2 || argc > node_arg + 1 ||
        (argc > node_arg && argv[node_arg][0] == '-') ||
        (!run && !buttons && !raw && strcmp(argv[1], "capture") != 0)) {
        usage(stderr, argv[0]);
        return 2;
    }

    char detected_node[64];
    const char *node = argv[node_arg];
    if (node == NULL) {
        if (!find_interface2(detected_node, sizeof(detected_node)))
            return 1;
        node = detected_node;
    }
    int fd = open(node, O_RDONLY);
    if (fd < 0) {
        int error = errno;
        perror(node);
        if (node == detected_node && error == ENOENT)
            fputs("T605 found in /sys, but its device file is missing. Run from a desktop terminal.\n",
                  stderr);
        return 1;
    }

    int result = 1;
    struct hidraw_devinfo info = {0};
    char name[256] = {0};
    
    if (ioctl(fd, HIDIOCGRAWINFO, &info) < 0) {
        perror("read HID device information");
    } else if (info.bustype != BUS_USB || info.vendor != 0x08f2 ||
               info.product != 0x6811) {
        fputs("Expected a USB tablet with ID 08f2:6811.\n", stderr);
    } else if (ioctl(fd, HIDIOCGRAWNAME(sizeof(name) - 1), name) < 0) {
        perror("read HID device name");
    } else if (strstr(name, "[T605]") == NULL) {
        fprintf(stderr, "Expected the T605, found %s.\n", name);
    } else {
        enum capture_mode mode = raw ? CAPTURE_RAW : buttons ? CAPTURE_BUTTONS : CAPTURE_PEN;
        result = run ? run_driver(fd, config) : capture(fd, mode);
    }

    close(fd);
    return result;
}
