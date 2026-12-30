# Host test of the filter presets (src/filter_presets.h, DFL 2:2): `make` builds it and runs it. Every mode's three
# against what the mode takes (settings_manager.cpp, filter_low_validate() and filter_high_max()) and Filter reset's.
TOP      := ../..
SRC      := $(TOP)/src
CFLAGS   := -std=gnu11 -O1 -g -Wall -Wextra -I $(SRC)

all: test

filter_presets_test: filter_presets_test.c $(SRC)/filter_presets.h
	$(CC) $(CFLAGS) -o $@ filter_presets_test.c

test: filter_presets_test
	./filter_presets_test

clean:
	rm -f filter_presets_test

.PHONY: all test clean
