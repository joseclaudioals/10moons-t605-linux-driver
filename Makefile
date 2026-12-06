CFLAGS ?= -O2 -Wall -Wextra -Wpedantic

all: t605

t605: t605.c driver.c driver.h config.c config.h tablet.c tablet.h virtual_input.c virtual_input.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

.PHONY: all
