#ifndef T605_TABLET_H
#define T605_TABLET_H

#include <stdbool.h>

enum { TABLET_PHYSICAL_PATH_SIZE = 256 };

/* Open an explicit device node, or discover the pen interface if node is NULL. */
int tablet_open(const char *node);

/* Return the USB path without the interface suffix for grouping evdev nodes. */
bool tablet_get_parent_path(int fd, char tablet[static TABLET_PHYSICAL_PATH_SIZE]);

enum capture_mode { CAPTURE_PEN, CAPTURE_BUTTONS, CAPTURE_RAW };

int tablet_capture(int fd, enum capture_mode mode);

static inline unsigned int tablet_read_le16(const unsigned char *bytes)
{
    return bytes[0] | ((unsigned int)bytes[1] << 8);
}

#endif
