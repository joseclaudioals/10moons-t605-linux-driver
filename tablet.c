#include "tablet.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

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

int tablet_open(const char *node)
{
    char detected_node[64];
    if (node == NULL) {
        if (!find_interface2(detected_node, sizeof(detected_node)))
            return -1;
        node = detected_node;
    }
    int fd = open(node, O_RDONLY);
    if (fd < 0) {
        int error = errno;
        perror(node);
        if (node == detected_node && error == ENOENT)
            fputs("T605 found in /sys, but its device file is missing. Run from a desktop terminal.\n",
                  stderr);
        return -1;
    }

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
        return fd;
    }

    close(fd);
    return -1;
}

bool tablet_get_parent_path(int fd, char tablet[static TABLET_PHYSICAL_PATH_SIZE])
{
    memset(tablet, 0, TABLET_PHYSICAL_PATH_SIZE);
    if (ioctl(fd, HIDIOCGRAWPHYS(TABLET_PHYSICAL_PATH_SIZE - 1), tablet) < 0) {
        perror("read HID physical path");
        return false;
    }
    char *interface = strrchr(tablet, '/');
    if (interface == NULL || strcmp(interface, "/input2") != 0) {
        fputs("The driver requires T605 USB interface 2.\n", stderr);
        return false;
    }
    *interface = '\0';

    return true;
}

static unsigned int read_le16(const unsigned char *bytes)
{
    return bytes[0] | ((unsigned int)bytes[1] << 8);
}

bool tablet_decode_pen_report(const unsigned char *report, size_t size,
                              struct tablet_pen_report *pen)
{
    bool full = size == 10 && report[0] == 0x09;
    bool compact = size == 8 && report[0] == 0x05;
    if (!full && !compact)
        return false;

    *pen = (struct tablet_pen_report){
        .x = read_le16(report + 2),
        .y = read_le16(report + 4),
        .pressure = read_le16(report + 6),
        .barrel_buttons = report[1] & (TABLET_BARREL_1 | TABLET_BARREL_2),
        .proximity = (report[1] & 0x40) != 0,
        .tip = (report[1] & 1) != 0,
        .has_tilt = full,
    };
    if (full) {
        pen->tilt_x = report[8] < 128 ? report[8] : report[8] - 256;
        pen->tilt_y = report[9] < 128 ? report[9] : report[9] - 256;
    }
    return true;
}

bool tablet_decode_keyboard_report(const unsigned char *report, size_t size,
                                   struct tablet_keyboard_report *keyboard)
{
    if (size != 8 || report[0] != 0x02)
        return false;

    memcpy(keyboard->usages, report + 3, sizeof(keyboard->usages));
    return true;
}

bool tablet_keyboard_has_usage(const struct tablet_keyboard_report *keyboard,
                               unsigned char usage)
{
    return memchr(keyboard->usages, usage, sizeof(keyboard->usages)) != NULL;
}

int tablet_capture(int fd, enum capture_mode mode)
{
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

        if (mode != CAPTURE_PEN) {
            /* Interface 2 describes vendor, keyboard and consumer reports. */
            if (mode == CAPTURE_BUTTONS &&
                report[0] != 0x01 && report[0] != 0x02 && report[0] != 0x04)
                continue;
            printf("id=%02x bytes=", report[0]);
            for (ssize_t i = 1; i < size; ++i)
                printf("%s%02x", i == 1 ? "" : " ", report[i]);
        } else {
            struct tablet_pen_report pen;
            if (!tablet_decode_pen_report(report, (size_t)size, &pen))
                continue;
            printf("id=%02x x=%u y=%u pressure=%u proximity=%u tip=%u barrel1=%u barrel2=%u",
                   report[0], pen.x, pen.y, pen.pressure, (unsigned int)pen.proximity,
                   (unsigned int)pen.tip, (unsigned int)((pen.barrel_buttons & TABLET_BARREL_1) != 0),
                   (unsigned int)((pen.barrel_buttons & TABLET_BARREL_2) != 0));
            if (pen.has_tilt)
                printf(" tilt_x=%d tilt_y=%d", pen.tilt_x, pen.tilt_y);
        }

        putchar('\n');
        if (fflush(stdout) == EOF) {
            perror("write capture");
            return 1;
        }
    }
}
