CFLAGS ?= -O2 -Wall -Wextra -Wpedantic

all: t605

t605: t605.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

.PHONY: all
