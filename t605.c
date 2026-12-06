#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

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

static int enable_full_area(int fd) {
    char physical_path[256] = {0};
    if (ioctl(fd, HIDIOCGRAWPHYS(sizeof(physical_path) - 1), physical_path) < 0) {
        perror("read HID physical path");
        return 1;
    }
    const char *interface = strrchr(physical_path, '/');
    if (interface == NULL || strcmp(interface, "/input2") != 0) {
        fputs("Use the tablet's USB interface 2 for full-area mode.\n", stderr);
        return 1;
    }

    /* Feature report 8 sequence documented by DIGImend's 10moons probe. */
    unsigned char reports[][8] = {
        {0x08, 0x04, 0x1d, 0x01, 0xff, 0xff, 0x06, 0x2e},
        {0x08, 0x03, 0x00, 0xff, 0xf0, 0x00, 0xff, 0xf0},
        {0x08, 0x06, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00},
        {0x08, 0x03, 0x00, 0xff, 0xf0, 0x00, 0xff, 0xf0},
    };
    for (size_t i = 0; i < sizeof(reports) / sizeof(reports[0]); ++i) {
        int sent = ioctl(fd, HIDIOCSFEATURE(sizeof(reports[i])), reports[i]);
        if (sent != (int)sizeof(reports[i])) {
            if (sent < 0)
                perror("send HID feature report");
            else
                fprintf(stderr, "Short HID feature report (%d bytes)\n", sent);
            fprintf(stderr, "Stopped at report %zu. Reconnect before retrying.\n", i + 1);
            return 1;
        }
    }
    puts("Feature reports sent. Test the pen across the tablet surface.");
    return 0;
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

static void usage(FILE *stream, const char *program)
{
    fprintf(stream, "Usage: %s capture /dev/hidrawN\n"
                    "       %s enable-full-area [/dev/hidrawN]\n", program, program);
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        usage(stdout, argv[0]);
        return 0;
    }
    bool enable = argc >= 2 && strcmp(argv[1], "enable-full-area") == 0;
    if ((!enable || argc != 2) &&
        (argc != 3 || (!enable && strcmp(argv[1], "capture") != 0))) {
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
    int fd = open(node, enable ? O_RDWR : O_RDONLY);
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
        result = enable ? enable_full_area(fd) : capture(fd);
    }

    close(fd);
    return result;
}
