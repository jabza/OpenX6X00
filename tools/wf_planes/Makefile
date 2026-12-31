# Host test of the plane under the GUI, where the spectrum and the waterfall are drawn directly (lv_drivers/display/
# drm.c): `make` builds it and runs it. The real drm.c is compiled into the test for the PC with the planes' code in
# (USE_DRM=1); libdrm's calls are the test's, which show the buffer committed, so what the panel shows after each commit
# is compared with what was last drawn. Needs libdrm's headers (pkg-config libdrm) and the PC build's LVGL (LVGL_LIB,
# as host/build.sh leaves it in build-host/lib). See wf_planes_test.c for the cases.
TOP      := ../..
SRC      := $(TOP)/src
LVGL     ?= $(TOP)/lvgl
LVGL_LIB ?= $(TOP)/build-host/lib/liblvgl.a
DEFS     := -DHOST_BUILD=1 -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -DUSE_DRM=1 -DUSE_FBDEV=0 -DUSE_SDL=0
INC      := -I $(TOP) -I $(SRC) -isystem $(LVGL) $(shell pkg-config --cflags libdrm)
CFLAGS   := -std=gnu11 -O2 -g $(DEFS) $(INC) -ffunction-sections -fdata-sections

all: test

wf_planes_test: wf_planes_test.c $(TOP)/lv_drivers/display/drm.c $(TOP)/lv_drivers/display/drm.h $(SRC)/board.h $(LVGL_LIB)
	$(CC) $(CFLAGS) -o $@ wf_planes_test.c $(LVGL_LIB) -Wl,--gc-sections -lm -pthread

test: wf_planes_test
	./wf_planes_test

clean:
	rm -f wf_planes_test

.PHONY: all test clean
