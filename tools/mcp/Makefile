# Host tests of the radio's MCP server (Remote > Claude), on a PC: `make`.
# mcp_test.py: the web server's side (webserver mcp_server.py) through bottle's WSGI app with a stand-in GUI on the
# configurator socket: pairing, keys, both ages of the protocol, the tools and what they may send to the GUI.
# tunnel_test.py: rootfs/usr/sbin/x6100-tunnel with a stand-in for Cloudflare's program and its download. As root it
# also runs it shut in, as the radio does; as another user it says what it skipped.
# no_tx.py: src/mcp_radio.c, what it names: nothing that transmits.
# BOTTLE: a folder with bottle.py, as in tools/wavelog_live.
TOP    := ../..
BOTTLE ?= $(patsubst %/,%,$(dir $(firstword $(wildcard \
              $(TOP)/../AetherX6200Buildroot/build/build/python-bottle-*/bottle.py \
              $(TOP)/../AetherX6100Buildroot/build/build/python-bottle-*/bottle.py))))

test:
	python3 -I -B no_tx.py
	BOTTLE=$(if $(BOTTLE),$(abspath $(BOTTLE))) python3 -I -B mcp_test.py
	python3 -I -B tunnel_test.py

.PHONY: test
