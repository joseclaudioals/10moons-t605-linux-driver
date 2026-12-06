#include "config.h"

#include <errno.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool load_config(const char *path, struct pen_settings *pen,
                 struct shortcut shortcuts[SHORTCUT_COUNT])
{
    static const struct shortcut defaults[SHORTCUT_COUNT] = {
        {"top-left",     0x56, KEY_KPMINUS, 1},
        {"top-right",    0x57, KEY_KPPLUS,  1},
        {"middle-left",  0x2f, KEY_LEFTBRACE,  0},
        {"middle-right", 0x30, KEY_RIGHTBRACE, 0},
        {"bottom-left",  0x2b, KEY_TAB,   0},
        {"bottom-right", 0x2c, KEY_SPACE, 0},
        [PEN_BUTTON_1] = {"pen-1", 0x1c, 0, 0},
        [PEN_BUTTON_2] = {"pen-2", 0x1d, 0, 0},
    };
    *pen = (struct pen_settings){
        .swap_axes = 1,
        .invert_x = 1,
        .pressure_max = PEN_PRESSURE_MAX,
    };
    memcpy(shortcuts, defaults, sizeof(defaults));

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
        while (button < SHORTCUT_COUNT && strcmp(shortcuts[button].name, name) != 0)
            ++button;
        if (*key_end || *mask_end || button == SHORTCUT_COUNT || seen[button] ||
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
