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
