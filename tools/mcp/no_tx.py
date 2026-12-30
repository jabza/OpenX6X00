#!/usr/bin/env python3
"""src/mcp_*.c are all the GUI does for the MCP server, and they never transmit: of what they name, only the questions
whether the radio transmits, what it runs on, and what the decoders are called, have to do with it. A name is added to
ASKS after a look at what it does. src/cfg_socket.cpp hands them the rx_ requests, and those answer nothing but these
files and the lists. The web server's part (webserver mcp_*.py) asks the GUI for nothing but the requests written here;
mcp_info.py has one that changes something, disp_set, for the options of its DISPLAY."""
import ast
import os
import re
import sys

TOP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
RADIO, EAR, MODES = "mcp_radio.c", "mcp_ear.c", "mcp_ear_modes.c"
ASKS = {RADIO: {"ctl_transmitting", "radio_get_ptt", "radio_get_modem", "tx_player_busy", "vnet_status",
                "vnet_status_t", "ctx"},
        "mcp_info.c": {"ctl_transmitting", "clock_power_get", "radio_external_power", "powered"},
        "mcp_picture.c": set(), "mcp_socket.c": {"mcp_radio_set", "mcp_socket_switch", "mcp_socket_set"},
        "mcp_icon.c": {"lv_txt_get_size", "param_i_get"}, EAR: set(),
        "mcp_morse.cpp": {"mcp_morse_open", "mcp_morse_close"},
        # the FT8 library's names, the NCDXF beacons it listens for, and the middle that PSK's receiver shares with its
        # transmitter: a number, put back after
        MODES: {"FTX_PROTOCOL_FT2", "FTX_PROTOCOL_FT4", "FTX_PROTOCOL_FT8", "ctx", "dsc_nature_name", "nature", "ftx",
                "ftx_close", "ftx_feed", "ftx_message", "ftx_open", "ftx_proto", "ftx_protocol_t", "ftx_sender",
                "ftx_slot_time", "ftx_worker_set_own_call", "psk_tx_get_center", "psk_tx_set_center", "BEACON_NONE",
                "beacon_band_at", "beacon_band_name", "beacon_heard_t", "beacon_on", "beacon_power_heard", "beacons",
                "beacons_heard", "beacons_open", "beacons_reset", "beacons_retune", "beacons_sample", "beacons_tick"},
        "mcp_signal.c": {"by_power", "keying", "line_power", "power", "power_of_two"}}
SETTERS = (RADIO, EAR, MODES)       # these tune, and set the receiver
WORDS = re.compile(r"tx|ptt|atu(?!s)|tuner|pwr|power|swr|vox|keyer|keying|key_down|transmit|modem|mic_|beacon|cq_",
                   re.I)
# what the others may not name either: they read. js8_open is a field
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
        names = {n for n in re.findall(r"[A-Za-z_]\w*", NOT_CODE.sub(" ", f.read())) if not n.startswith("atomic_")}
    print(file, "- names to do with transmitting:", ", ".join(sorted(n for n in names if WORDS.search(n))) or "none")
    bad += [f"{file}: {n}" for n in sorted(names) if WORDS.search(n) and n not in asks]
    if file in SETTERS:
        sets = sorted(n for n in names if re.match(r"(radio|ctl|tx|vnet)_\w*(set|start|send|play|switch|on)\b", n))
        print(file, "- radio calls that set:", ", ".join(sets) or "none")
    else:
        bad += [f"{file}: {n}" for n in sorted(names) if SETS.fullmatch(n) and n not in asks]

# the web server's part: what it asks the GUI for, each by a name written there
PAGES = {"mcp_info.py": READS | {"disp_set"},
         "mcp_common.py": {"rx_get", "rx_spectrum"},
         "mcp_listen.py": {"rx_get", "rx_ear", "rx_spectrum", "rx_info_list", "rx_info_station"},
         "mcp_server.py": {"rx_get", "rx_set", "rx_done", "rx_client", "rx_say", "rx_spectrum", "rx_broadcasts", "rx_spots", "mcp_pair"},
         "mcp_picture.py": set(), "mcp_files.py": set()}
for page, may in PAGES.items():
    with open(os.path.join(TOP, "webserver", "src", "x6100_webserver", page)) as f:
        code = ast.parse(f.read())
    if page == "mcp_info.py":
        tree = code
    asked = set()
    for node in ast.walk(code):
        if isinstance(node, ast.Call):
            name = getattr(node.func, "id", getattr(node.func, "attr", ""))
            cmds = [k.value for k in node.keywords if k.arg == "cmd"]
            if name in ("ask", "ask_or"):
                cmds.append(node.args[0])
        elif isinstance(node, ast.Dict):
            cmds = [v for k, v in zip(node.keys, node.values) if isinstance(k, ast.Constant) and k.value == "cmd"]
        else:
            continue
        for cmd in cmds:
            if isinstance(cmd, ast.Constant):
                asked.add(cmd.value)
            elif not (isinstance(cmd, ast.Name) and cmd.id == "cmd"):       # ask's and ask_or's own
                bad.append(f"{page}: a request without a name, line {node.lineno}")
    bad += [f"{page}: {cmd}" for cmd in sorted(asked - may)]
    print(page, "- asks:", ", ".join(sorted(asked)) or "nothing")
options = next({row.elts[1].value for row in node.value.elts} for node in tree.body
               if isinstance(node, ast.Assign) and node.targets[0].id == "DISPLAY")
bad += ["mcp_info.py, DISPLAY: " + name for name in sorted(options - SCREEN)]
print("mcp_info.py - sets:", ", ".join(sorted(options)))

if bad:
    sys.exit("FAIL: new here: " + ", ".join(bad))
print("OK: they only ask whether the radio transmits, and mcp_info.py sets nothing but the screen")
