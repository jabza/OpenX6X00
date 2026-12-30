#!/usr/bin/env python3
"""src/mcp_radio.c, src/mcp_info.c and src/mcp_picture.c are all the GUI does for the MCP server, and they never
transmit: of what they name, only the questions whether the radio transmits, and what it runs on, have to do with it. A
name is added to ASKS after a look at what it does. src/cfg_socket.cpp hands them the rx_ requests, and those answer
nothing but these files and the lists. webserver mcp_info.py has one request that changes something, disp_set, for the
options of its DISPLAY."""
import ast
import os
import re
import sys

TOP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
RADIO = "mcp_radio.c"
ASKS = {RADIO: {"ctl_transmitting", "radio_get_ptt", "radio_get_modem", "tx_player_busy", "vnet_status",
                "vnet_status_t", "ctx"},
        "mcp_info.c": {"ctl_transmitting", "clock_power_get", "radio_external_power", "powered"},
        "mcp_picture.c": set()}
WORDS = re.compile(r"tx|ptt|atu(?!s)|tuner|pwr|power|swr|vox|keyer|keying|key_down|transmit|modem|mic_|beacon|cq_",
                   re.I)
# what the other two may not name either: they read. js8_open is a field
SETS = re.compile(r"(?!js8_open)\w*_(set|save|start|send|play|open|close|switch|delete|connect|apply)|"
                  r"c?params?_\w+|system|popen")
NOT_CODE = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:[^"\\\n]|\\.)*"|\'(?:[^\'\\\n]|\\.)*\'|#include[^\n]*', re.S)
SCREEN = {"bright_normal", "bright_idle", "bright_timeout", "bright_buttons", "screen_off_min", "screen_off_always",
          "screen_saver", "screen_saver_min", "clock_12h"}
READS = {"rx_ft8", "rx_info_device", "rx_info_js8", "rx_info_list", "rx_info_picture", "markers_get",
         "disp_get", "eth_get", "wifi_get"}

bad = []
for file, asks in ASKS.items():
    with open(os.path.join(TOP, "src", file)) as f:
        names = set(re.findall(r"[A-Za-z_]\w*", NOT_CODE.sub(" ", f.read())))
    print(file, "- names to do with transmitting:", ", ".join(sorted(n for n in names if WORDS.search(n))) or "none")
    bad += [f"{file}: {n}" for n in sorted(names) if WORDS.search(n) and n not in asks]
    if file == RADIO:
        sets = sorted(n for n in names if re.match(r"(radio|ctl|tx|vnet)_\w*(set|start|send|play|switch|on)\b", n))
        print(file, "- radio calls that set:", ", ".join(sets) or "none")
    else:
        bad += [f"{file}: {n}" for n in sorted(names) if SETS.fullmatch(n)]

# the web server's part: what it asks the GUI for, each by a name written there
with open(os.path.join(TOP, "webserver", "src", "x6100_webserver", "mcp_info.py")) as f:
    tree = ast.parse(f.read())
asked = set()
for call in ast.walk(tree):
    if isinstance(call, ast.Call) and isinstance(call.func, ast.Name) and call.func.id in ("ask", "ask_or"):
        cmd = call.args[0]
        if isinstance(cmd, ast.Constant):
            asked.add(cmd.value)
        elif not (isinstance(cmd, ast.Name) and cmd.id == "cmd"):       # ask_or's own call
            bad.append(f"mcp_info.py: a request without a name, line {call.lineno}")
bad += ["mcp_info.py: " + cmd for cmd in sorted(asked - READS - {"disp_set"})]
options = next({row.elts[1].value for row in node.value.elts} for node in tree.body
               if isinstance(node, ast.Assign) and node.targets[0].id == "DISPLAY")
bad += ["mcp_info.py, DISPLAY: " + name for name in sorted(options - SCREEN)]
print("mcp_info.py - asks:", ", ".join(sorted(asked)), "- sets:", ", ".join(sorted(options)))

if bad:
    sys.exit("FAIL: new here: " + ", ".join(bad))
print("OK: they only ask whether the radio transmits, and mcp_info.py sets nothing but the screen")
