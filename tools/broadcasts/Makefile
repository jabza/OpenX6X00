# Host test of the Broadcasts app's lists (src/broadcasts.c, src/special_stations.c): on lists of its own, on the EiBi
# list, the special stations and the local ones the image ships (broadcasts_test.c). `make` builds it and runs it;
# `make bench`: the times alone, also on the radio. src/countries.c's headers want LVGL beside src/ (band_plan.h).
TOP    := ../..
SRC    := $(TOP)/src
LVGL   ?= $(TOP)/lvgl
CFLAGS := -std=gnu11 -Wall -Wextra -O2 -g -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE \
          -DBOARD_DATA='"."' -DSPECIAL_STATIONS_FILE='"special.csv"' -DBOARD_SHARE='"$(TOP)/rootfs/usr/share/x6100"' \
          -I $(TOP) -I $(SRC) -I $(SRC)/cfg -isystem $(LVGL)
C      := $(SRC)/broadcasts.c $(SRC)/special_stations.c $(SRC)/broadcast_db.c $(SRC)/local_stations.c $(SRC)/countries.c \
          $(SRC)/qth/qth.c $(SRC)/sun.c

all: test

broadcasts_test: broadcasts_test.c $(C) $(SRC)/broadcasts.h $(SRC)/special_stations.h $(SRC)/broadcast_db.h \
                 $(SRC)/local_stations.h
	$(CC) $(CFLAGS) -o $@ broadcasts_test.c $(C) -lm -lpthread

test: broadcasts_test
	./broadcasts_test

bench: broadcasts_test
	./broadcasts_test bench

clean:
	rm -f broadcasts_test broadcast.csv special.csv

.PHONY: all test bench clean
