#!/usr/bin/env python3
"""The radio's MCP server (webserver mcp_server.py) on a PC. See the Makefile:

    BOTTLE=<a folder with bottle.py> python3 -I -B tools/mcp/mcp_test.py [-v]

The paths of the radio are moved into a new folder first; the GUI is a stand-in on an abstract socket, which keeps
every request it gets.

1. Access: off and closed until paired; the code asked for, wrong, right; the key told once and kept as a hash; a key
   that is wrong, missing or removed; the switch; at most CLIENTS_MAX; no browser session is made or read.
2. The protocol, a client that starts with initialize and one of 2026-07-28: versions, headers, errors, notifications.
3. The tools: each one's answer, the arguments refused, the GUI's refusal as the tool's error, and that no request
   but the receive-only ones ever reaches the GUI.
4. The entrance from the internet: /mcp alone, its Origin rule, no more than BUSY_MAX at once; the web pages refuse
   what comes by a tunnel on the radio.
5. The tunnel's settings: the helper's commands, the key on its stdin and never in an answer.
"""
import base64
import io
import json
import os
import shutil
import socketserver
import subprocess
import sys
import tempfile
import threading
import types
import unittest
import urllib.parse
from wsgiref.util import setup_testing_defaults

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.join(HERE, "..", "..")
sys.path[:0] = [p for p in (os.environ.get("BOTTLE"),) if p] + [os.path.join(TOP, "webserver", "src")]
sys.dont_write_bytecode = True
try:
    import cgi  # noqa: F401
except ImportError:     # gone in Python 3.13; bottle 0.12, the radio's, imports it, for forms only
    cgi = types.ModuleType("cgi")
    cgi.FieldStorage = type("FieldStorage", (), {})
    sys.modules["cgi"] = cgi
try:
    import bottle  # noqa: F401
except ImportError:
    sys.exit("bottle not found: give BOTTLE=<a folder with bottle.py>, to make or in the environment")
from x6100_webserver import apps, mcp_server as m, settings  # noqa: E402

HOST = "192.168.1.10"
RX = {"t": "rx", "hz": 6195000, "mode": "AM", "modes": 10, "region": 1, "flo": 0, "fhi": 4000, "tone": 700, "agc": "AUTO",
      "pre": False, "att": False, "nb": False, "nr": True, "sql": 0, "rfg": 100, "vol": 20, "volmax": 55, "step": 100,
      "span": 96000, "spans": [48000, 96000, 192000], "vfo": "A", "bat": 80, "db": -79.0, "tx": False, "app": "",
      "qth": "IO93LX", "held": "", "split": False,
      "vfos": {"A": {"hz": 6195000, "mode": "AM"}, "B": {"hz": 7074000, "mode": "USB"}}}
ALLOWED = {"rx_get", "rx_set", "rx_done", "rx_say", "rx_client", "rx_spectrum", "rx_broadcasts", "rx_spots", "rx_ft8", "mcp_pair"}
OLD = "2025-11-25"


class Gui:
    def __init__(self, path):
        self.state, self.cmds, self.wait, self.seq = dict(RX), [], 0, 0
        self.new = None                 # a bin where a signal comes up
        gui = self

        class Handler(socketserver.StreamRequestHandler):
            def handle(self):
                cmd = json.loads(self.rfile.readline())
                gui.cmds.append(cmd)
                self.wfile.write(json.dumps(gui.answer(cmd)).encode() + b"\n")

        self.server = socketserver.ThreadingUnixStreamServer(path, Handler)
        self.server.daemon_threads = True
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def answer(self, cmd):
        name = cmd["cmd"]
        if name == "mcp_pair":
            if "code" not in cmd:
                return {"t": "mcp_pair", "wait": self.wait}
            return {"t": "ok"} if cmd["code"] == "123456" else {"t": "err", "err": "Wrong or expired code"}
        if name == "rx_get":
            return self.state
        if name == "rx_set":
            if self.state["held"]:
                return {"t": "err", "err": self.state["held"]}
            s, was = self.state, self.state["vfo"]
            s.update({k: v for k, v in cmd.items() if k in s and k not in ("hz", "mode", "vfo")})
            on = s["vfos"][cmd.get("vfo", was)]
            on.update({k: cmd[k] for k in ("hz", "mode") if k in cmd})
            s["vfo"] = was if cmd.get("stay") else cmd.get("vfo", was)
            s.update(s["vfos"][s["vfo"]])
            return s
        if name == "rx_say":
            return self.state
        if name == "rx_done":
            self.state.update(self.state["vfos"]["A"], vfo="A")
            return self.state
        if name == "rx_client":
            return {"t": "ok"}
        if name == "rx_spectrum":
            self.seq += 1
            bins = [-1200] * 960
            bins[480:484] = [-800] * 4          # on the dial: 40 dB over the noise
            bins[700] = -1000                   # 20 dB, 22 kHz up
            if self.new:
                bins[self.new] = -900
            if "from" in cmd:                   # a part, as mcp_radio.c cuts it
                width, low = self.state["span"] / 960, self.state["hz"] - self.state["span"] / 2
                a, b = (int((cmd[k] - low) / width) for k in ("from", "to"))
                return {"t": "rx_spectrum", "seq": self.seq, "settling": False, "low": round(low + a * width),
                        "width": width, "noise": -1200, "tenths": bins[a:b + 1]}
            return {"t": "rx_spectrum", "centre": self.state["hz"], "span": self.state["span"], "seq": self.seq,
                    "dbm": 1, "settling": False, "tenths": bins}
        if name == "rx_broadcasts":
            row = {"hz": 6195000, "name": "BBC World Service", "mode": "AM", "on": True, "strength": 3, "metres": "49m"}
            if cmd["list"] != "global":
                return {"t": name, "total": 1, "rows": [row]}
            if not cmd.get("next"):         # in parts: this one has none that fits
                return {"t": name, "total": 0, "rows": [], "next": 1500}
            return {"t": name, "total": 1, "rows": [row]}
        if name == "rx_spots":
            return {"t": "rx_spots", "cluster": True, "total": 1, "rows": [{"hz": 14074000, "call": "K1ABC"}]}
        if name == "rx_ft8":
            return {"t": "rx_ft8", "app": "", "rows": []}
        return {"t": "err", "err": "Unknown command"}


def request(app, method, path, headers=None, body=None, host=HOST, peer="192.168.1.20", raw=None):
    data = raw if raw is not None else b"" if body is None else json.dumps(body).encode()
    env = {"REQUEST_METHOD": method, "PATH_INFO": urllib.parse.unquote(path), "HTTP_HOST": host, "REMOTE_ADDR": peer,
           "CONTENT_TYPE": "application/json", "CONTENT_LENGTH": str(len(data)), "wsgi.input": io.BytesIO(data)}
    env.update({"HTTP_" + k.upper().replace("-", "_"): v for k, v in (headers or {}).items()})
    setup_testing_defaults(env)
    got = {}

    def start(status, hdrs, exc=None):
        got.update(status=int(status.split()[0]), headers={k.lower(): v for k, v in hdrs})
    data = b"".join(app(env, start))
    try:
        data = json.loads(data)
    except ValueError:
        pass
    return got["status"], got["headers"], data


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.root = r = tempfile.mkdtemp(prefix="x6100-mcp.")
        settings.CFG_SOCK = f"\0x6100-mcp-test-{os.getpid()}-{cls.__name__}"
        settings.MCP_CONF, settings.CHANNELS_FILE = r + "/mcp.json", r + "/channels.json"
        settings.FILEBROWSER_PATH, settings.REMOTE_SESSIONS = r, r + "/remote_sessions.conf"
        settings.APP_VERSION = r + "/version"
        apps.TAILSCALE_STATUS, apps.TAILSCALE_CONF = r + "/ts_status", r + "/ts.conf"
        apps.RESOLV_CONF, apps.OWN_NAMES_CONF = r + "/resolv.conf", r + "/own_names.conf"
        apps.radio_model = lambda: "x6200"
        m.TUNNEL_CMD = r + "/tunnel"
        with open(m.TUNNEL_CMD, "w") as f:
            f.write(f"""#!/bin/sh
echo "$*" >> {r}/tunnel.args
case "$1" in
  status) cat {r}/tunnel.status 2>/dev/null ;;
  key) cat > {r}/tunnel.key; grep -q eyJ {r}/tunnel.key || {{ echo "error No tunnel key in that text" >&2; exit 1; }} ;;
esac
""")
        os.chmod(m.TUNNEL_CMD, 0o755)
        cls.gui = Gui(settings.CFG_SOCK)

    @classmethod
    def tearDownClass(cls):
        cls.gui.server.shutdown()
        cls.gui.server.server_close()
        shutil.rmtree(cls.root, ignore_errors=True)

    def setUp(self):
        for name in ("mcp.json", "tunnel.args", "tunnel.key", "tunnel.status", "channels.json"):
            if os.path.exists(f"{self.root}/{name}"):
                os.remove(f"{self.root}/{name}")
        self.gui.state, self.gui.cmds, self.gui.wait = json.loads(json.dumps(RX)), [], 0
        m.last_seen.clear()
        m.told_at = -m.TOLD_S

    def tearDown(self):
        self.assertLessEqual({c["cmd"] for c in self.gui.cmds}, ALLOWED)

    def web(self, method, path, body=None, headers=None, **kw):
        return request(apps.app, method, path, headers, body, **kw)

    def pair(self):
        status, _, got = self.web("POST", "/api/mcp/pair", {"code": "123456"})
        self.assertEqual(status, 200)
        return got["key"]

    def rpc(self, key, method, params=None, id_=1, app=None, headers=None, today=False, **kw):
        msg = {"jsonrpc": "2.0", "method": method, "params": dict(params or {})}
        if id_ is not None:
            msg["id"] = id_
        head = {"Authorization": "Bearer " + key} if key else {}
        if today:
            msg["params"]["_meta"] = {m.META + "protocolVersion": m.NEWEST, m.META + "clientCapabilities": {}}
            head.update({"MCP-Protocol-Version": m.NEWEST, "Mcp-Method": method})
            if method == "tools/call":
                head["Mcp-Name"] = params["name"]
        head.update(headers or {})
        return request(app or apps.app, "POST", "/mcp", {k: v for k, v in head.items() if v is not None}, msg, **kw)

    def tool(self, key, name, args=None, **kw):
        status, _, got = self.rpc(key, "tools/call", {"name": name, "arguments": args or {}}, **kw)
        self.assertEqual(status, 200, got)
        result = got["result"]
        if not result["isError"]:
            self.assertEqual(json.loads(result["content"][0]["text"]), result["structuredContent"])
            return result["structuredContent"]
        return result["content"][0]["text"]


class Access(Base):
    def test_off_until_paired(self):
        self.assertEqual(self.rpc("x" * 43, "tools/list")[0], 403)
        self.assertEqual(self.web("GET", "/api/mcp")[2]["enabled"], False)
        # On before anything is connected, as the radio's own switch allows: nobody gets in without a key
        self.assertEqual(self.web("POST", "/api/mcp", {"enabled": True})[2]["enabled"], True)
        self.assertEqual(self.rpc("x" * 43, "tools/list")[0], 401)
        self.assertEqual(self.web("POST", "/api/mcp", {"enabled": False})[2]["enabled"], False)
        self.assertEqual(self.web("POST", "/api/mcp", {"enabled": "yes"})[0], 400)

    def test_pair(self):
        self.assertEqual(self.web("POST", "/api/mcp/code")[0], 200)
        self.gui.wait = 40
        self.assertEqual(self.web("POST", "/api/mcp/code")[0], 429)
        for code, status in (("", 400), ("12345", 400), ("abcdef", 400), ("654321", 403)):
            self.assertEqual(self.web("POST", "/api/mcp/pair", {"code": code})[0], status, code)
        self.assertFalse(os.path.exists(settings.MCP_CONF))
        key = self.pair()
        with open(settings.MCP_CONF) as f:
            self.assertNotIn(key, f.read())
        self.assertEqual(os.stat(settings.MCP_CONF).st_mode & 0o777, 0o600)
        state = self.web("GET", "/api/mcp")[2]
        self.assertNotIn("key", state)
        self.assertEqual([c["name"] for c in state["clients"]], ["MCP"])
        self.assertEqual(self.rpc(key, "tools/list")[0], 200)
        self.assertGreater(self.web("GET", "/api/mcp")[2]["clients"][0]["seen"], 0)
        self.assertFalse(os.path.exists(settings.REMOTE_SESSIONS))

    def test_wrong_keys(self):
        key = self.pair()
        for bad in (None, "", key[:-1], key[:-1] + ("A" if key[-1] != "A" else "B"), key + "A"):
            status, head, _ = self.rpc(bad, "tools/list")
            self.assertEqual(status, 401)
            self.assertTrue(head["www-authenticate"].startswith("Bearer"))
        self.assertEqual(self.rpc(None, "tools/list", headers={"Authorization": "Basic " + key})[0], 401)

    def test_switch_and_remove(self):
        a, b = self.pair(), self.pair()
        self.assertEqual(self.web("POST", "/api/mcp", {"enabled": False})[2]["enabled"], False)
        self.assertEqual(self.rpc(a, "tools/list")[0], 403)
        self.web("POST", "/api/mcp", {"enabled": True})
        clients = self.web("GET", "/api/mcp")[2]["clients"]
        self.assertEqual([c["name"] for c in clients], ["MCP", "MCP 2"])
        self.assertEqual(self.web("DELETE", "/api/mcp/" + clients[0]["id"])[0], 200)
        self.assertEqual((self.rpc(a, "tools/list")[0], self.rpc(b, "tools/list")[0]), (401, 200))
        self.assertEqual(self.web("DELETE", "/api/mcp/" + clients[0]["id"])[0], 404)
        self.assertEqual(self.web("DELETE", "/api/mcp/" + clients[1]["id"])[2]["enabled"], False)

    def test_at_most(self):
        for _ in range(m.CLIENTS_MAX):
            self.pair()
        self.assertEqual(self.web("POST", "/api/mcp/pair", {"code": "123456"})[0], 400)

    def test_broken_file(self):
        for text in ("", "{", "[]", '{"enabled": true}', '{"enabled": true, "clients": [{"hash": "x"}]}'):
            with open(settings.MCP_CONF, "w") as f:
                f.write(text)
            self.assertIn(self.rpc("x" * 43, "tools/list")[0], (401, 403), text)

    def test_other_names(self):
        self.assertEqual(self.web("GET", "/api/mcp", host="evil.example")[0], 403)
        self.assertEqual(self.web("POST", "/api/mcp/code", host="evil.example")[0], 403)
        self.assertEqual(self.web("POST", "/api/mcp/code", headers={"Origin": "https://evil.example"})[0], 403)
        self.assertEqual(self.rpc(self.pair(), "tools/list", headers={"Origin": "https://evil.example"})[0], 403)
        self.assertNotIn({"cmd": "mcp_pair"}, self.gui.cmds)

    def test_hidden_file(self):
        self.pair()
        from x6100_webserver import config_pages
        self.assertTrue(config_pages.secret_file(settings.MCP_CONF))


class Protocol(Base):
    def test_initialize(self):
        key = self.pair()
        for asked, given in ((OLD, OLD), ("2025-06-18", "2025-06-18"), ("2025-03-26", OLD),
                             ("2024-11-05", OLD), ("2099-01-01", OLD)):
            _, _, got = self.rpc(key, "initialize", {"protocolVersion": asked, "capabilities": {}, "clientInfo": {}})
            self.assertEqual(got["result"]["protocolVersion"], given)
            self.assertIn("tools", got["result"]["capabilities"])
        status, _, got = self.rpc(key, "notifications/initialized", id_=None)
        self.assertEqual((status, got), (202, b""))
        self.assertEqual(self.rpc(key, "ping")[2]["result"], {})
        for head in ({}, {"MCP-Protocol-Version": OLD}):
            self.assertEqual(len(self.rpc(key, "tools/list", headers=head)[2]["result"]["tools"]), len(m.TOOLS))
        self.assertEqual(self.rpc(key, "tools/list", headers={"MCP-Protocol-Version": "1999-01-01"})[2]["error"]["code"],
                         -32022)
        self.assertEqual(self.rpc(key, "resources/list")[2]["error"]["code"], -32601)
        self.assertEqual(self.rpc(key, "tools/call", {"name": "transmit"})[2]["error"]["code"], -32602)

    def test_today(self):
        key = self.pair()
        got = self.rpc(key, "server/discover", today=True)[2]["result"]
        self.assertEqual((got["resultType"], got["supportedVersions"][0]), ("complete", m.NEWEST))
        self.assertIn(m.META + "serverInfo", got["_meta"])
        got = self.rpc(key, "tools/list", today=True)[2]["result"]
        self.assertTrue({"resultType", "ttlMs", "cacheScope", "tools"} <= set(got))
        self.assertEqual(self.tool(key, "get_receiver", today=True)["mode"], "AM")
        for head in ({"Mcp-Method": "tools/call"}, {"Mcp-Method": None}, {"MCP-Protocol-Version": OLD}):
            status, _, got = self.rpc(key, "tools/list", today=True, headers=head)
            self.assertEqual((status, got["error"]["code"]), (400, -32020), head)
        status, _, got = self.rpc(key, "tools/call", {"name": "tune"}, today=True, headers={"Mcp-Name": "get_receiver"})
        self.assertEqual((status, got["error"]["code"]), (400, -32020))
        self.assertEqual(self.rpc(key, "ping", today=True)[0], 404)
        status, _, got = self.rpc(key, "tools/list", {"_meta": {m.META + "protocolVersion": "2030-01-01"}})
        self.assertEqual((status, got["error"]["code"], got["error"]["data"]["requested"]), (400, -32022, "2030-01-01"))
        status, _, got = self.rpc(key, "tools/list", {"_meta": {m.META + "protocolVersion": m.NEWEST}},
                                  headers={"MCP-Protocol-Version": m.NEWEST, "Mcp-Method": "tools/list"})
        self.assertEqual((status, got["error"]["code"]), (400, -32602))

    def test_not_requests(self):
        key = self.pair()
        head = {"Authorization": "Bearer " + key}
        for raw in (b"", b"{", b"[]", b"1", b'{"jsonrpc":"2.0","id":1}', b'{"jsonrpc":"2.0","id":true,"method":"ping"}',
                    b"[" * 50000):
            self.assertEqual(request(apps.app, "POST", "/mcp", head, raw=raw)[0], 400, raw[:20])
        self.assertEqual(request(apps.app, "POST", "/mcp", head, raw=b" " * (m.BODY_MAX + 1))[0], 413)
        for method in ("GET", "DELETE"):
            for app in (apps.app, m.entrance):
                self.assertEqual(request(app, method, "/mcp", head)[0], 405)

    def test_tool_list(self):
        tools = self.rpc(self.pair(), "tools/list")[2]["result"]["tools"]
        for t in tools:
            schema = t["inputSchema"]
            self.assertFalse(schema["additionalProperties"])
            self.assertLessEqual(set(schema["required"]), set(schema["properties"]))
            for prop in schema["properties"].values():
                self.assertTrue(prop["description"])
        self.assertEqual({t["name"] for t in tools if not t["annotations"]["readOnlyHint"]},
                         {"tune", "set_receiver", "save_channel", "set_display", "show_message", "listen", "stop_listening", "scan_bands",
                          "analyze_signal", "check_beacons", "record"})


class Tools(Base):
    def setUp(self):
        super().setUp()
        self.key = self.pair()
        self.gui.cmds.clear()

    def sent(self, name):
        return [{k: v for k, v in c.items() if k != "cmd"} for c in self.gui.cmds if c["cmd"] == name]

    def test_receiver(self):
        got = self.tool(self.key, "get_receiver")
        self.assertEqual((got["frequency_khz"], got["signal"], got["locator"], got["can_tune"]), (6195, "S8", "IO93", True))

    def test_show_message(self):
        self.assertEqual(self.tool(self.key, "show_message", {"text": " Looking for Spain "}), {"shown": "Looking for Spain"})
        self.tool(self.key, "show_message", {"text": "Your net has begun", "popup": True})
        self.assertEqual(self.sent("rx_say"), [{"text": "Looking for Spain", "popup": False, "who": "MCP"},
                                               {"text": "Your net has begun", "popup": True, "who": "MCP"}])
        self.assertIsInstance(self.tool(self.key, "show_message", {"text": "x" * 101}), str)

    def test_tune(self):
        got = self.tool(self.key, "tune", {"frequency_khz": 9410.5, "mode": "SAM"})
        self.assertEqual((got["frequency_khz"], got["mode"], got["over_noise_db"]), (9410.5, "SAM", 40))
        self.assertEqual(self.sent("rx_set"), [{"hz": 9410500, "mode": "SAM", "who": "MCP", "vfo": "B", "borrow": True}])
        self.assertEqual((got["vfo"], got["vfos"]["A"]["frequency_khz"]), ("B", 6195))
        self.assertEqual(self.tool(self.key, "tune", {"back": True})["vfo"], "A")
        self.assertEqual(len(self.sent("rx_done")), 1)
        for args in ({}, {"frequency_khz": "9410"}, {"frequency_khz": True}, {"frequency_khz": 99}, {"frequency_khz": 60000000},
                     {"frequency_khz": 9410, "mode": "FT8"}, {"frequency_khz": 9410, "power": 5}):
            self.gui.cmds.clear()
            self.assertIsInstance(self.tool(self.key, "tune", args), str, args)
            self.assertEqual(self.gui.cmds, [], args)

    def test_vfos(self):
        got = self.tool(self.key, "tune", {"frequency_khz": 909, "mode": "AM", "vfo": "B"})      # for the user: it stays
        self.assertNotIn("borrow", self.sent("rx_set")[0])
        self.assertEqual((got["vfo"], got["frequency_khz"]), ("B", 909))
        got = self.tool(self.key, "tune", {"frequency_khz": 7100, "vfo": "A", "stay": True})
        self.assertEqual((got["vfo"], got["frequency_khz"], got["vfos"]["A"]["frequency_khz"]), ("B", 909, 7100))
        self.assertEqual(self.tool(self.key, "tune", {"vfo": "A"})["frequency_khz"], 7100)
        self.tool(self.key, "set_receiver", {"copy_vfo": True})
        self.assertTrue(self.sent("rx_set")[-1]["vfo_copy"])
        got = self.tool(self.key, "save_channel", {"name": "Five Live", "vfo": "B"})
        self.assertEqual((got["frequency_khz"], got["mode"]), (909, "AM"))
        self.assertIsInstance(self.tool(self.key, "tune", {"vfo": "C"}), str)

    def test_held(self):
        self.gui.state["held"] = "The radio is transmitting"
        self.assertEqual(self.tool(self.key, "tune", {"frequency_khz": 9410}), "The radio is transmitting")
        self.assertEqual(self.tool(self.key, "get_receiver")["why_not"], "The radio is transmitting")

    def test_set(self):
        self.tool(self.key, "set_receiver", {"volume": 25, "filter_low_hz": 50, "filter_high_hz": 2700, "span_khz": 192,
                                             "noise_reduction": False})
        self.assertEqual(self.sent("rx_set"), [{"vol": 25, "filter": [50, 2700], "span": 192000, "nr": False,
                                                "who": "MCP"}])
        for args in ({}, {"filter_low_hz": 50}, {"volume": 1.5}, {"agc": "fast"}, {"preamp": 1}):
            self.assertIsInstance(self.tool(self.key, "set_receiver", args), str, args)

    def test_louder(self):
        self.assertIn("at most", self.tool(self.key, "set_receiver", {"volume": 31, "agc": "SLOW"}))
        self.assertEqual(self.sent("rx_set"), [])
        self.assertEqual(self.tool(self.key, "set_receiver", {"volume": 30})["volume"], 30)
        self.assertEqual(self.tool(self.key, "set_receiver", {"volume": 0})["volume"], 0)

    def test_spectrum(self):
        got = self.tool(self.key, "get_spectrum", {"seconds": 1})
        self.assertEqual([(s["frequency_khz"], s["over_noise_db"]) for s in got["signals"]], [(6195.0, 40), (6217.0, 20)])
        self.assertEqual((got["from_khz"], got["to_khz"], got["signals_found"]), (6147, 6243, 2))

    def test_waterfall(self):
        _, _, got = self.rpc(self.key, "tools/call", {"name": "get_spectrum", "arguments": {"seconds": 1, "picture": True}})
        text, picture = got["result"]["content"]
        self.assertEqual((picture["type"], picture["mimeType"]), ("image", "image/png"))
        self.assertEqual(base64.b64decode(picture["data"])[:8], b"\x89PNG\r\n\x1a\n")
        self.assertNotIn("png", json.loads(text["text"]))

    def test_lists(self):
        got = self.tool(self.key, "list_broadcasts", {"list": "global", "search": "BBC"})
        self.assertEqual(got["stations"], [{"frequency_khz": 6195, "name": "BBC World Service", "mode": "AM",
                                            "on_air_now": True, "expected_strength": "good", "metre_band": "49m"}])
        self.assertEqual(self.tool(self.key, "list_spots")["spots"][0]["frequency_khz"], 14074)

    def test_channels(self):
        self.assertEqual(self.tool(self.key, "save_channel", {"name": "BBC"})["channels"], 1)
        self.assertIn("already", self.tool(self.key, "save_channel", {"name": "Again"}))
        self.assertEqual(self.tool(self.key, "save_channel", {"name": "Volmet", "frequency_khz": 5505, "mode": "USB"})
                         ["frequency_khz"], 5505)
        self.assertEqual([c["name"] for c in self.tool(self.key, "list_channels")["channels"]], ["BBC", "Volmet"])
        self.assertIsInstance(self.tool(self.key, "save_channel", {"name": " "}), str)

    def test_no_gui(self):
        was, settings.CFG_SOCK = settings.CFG_SOCK, "\0nobody-here"
        try:
            self.assertIn("doesn't answer", self.tool(self.key, "get_receiver"))
            self.assertEqual(self.web("POST", "/api/mcp/code")[0], 503)
        finally:
            settings.CFG_SOCK = was


class Internet(Base):
    CF = {"Cf-Ray": "8f1", "Cf-Connecting-Ip": "160.79.104.10"}

    def test_entrance(self):
        key = self.pair()
        how = dict(app=m.entrance, host="radio.example.org", peer="127.0.0.1")
        self.assertEqual(self.rpc(key, "tools/list", headers=self.CF, **how)[0], 200)
        self.assertEqual(self.rpc(None, "tools/list", headers=self.CF, **how)[0], 401)
        self.assertEqual(self.rpc(key, "tools/list", headers={"Origin": "https://claude.ai"}, **how)[0], 200)
        for origin in ("https://evil.example", "null", "https://claude.ai.evil.example"):
            self.assertEqual(self.rpc(key, "tools/list", headers={"Origin": origin}, **how)[0], 403)
        for path in ("/", "/mcp-server", "/api/mcp", "/api/mcp/code", "/files/", "/panel", "/static/css/base.css", "/mcp/",
                     "/.well-known/oauth-protected-resource"):
            for method in ("GET", "POST"):
                self.assertEqual(request(m.entrance, method, path)[0], 404, path)

    def test_busy(self):
        key = self.pair()
        for _ in range(m.BUSY_MAX):
            self.assertTrue(m.busy.acquire(blocking=False))
        try:
            self.assertEqual(self.rpc(key, "tools/list", app=m.entrance)[0], 503)
            self.assertEqual(self.rpc("x" * 43, "tools/list", app=m.entrance)[0], 401)     # and learns nothing of it
        finally:
            for _ in range(m.BUSY_MAX):
                m.busy.release()
        self.assertEqual(self.rpc(key, "tools/list", app=m.entrance)[0], 200)

    def test_pages_refuse_the_tunnel(self):
        for path in ("/api/mcp", "/", "/api/display", "/mcp"):
            for name in self.CF:
                self.assertEqual(self.web("GET", path, headers={name: "x"}, peer="127.0.0.1")[0], 403, path)
        self.assertEqual(self.web("GET", "/api/mcp", headers=self.CF)[0], 200)     # a tunnel elsewhere on the network
        self.assertEqual(self.web("GET", "/api/mcp", peer="127.0.0.1")[0], 200)


    def test_fitted(self):
        """No answer is longer than a client takes: the longest list is cut, and what is left out is said"""
        row = {"call": "M7TKE", "what": "x" * 180}
        got, text = m.fitted({"stations": [dict(row, n=i) for i in range(300)], "heard": [dict(row, n=i) for i in range(200)]})
        self.assertEqual(json.loads(text), got)
        self.assertTrue(m.ANSWER_MAX * 0.8 < len(text) <= m.ANSWER_MAX, len(text))
        self.assertEqual((got["stations"][0]["n"], got["heard"][-1]["n"]), (0, 199))
        self.assertEqual((len(got["stations"]) + got["left_out"]["stations"], len(got["heard"]) + got["left_out"]["heard"]),
                         (300, 200))
        self.assertEqual(m.fitted({"stations": [row]}), ({"stations": [row]}, json.dumps({"stations": [row]})))

    def test_old_card(self):
        """Card images built before python3-zlib was selected: the server starts, and its pictures are whole"""
        code = ("import sys; sys.modules['zlib'] = None; sys.path[:0] = sys.argv[1:]; from x6100_webserver import mcp_server; "
                "sys.stdout.buffer.write(mcp_server.mcp_picture.png(bytes(range(50)) * 60, 100, 30))")
        r = subprocess.run([sys.executable, "-I", "-B", "-c", code, os.path.dirname(m.bottle.__file__),
                            os.path.join(TOP, "webserver", "src")], capture_output=True)
        self.assertTrue(r.stdout.startswith(b"\x89PNG\r\n") and r.stdout.endswith(b"IEND\xaeB`\x82"), r.stderr)
        at = r.stdout.index(b"IDAT")
        size = int.from_bytes(r.stdout[at - 4:at], "big")
        rows = subprocess.run(["gzip", "-dc"], capture_output=True,     # deflate in gzip's envelope: no zlib here either
                              input=b"\x1f\x8b\x08" + bytes(7) + r.stdout[at + 6:at + size]).stdout
        self.assertEqual(rows, b"".join(b"\0" + bytes(range(50)) * 2 for _ in range(30)))

    def test_chunked(self):
        key = self.pair()
        msg = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "ping"}).encode()
        head = {"Authorization": "Bearer " + key, "Transfer-Encoding": "chunked"}
        self.assertEqual(request(m.entrance, "POST", "/mcp", head, raw=b"%x\r\n%s\r\n0\r\n\r\n" % (len(msg), msg))[0], 200)
        big = b"%x\r\n%s\r\n" % (32768, b" " * 32768) * (m.BODY_MAX // 32768 + 2) + b"0\r\n\r\n"
        self.assertEqual(request(m.entrance, "POST", "/mcp", head, raw=big)[0], 413)

    def test_icon(self):
        key = self.pair()
        for _ in range(3):
            self.rpc(key, "ping")
        self.assertEqual([c["on"] for c in self.gui.cmds if c["cmd"] == "rx_client"], [True])
        self.web("POST", "/api/mcp", {"enabled": False})
        self.assertEqual([c["on"] for c in self.gui.cmds if c["cmd"] == "rx_client"], [True, False])


class Tunnel(Base):
    def said(self):
        with open(self.root + "/tunnel.args") as f:
            return [line for line in f.read().splitlines() if line != "status"]

    def test_key(self):
        status, _, got = self.web("POST", "/api/mcp/tunnel", {"key": "cloudflared service install eyJabc"})
        self.assertEqual((status, self.said()), (200, ["key", "on"]))
        self.assertNotIn("eyJabc", json.dumps(got))
        with open(self.root + "/tunnel.key") as f:
            self.assertIn("eyJabc", f.read())
        status, _, got = self.web("POST", "/api/mcp/tunnel", {"key": "nothing"})
        self.assertEqual((status, got["msg"]), (400, "No tunnel key in that text"))
        for body in ({}, {"action": "run"}, {"action": 1}, {"key": 5}):
            self.assertEqual(self.web("POST", "/api/mcp/tunnel", body)[0], 400)

    def test_address(self):
        for state, address in (("running", "https://radio.example.org/mcp"), ("starting", None)):
            with open(self.root + "/tunnel.status", "w") as f:
                f.write(f"state={state}\ntext=Connected\nhost=radio.example.org\nenabled=1\nkey=1\n")
            got = self.web("GET", "/api/mcp")[2]["tunnel"]
            self.assertEqual((got["address"], got["on"], got["key"]), (address, True, True))


if __name__ == "__main__":
    unittest.main()
