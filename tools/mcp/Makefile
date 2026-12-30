# Host tests of the radio's MCP server (Remote > MCP), on a PC: `make`.
# mcp_test.py: the web server's side (webserver mcp_server.py) through bottle's WSGI app with a stand-in GUI on the
# configurator socket: pairing, keys, both ages of the protocol, the tools and what they may send to the GUI.
# mcp_info_test.py: the same for what is stored on the radio and its own state (mcp_info.py), with files made for it.
# mcp_listen_test.py: listening, watching, scanning and recording (mcp_listen.py) with made-up decodes, and the links to
# files (mcp_files.py). About a minute.
# signal_test.c: src/mcp_signal.c, what a signal is by its measures, on signals made here with noise. DEPS: a folder
# with lib/libliquid.a and include/liquid, host/build.sh's unless given.
# morse_test.cpp: src/mcp_morse.cpp, seven Morse stations at once in noise, and what that costs.
# picture_test.c: src/mcp_picture.c, a received picture as a small JPEG (libpng and libjpeg of the PC). It leaves its
# program and pictures here, which git ignores.
# tunnel_test.py: rootfs/usr/sbin/x6100-tunnel with a stand-in for Cloudflare's program and its download. As root it
# also runs it shut in, as the radio does; as another user it says what it skipped.
# ear_test.py (make ears): each decoder of src/mcp_ear_modes.c on a signal from the radio's own encoders, with the whole
# GUI linked. BUILD: a host build of it (host/build.sh).
# no_tx.py: src/mcp_*.c and what the web server asks them for, by name: nothing that transmits.
# BOTTLE: a folder with bottle.py, as in tools/wavelog_live.
TOP    := ../..
BOTTLE ?= $(patsubst %/,%,$(dir $(firstword $(wildcard \
              $(TOP)/../AetherX6200Buildroot/build/build/python-bottle-*/bottle.py \
              $(TOP)/../AetherX6100Buildroot/build/build/python-bottle-*/bottle.py))))

SRC    := $(TOP)/src
PICTURE := $(SRC)/mcp_picture.c $(SRC)/sstv/sstv_png.c $(SRC)/wefax/thumb.c

BUILD  ?= $(TOP)/build-host
DEPS   ?= $(BUILD)/deps

test: picture_test signal_test morse_test
	python3 -I -B no_tx.py
	BOTTLE=$(if $(BOTTLE),$(abspath $(BOTTLE))) python3 -I -B mcp_test.py
	BOTTLE=$(if $(BOTTLE),$(abspath $(BOTTLE))) python3 -I -B mcp_info_test.py
	BOTTLE=$(if $(BOTTLE),$(abspath $(BOTTLE))) python3 -I -B mcp_listen_test.py
	python3 -I -B tunnel_test.py
	./picture_test .
	./signal_test
	./morse_test

ears:
	python3 ear_test.py $(abspath $(BUILD))

picture_test: picture_test.c $(PICTURE) $(SRC)/mcp_picture.h
	$(CC) -std=gnu11 -D_GNU_SOURCE -O1 -g -Wall -Wextra -I$(SRC) -o $@ picture_test.c $(PICTURE) -lpng -ljpeg -lpthread -lm

signal_test: signal_test.c $(SRC)/mcp_signal.c $(SRC)/mcp_signal.h
	$(CC) -std=gnu11 -D_GNU_SOURCE -O2 -Wall -Wextra -I$(DEPS)/include -o $@ signal_test.c $(SRC)/mcp_signal.c \
		$(SRC)/cJSON.c -L$(DEPS)/lib -lliquid -lm -Wl,-rpath,$(DEPS)/lib

CW     := $(wildcard $(SRC)/cw_decoder/*.cpp)

morse_test: morse_test.cpp $(SRC)/mcp_morse.cpp $(SRC)/mcp_morse.h $(CW)
	$(CC) -O2 -I$(SRC)/cw_decoder -c -o morse_code.o $(SRC)/cw_decoder/morse_code.c
	$(CXX) -std=gnu++17 -O2 -Wall -Wextra -I$(SRC) -I$(SRC)/cw_decoder -I$(DEPS)/include -o $@ morse_test.cpp \
		$(SRC)/mcp_morse.cpp $(CW) morse_code.o -L$(DEPS)/lib -lliquid -lm -Wl,-rpath,$(DEPS)/lib

.PHONY: test ears
