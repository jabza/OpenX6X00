#!/usr/bin/env python3
"""src/mcp_radio.c is all the GUI does for the MCP server, and it never transmits: of what it names, only the questions
whether the radio transmits have to do with it. A name is added to ASKS after a look at what it does. src/cfg_socket.cpp
hands it the rx_ requests, and those answer nothing but this file and the lists."""
import os
import re
import sys

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "src")
ASKS = {"ctl_transmitting", "radio_get_ptt", "radio_get_modem", "tx_player_busy", "vnet_status", "vnet_status_t",
        "ctx"}
WORDS = re.compile(r"tx|ptt|atu(?!s)|tuner|pwr|power|swr|vox|keyer|keying|key_down|transmit|modem|mic_|beacon|cq_",
                   re.I)
NOT_CODE = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:[^"\\\n]|\\.)*"|\'(?:[^\'\\\n]|\\.)*\'|#include[^\n]*', re.S)

with open(os.path.join(SRC, "mcp_radio.c")) as f:
    code = NOT_CODE.sub(" ", f.read())
names = set(re.findall(r"[A-Za-z_]\w*", code))
found = sorted(n for n in names if WORDS.search(n) and n not in ASKS)
sets = sorted(n for n in names if re.match(r"(radio|ctl|tx|vnet)_\w*(set|start|send|play|switch|on)\b", n))
print("names to do with transmitting:", ", ".join(sorted(n for n in names if WORDS.search(n))) or "none")
print("radio calls that set:", ", ".join(sets) or "none")
if found:
    sys.exit("FAIL: new here: " + ", ".join(found))
print("OK: src/mcp_radio.c only asks whether the radio transmits")
