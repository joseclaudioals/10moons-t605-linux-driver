#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

enum { PEN_COORDINATE_MAX = 4096 };

static unsigned int le16(const unsigned char *bytes){ return bytes[0] | ((unsigned int)bytes[1] << 8);}

static int capture(int fd){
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

/* Keep the physical pointer devices quiet while the virtual pen is active. */
static bool grab_pointers(const glob_t *paths, const char *tablet, int *grabs,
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
        if (!pointer) {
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

static bool setup_pen(int fd)
{
    struct uinput_setup device = {
        .id = {.bustype = BUS_VIRTUAL, .version = 1},
        .name = "T605 Virtual Pen",
    };
    const unsigned int keys[] = {BTN_TOOL_PEN, BTN_TOUCH, BTN_STYLUS, BTN_STYLUS2};
    const struct uinput_abs_setup axes[] = {
        {.code = ABS_X, .absinfo = {.maximum = PEN_COORDINATE_MAX, .resolution = 52}},
        {.code = ABS_Y, .absinfo = {.maximum = PEN_COORDINATE_MAX, .resolution = 77}},
        {.code = ABS_PRESSURE, .absinfo = {.maximum = 2047}},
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

static int relay_pen(int source, int output)
{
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
        if (size != 8 || report[0] != 0x05)
            continue;

        bool proximity = (report[1] & 0x40) != 0;
        bool tip = proximity && (report[1] & 1) != 0;
        unsigned int raw_x = limited(le16(report + 2), PEN_COORDINATE_MAX);
        unsigned int raw_y = limited(le16(report + 4), PEN_COORDINATE_MAX);
        struct input_event events[] = {
            {.type = EV_KEY, .code = BTN_TOUCH, .value = tip},
            {.type = EV_ABS, .code = ABS_X, .value = PEN_COORDINATE_MAX - raw_y},
            {.type = EV_ABS, .code = ABS_Y, .value = raw_x},
            {.type = EV_ABS, .code = ABS_PRESSURE,
             .value = tip ? limited(le16(report + 6), 2047) : 0},
            {.type = EV_KEY, .code = BTN_STYLUS, .value = proximity && (report[1] & 2)},
            {.type = EV_KEY, .code = BTN_STYLUS2, .value = proximity && (report[1] & 4)},
            {.type = EV_KEY, .code = BTN_TOOL_PEN, .value = proximity},
            {.type = EV_SYN, .code = SYN_REPORT},
        };
        ssize_t written;
        do {
            written = write(output, events, sizeof(events));
        } while (written < 0 && errno == EINTR);
        if (written != (ssize_t)sizeof(events)) {
            if (written < 0)
                perror("write virtual pen");
            else
                fputs("Short write to virtual pen.\n", stderr);
            return 1;
        }
    }
}

static int run_driver(int source)
{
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
    glob_t paths = {0};
    int status = glob("/sys/class/input/event*/device/phys", 0, NULL, &paths);
    int *grabs = status == 0 ? calloc(paths.gl_pathc, sizeof(*grabs)) : NULL;
    int result = 1;
    if (grabs == NULL) {
        fputs("Could not enumerate physical input devices.\n", stderr);
    } else if (!setup_pen(output)) {
        perror("create virtual pen");
    } else {
        size_t count = 0;
        if (grab_pointers(&paths, tablet, grabs, &count)) {
            puts("T605 virtual pen active with landscape mapping. Press Ctrl+C to stop.");
            fflush(stdout);
            result = relay_pen(source, output);
        } else {
            fputs("Could not grab the T605 physical pointer.\n", stderr);
        }
        ioctl(output, UI_DEV_DESTROY);
        while (count > 0)
            close(grabs[--count]);
    }
    free(grabs);
    globfree(&paths);
    close(output);
    return result;
}

static void usage(FILE *stream, const char *program)
{
    fprintf(stream, "Usage: %s {run|capture} [/dev/hidrawN]\n", program);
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
    if (argc < 2 || argc > 3 || (!run && strcmp(argv[1], "capture") != 0)) {
        usage(stderr, argv[0]);
        return 2;
    }

    char detected_node[64];
    const char *node = argv[2];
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
        result = run ? run_driver(fd) : capture(fd);
    }

    close(fd);
    return result;
}
