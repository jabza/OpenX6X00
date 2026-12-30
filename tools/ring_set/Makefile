# Host test of the X6200's second MFK ring on a window's control (src/ring_set.c): `make` builds it and runs it. The
# real ring_set.c, compiled as the PC build compiles it, on the PC build's LVGL (LVGL_LIB, as host/build.sh leaves it
# in build-host/lib) and its real switch, slider, number box and dropdown. LVGL's headers beside src/ (LVGL). See
# ring_set_test.c for the cases.
TOP      := ../..
SRC      := $(TOP)/src
DEPS     ?= $(TOP)/build-host/deps
LVGL     ?= $(TOP)/lvgl
LVGL_LIB ?= $(TOP)/build-host/lib/liblvgl.a
DEFS     := -DHOST_BUILD=1 -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -DLV_DRAW_NEON=0
INC      := -I $(TOP) -I $(SRC) -I $(DEPS)/include -isystem $(LVGL)
GC       := -ffunction-sections -fdata-sections
# The GUI's file as the PC build has it, without its warnings; the test's own file with them
GUI      := -std=gnu11 -O1 -g -pthread $(DEFS) $(INC) $(GC)
CFLAGS   := $(GUI) -Wall -Wextra -Wno-comment

all: test

build/ring_set.o: $(SRC)/ring_set.c $(SRC)/ring_set.h
	mkdir -p build && $(CC) $(GUI) -c -o $@ $<

ring_set_test: ring_set_test.c build/ring_set.o $(LVGL_LIB)
	$(CC) $(CFLAGS) -o $@ ring_set_test.c build/ring_set.o $(LVGL_LIB) -Wl,--gc-sections -lm -pthread

test: ring_set_test
	./ring_set_test

clean:
	rm -rf ring_set_test build

.PHONY: all test clean
