# Host tests of the local broadcast stations: src/local_stations.c on the list the image ships and on lists of its own
# (local_stations_test.c), and make_list.py, which makes that list, on made-up files of the FCC's and Ofcom's form
# (make_list_test.py). `make` builds and runs them; `make bench`: the times alone, also on the radio.
SRC    := ../../src
CFLAGS := -std=gnu11 -Wall -Wextra -O2 -g -I $(SRC) -DBOARD_SHARE='"../../rootfs/usr/share/x6100"'

all: test

local_stations_test: local_stations_test.c $(SRC)/local_stations.c $(SRC)/local_stations.h $(SRC)/qth/qth.c $(SRC)/sun.c
	$(CC) $(CFLAGS) -o $@ local_stations_test.c $(SRC)/qth/qth.c $(SRC)/sun.c -lm -lpthread

test: local_stations_test
	./local_stations_test
	python3 -I -B make_list_test.py

bench: local_stations_test
	./local_stations_test bench

clean:
	rm -f local_stations_test test_list.csv

.PHONY: all test bench clean
