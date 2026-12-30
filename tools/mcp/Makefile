# Host tests of the radio's MCP server (Remote > Claude), on a PC: `make`.
# mcp_test.py: the web server's side (webserver mcp_server.py) through bottle's WSGI app with a stand-in GUI on the
# configurator socket: pairing, keys, both ages of the protocol, the tools and what they may send to the GUI.
# mcp_info_test.py: the same for what is stored on the radio and its own state (mcp_info.py), with files made for it.
# picture_test.c: src/mcp_picture.c, a received picture as a small JPEG (libpng and libjpeg of the PC). It leaves its
# program and pictures here, which git ignores.
# tunnel_test.py: rootfs/usr/sbin/x6100-tunnel with a stand-in for Cloudflare's program and its download. As root it
# also runs it shut in, as the radio does; as another user it says what it skipped.
# no_tx.py: src/mcp_radio.c, mcp_info.c and mcp_picture.c, what they name: nothing that transmits.
# BOTTLE: a folder with bottle.py, as in tools/wavelog_live.
TOP    := ../..
BOTTLE ?= $(patsubst %/,%,$(dir $(firstword $(wildcard \
              $(TOP)/../AetherX6200Buildroot/build/build/python-bottle-*/bottle.py \
              $(TOP)/../AetherX6100Buildroot/build/build/python-bottle-*/bottle.py))))

SRC    := $(TOP)/src
PICTURE := $(SRC)/mcp_picture.c $(SRC)/sstv/sstv_png.c $(SRC)/wefax/thumb.c

test: picture_test
	python3 -I -B no_tx.py
	BOTTLE=$(if $(BOTTLE),$(abspath $(BOTTLE))) python3 -I -B mcp_test.py
	BOTTLE=$(if $(BOTTLE),$(abspath $(BOTTLE))) python3 -I -B mcp_info_test.py
	python3 -I -B tunnel_test.py
	./picture_test .

picture_test: picture_test.c $(PICTURE) $(SRC)/mcp_picture.h
	$(CC) -std=gnu11 -D_GNU_SOURCE -O1 -g -Wall -Wextra -I$(SRC) -o $@ picture_test.c $(PICTURE) -lpng -ljpeg -lpthread -lm

.PHONY: test
