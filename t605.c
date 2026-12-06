#include "driver.h"
#include "tablet.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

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

    int fd = tablet_open(argv[node_arg]);
    if (fd < 0)
        return 1;
    enum capture_mode mode = raw ? CAPTURE_RAW : buttons ? CAPTURE_BUTTONS : CAPTURE_PEN;
    int result = run ? driver_run(fd, config) : tablet_capture(fd, mode);

    close(fd);
    return result;
}
