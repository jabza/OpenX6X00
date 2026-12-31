# Host test of the CW decoder's box over the waterfall: when it is there (src/cw_box.h) and how it blends over the
# frame's see-through part (src/glass_over.h): `make` builds it and runs it. LVGL's headers beside src/ (LVGL)
TOP    := ../..
SRC    := $(TOP)/src
LVGL   ?= $(TOP)/lvgl
CFLAGS := -std=gnu11 -O1 -g -Wall -Wextra -Wno-comment -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE \
          -I $(TOP) -I $(SRC) -I $(TOP)/tools/cw_box/inc -isystem $(LVGL)

test: cw_box_test
	./cw_box_test

cw_box_test: cw_box_test.c $(SRC)/cw_box.h $(SRC)/glass_over.h
	mkdir -p inc && ln -sfn $(abspath $(LVGL)) inc/lvgl
	$(CC) $(CFLAGS) -o $@ cw_box_test.c

clean:
	rm -rf cw_box_test inc

.PHONY: test clean
