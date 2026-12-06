CFLAGS ?= -O2 -Wall -Wextra -Wpedantic

all: t605

t605: t605.c config.c config.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

.PHONY: all
