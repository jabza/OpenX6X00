#!/usr/bin/env python3
"""The MCP server's listening (webserver mcp_listen.py), its files' links and its pictures on a PC. See the Makefile:

    BOTTLE=<a folder with bottle.py> python3 -I -B tools/mcp/mcp_listen_test.py [-v]

As mcp_test.py, whose stand-in GUI it uses, with a stand-in for the radio's sessions (src/mcp_ear.h): what is on the air
is in the test. The modes' slots are cut to nothing, so that a round takes seconds.

1. listen: a band and a frequency, what was heard, stations, the round through several places, the receiver given back;
   one job at a time; what the radio refuses or ends is the tool's answer.
2. watch_for: a callsign, a country, a continent, words; heard or only named; its end at the first hit, or not.
3. A picture by SSTV: its row, its link. Hell: the picture of its text.
4. scan_bands, analyze_signal, check_beacons.
5. record: the file, its link, what a link opens and what it does not.
"""
import base64
import json
import os
import sys
import time
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mcp_test as t  # noqa: E402
from x6100_webserver import apps, mcp_files, mcp_listen as ls, mcp_server as m, settings  # noqa: E402

PNG = b"\x89PNG\r\n\x1a\n"
FT8 = [{"message": "CQ M7TKE IO93", "call": "M7TKE", "snr_db": -5, "audio_hz": 700, "country": "England", "continent": "EU",
        "locator": "IO93", "distance_km": 12, "bearing_deg": 90},
       {"message": "K1JT EA1ABC -12", "call": "EA1ABC", "snr_db": -14, "audio_hz": 1200, "country": "Spain", "continent": "EU"}]
DIGITAL = [{"mode": "FT8", "hz": 14074000}, {"mode": "FT8", "hz": 5357000}, {"mode": "FT4", "hz": 14080000},
           {"mode": "PSK31", "hz": 14070000}]


class Gui(t.Gui):
    """The radio's side of a session: air has what a kind of decoder hears, given once a start"""

    def __init__(self, path):
        self.fresh()
        super().__init__(path)

    def fresh(self):
        self.air, self.refuse, self.on, self.id, self.kind, self.why = {}, None, False, 0, None, ""
        self.waiting, self.starts, self.file = {}, [], None

    def answer(self, cmd):
        name = cmd["cmd"]
        if name == "rx_info_list":
            return {"t": name, "rows": DIGITAL}
        if name == "rx_info_station":
            land = {"M7": "England", "EA": "Spain"}.get(cmd["call"][:2])
            return {"t": name, "country": land, "continent": "EU"} if land else {"t": name}
        if name != "rx_ear":
            return super().answer(cmd)
        do = cmd["do"]
        if do == "start":
            if self.refuse:
                return {"t": "err", "err": self.refuse}
            if not (self.on and cmd.get("id") == self.id):
                self.id += 1
            self.on, self.kind, self.why = True, cmd["kind"], ""
            self.starts.append(cmd)
            self.state["hz"], self.state["span"] = cmd["hz"], cmd.get("span") or self.state["span"]
            got = self.air.get((cmd["kind"], cmd["hz"]), self.air.get(cmd["kind"], {}))
            self.waiting = json.loads(json.dumps(got))          # heard from the next request on
            out = {"rows": []}
        else:
            out = dict({"rows": []}, **self.waiting) if cmd["id"] == self.id else {"rows": []}
            self.waiting = {k: v for k, v in self.waiting.items() if k not in ("rows", "text", "columns", "end")}
        if out.pop("end", None):
            self.on, self.why = False, "The user turned the dial"
        if do == "stop":
            self.on, self.why = False, "Stopped"
        out.update(t="ear", id=self.id, on=self.on)
        if not self.on:
            out["why"] = self.why
        return out


class Base(t.Tools):
    @classmethod
    def setUpClass(cls):
        t.Gui, was = Gui, t.Gui
        try:
            super().setUpClass()
        finally:
            t.Gui = was
        t.ALLOWED = {"mcp_pair", "rx_client", "rx_get", "rx_ear", "rx_spectrum", "rx_info_list", "rx_info_station"}
        for kind, k in ls.KINDS.items():
            ls.KINDS[kind] = k._replace(slot=0, dwell=1.5, tail=0)
        ls.OTHERS["beacons"] = ls.OTHERS["beacons"]._replace(dwell=1.5)
        for name in ("rec", "sstv"):
            os.makedirs(f"{cls.root}/{name}", exist_ok=True)

    def setUp(self):
        super().setUp()
        self.gui.fresh()

    def tearDown(self):
        super().tearDown()
        self.assertIsNone(ls.taken)             # the receiver is given back whatever happened
        self.assertFalse(self.gui.on)

    def over(self, args=None):
        """get_heard until the job is over"""
        for _ in range(8):
            got = self.tool(self.key, "get_heard", dict({"wait_seconds": 3}, **args or {}))
            if got["state"] == "finished":
                return got
        self.fail("It goes on")


for name in [n for n in dir(t.Tools) if n.startswith("test_")]:     # mcp_test.py's own, not again here
    setattr(Base, name, None)


class Listen(Base):
    def test_ft8(self):
        self.gui.air = {"ft8": {"rows": FT8}}
        got = self.tool(self.key, "listen", {"modes": ["ft8"], "where": ["60m"], "minutes": 0.1, "wait_seconds": 20})
        self.assertEqual((got["state"], got["why"], got["stations_heard"]), ("finished", "The time is up", 2))
        self.assertEqual([self.gui.starts[0][k] for k in ("kind", "hz", "doing")], ["ft8", 5357000, "Listening: FT8 on 60m"])
        call = next(s for s in got["stations"] if s["call"] == "M7TKE")
        self.assertEqual((call["country"], call["distance_km"], call["snr_db"], call["band"]), ("England", 12, -5, "60m"))
        self.assertIn("5357.7 kHz: CQ M7TKE IO93", " ".join(got["heard"]))
        self.assertEqual(self.over({"search": "spain"})["stations_heard"], 1)

    def test_round(self):
        self.gui.air = {("ft8", 14074000): {"rows": FT8[:1]}, ("ft4", 14080000): {"rows": FT8[1:]}}
        got = self.tool(self.key, "listen", {"modes": ["ft8", "ft4"], "where": ["20m", "60m"], "minutes": 0.1,
                                             "seconds_each": 5, "wait_seconds": 0})
        self.assertEqual(got["state"], "listening")
        self.assertIn("has the receiver", self.tool(self.key, "listen", {"modes": ["cw"]}))
        self.assertIn("has the receiver", self.tool(self.key, "scan_bands", {"where": ["20m"]}))
        got = self.over()
        self.assertEqual([s["hz"] for s in self.gui.starts][:2], [14074000, 14080000])
        self.assertEqual(len({c.get("id") for c in self.gui.starts[1:]}), 1)     # one session goes round
        self.assertEqual({s["mode"] for s in got["stations"]}, {"ft8", "ft4"})

    def test_refused(self):
        for args, why in (({"modes": ["rtty"], "where": ["60m"]}, "give one in kHz"), ({"modes": ["ft8"], "where": ["90m"]}, "no band"),
                          ({"modes": ["psk63"], "where": ["60m"]}, "no PSK31 frequency"), ({"modes": []}, "modes"),
                          ({"modes": ["activity", "cw"]}, "alone"), ({"modes": ["ft9"]}, "modes")):
            self.assertIn(why, self.tool(self.key, "listen", args), args)
        self.gui.refuse = "The FT8 app is open"
        self.assertEqual(self.tool(self.key, "listen", {"modes": ["ft8"], "where": ["20m"]}), "The FT8 app is open")

    def test_the_user_wins(self):
        self.gui.air = {"cw": {"text": "TEST", "end": True}}
        got = self.tool(self.key, "listen", {"modes": ["cw"], "where": ["7030"], "minutes": 5, "wait_seconds": 20})
        self.assertEqual(got["state"], "finished")
        self.assertIn("The user turned the dial", got["why"])

    def test_no_sense(self):
        """An answer without what it should have: the tool says so, and the next one has the receiver"""
        was, self.gui.answer = self.gui.answer, lambda cmd: {"t": "ear"} if cmd["cmd"] == "rx_ear" else {"t": "rx"}
        try:
            for name, args in (("listen", {"modes": ["ale"], "where": ["7102"]}), ("scan_bands", {"where": ["7102"]}),
                               ("get_receiver", {})):
                self.assertIn("failed on the radio", self.tool(self.key, name, args))
        finally:
            self.gui.answer = was
        self.assertIsNone(ls.taken)

    def test_stop(self):
        self.tool(self.key, "listen", {"modes": ["rtty"], "where": ["14085"], "minutes": 60, "wait_seconds": 0, "baud": 50,
                                       "shift_hz": 450, "reverse": True})
        self.assertEqual([self.gui.starts[0][k] for k in ("rate", "shift", "reverse")], [5000, 450, True])
        self.assertEqual(self.tool(self.key, "stop_listening")["why"], "Stopped")


class Watch(Base):
    def heard(self, terms, air, modes=("ft8",), where=("20m",), **more):
        self.gui.air = air
        return self.tool(self.key, "listen", dict({"modes": list(modes), "where": list(where), "watch_for": terms,
                                                   "minutes": 0.1, "wait_seconds": 20}, **more))

    def test_first_hit_ends_it(self):
        for term in ("M7TKE", "m7*", "England", "UK", "Europe", "IO93", "cq m7tke"):
            got = self.heard([term], {"ft8": {"rows": FT8[:1]}}, minutes=30)
            self.assertEqual((got["state"], got["why"]), ("finished", "Heard what it waited for"), term)
            self.assertEqual((got["hits"][0]["for"], got["hits"][0]["call"]), (term, "M7TKE"))

    def test_only_named(self):
        got = self.heard(["K1JT"], {"ft8": {"rows": FT8}}, wait_seconds=3, minutes=1)     # someone called it: go on waiting
        self.assertEqual((got["state"], got["hits"][0]["how"]), ("listening", "named"))
        self.tool(self.key, "stop_listening")

    def test_nothing(self):
        got = self.heard(["France", "F*", "JN18"], {"ft8": {"rows": FT8}})
        self.assertEqual((got["why"], got["hits"]), ("The time is up", []))

    def test_keep_going(self):
        self.heard(["Spain", "England"], {"ft8": {"rows": FT8}}, keep_going=True, wait_seconds=0)
        self.assertEqual({h["for"] for h in self.over()["hits"]}, {"Spain", "England"})

    def test_morse(self):
        got = self.heard(["England"], {"cw": {"text": "CQ CQ DE M7TKE M7TKE K"}}, ("cw",), ("7030",), minutes=5)
        self.assertEqual((got["why"], got["hits"][0]["call"], got["stations"][0]["country"]),
                         ("Heard what it waited for", "M7TKE", "England"))

    def test_morse_on_a_band(self):
        """Every signal in 5 kHz at once, only where the spectrum has some: the stand-in's are 14036 and 14058"""
        self.gui.air = {"morse": {"rows": [
            {"audio_hz": 700, "wpm": 22, "over_noise_db": 20, "text": "CQ CQ DE EA5XYZ EA5XYZ K"},
            {"audio_hz": 2900, "wpm": 14, "over_noise_db": 12, "text": "TEST DE M7TKE"}]}}
        got = self.tool(self.key, "listen", {"modes": ["cw"], "where": ["20m"], "minutes": 0.1, "wait_seconds": 30})
        self.assertEqual(got["what"], "CW on 20m")
        at = [c["hz"] for c in self.gui.starts if c["kind"] == "morse"][1:]     # the first is before the look
        self.assertTrue(at and all(any(hz < s < hz + 5000 for s in (14036100, 14058000)) for hz in at), at)
        self.assertEqual({(s["call"], s["country"], s["wpm"], s["mode"]) for s in got["stations"]},
                         {("EA5XYZ", "Spain", 22, "cw"), ("M7TKE", "England", 14, "cw")})

    def test_morse_watch(self):
        self.gui.air = {"morse": {"rows": [{"audio_hz": 700, "wpm": 22, "over_noise_db": 20, "text": "CQ DE EA5XYZ K"}]}}
        got = self.tool(self.key, "listen", {"modes": ["cw"], "where": ["7010-7030"], "minutes": 5, "wait_seconds": 30,
                                             "watch_for": ["Spain"]})
        self.assertEqual((got["why"], got["hits"][0]["call"]), ("Heard what it waited for", "EA5XYZ"))
        self.assertIn("a range is for", self.tool(self.key, "listen", {"modes": ["rtty"], "where": ["7010-7030"]}))

    def test_activity_on_a_range(self):
        """All of it at once: what is there when it begins is told, and what comes up is the hit"""
        args = {"modes": ["activity"], "where": ["14100-14250"], "minutes": 5, "wait_seconds": 3}
        got = self.tool(self.key, "listen", args)
        self.assertEqual((got["state"], got["hits"], [h["what"] for h in got["heard"]]), ("listening", [], ["there already"] * 2))
        self.gui.new = 200
        got = self.over()
        self.gui.new = None
        self.assertEqual((got["why"], got["hits"][0]["what"], round(got["hits"][0]["frequency_khz"])),
                         ("Heard what it waited for", "a signal", 14119))
        self.assertEqual(len(self.gui.starts), 1)       # nothing was tuned meanwhile

    def test_activity_together(self):
        self.tool(self.key, "listen", {"modes": ["activity"], "where": ["14200", "14230", "14285", "3760"], "minutes": 0.1,
                                       "wait_seconds": 0, "keep_going": True})
        self.over()
        self.assertEqual({c["hz"] for c in self.gui.starts}, {14244000, 3758500})      # two views, not four

    def test_activity(self):
        got = self.tool(self.key, "listen", {"modes": ["activity"], "where": ["14200"], "minutes": 5, "wait_seconds": 20})
        self.assertEqual((got["why"], got["hits"][0]["what"]), ("Heard what it waited for", "a signal"))


class Pictures(Base):
    def test_sstv(self):
        name = "sstv-20261230-183000.png"
        with open(f"{self.root}/sstv/{name}", "wb") as f:
            f.write(PNG + b"the picture")
        self.gui.air = {"sstv": {"rows": [{"picture": f"/mnt/sstv/{name}", "sstv_mode": "Martin M1", "lines": 256}]}}
        got = self.tool(self.key, "listen", {"modes": ["sstv"], "where": ["14230"], "minutes": 0.1, "wait_seconds": 20})
        row = got["heard"][0]
        self.assertEqual((row["picture"], row["sstv_mode"], row["frequency_khz"]), (name, "Martin M1", 14230))
        path = row["link"].split(t.HOST, 1)[1]
        status, head, data = t.request(apps.app, "GET", path)
        self.assertEqual((status, head["content-type"], data), (200, "image/png", PNG + b"the picture"))

    def test_sstv_below_10_mhz(self):
        self.tool(self.key, "listen", {"modes": ["sstv"], "where": ["3730"], "minutes": 0.1, "wait_seconds": 20})
        self.assertEqual(self.gui.starts[0]["kind"], "sstv-lsb")

    def test_hell(self):
        self.gui.air = {"hell": {"columns": "#" * 6 + "[" * 8 + "#" * 14 * 400}}
        _, _, got = self.rpc(self.key, "tools/call", {"name": "listen", "arguments": {
            "modes": ["hell"], "where": ["14063"], "minutes": 0.1, "wait_seconds": 20}})
        self.assertEqual(base64.b64decode(got["result"]["content"][1]["data"])[:8], PNG)


class Look(Base):
    def test_scan(self):
        got = self.tool(self.key, "scan_bands", {"where": ["40m", "6195"], "seconds_each": 0.5})
        band, one = got["scanned"]
        self.assertEqual((band["where"], band["noise_dbm"], band["signals"][0]["over_noise_db"]), ("40m", -120, 40))
        self.assertTrue(7000 <= band["signals"][0]["frequency_khz"] <= 7200)
        self.assertEqual((one["where"], one["something_there"], one["over_noise_db"]), ("6195 kHz", True, 40))
        self.assertEqual({c["kind"] for c in self.gui.starts}, {"look"})
        self.assertIn("in parts", self.tool(self.key, "scan_bands", {"where": ["1000-30000"], "seconds_each": 5}))

    def test_scan_edges(self):
        """80 m ends at 3800 in Region 1 and at 4000 elsewhere"""
        for region, middles in ((1, [3575, 3725]), (2, [3583.333, 3750, 3916.667])):
            self.gui.starts.clear()
            with mock.patch.dict(self.gui.state, region=region):
                self.tool(self.key, "scan_bands", {"where": ["80m"], "seconds_each": 0.5})
            self.assertEqual([c["hz"] / 1000 for c in self.gui.starts], middles)

    def test_scan_long(self):
        """A crowded answer is cut, the places alike, and says how many there were"""
        many = [{"frequency_khz": 7000 + i, "over_noise_db": 20, "width_khz": 0.1} for i in range(100)]
        with mock.patch.object(ls, "peaks", lambda last, db, over: (-120, many)):
            got = self.tool(self.key, "scan_bands", {"where": ["7000-7100"] * 5, "seconds_each": 0.5, "max": 100})
        self.assertEqual([(len(p["signals"]), p["signals_found"]) for p in got["scanned"]], [(60, 100)] * 5)

    def test_analyze(self):
        wide = 100
        self.gui.air = {"signal": {"rows": [{"at": time.time(), "seconds": 5, "signals": [
            {"hz": 2000, "strongest_hz": 2085, "low_hz": 1890, "high_hz": 2110, "width_hz": 220, "in_one_line_pct": 40,
             "on_off_db": 2, "level_varies_pct": 5, "tones_hz": [1915, 2085], "tone_spacing_hz": 170, "symbols_per_s": 45.4}],
            "waterfall": {"width": wide, "seconds": 5, "low_hz": 100, "high_hz": 3900, "levels": "+" * wide * 50}}]}}
        _, _, got = self.rpc(self.key, "tools/call", {"name": "analyze_signal", "arguments": {"frequency_khz": 14085}})
        self.assertFalse(got["result"]["isError"], got)
        self.assertEqual(got["result"]["content"][1]["mimeType"], "image/png")
        s = got["result"]["structuredContent"]["signals"][0]
        self.assertTrue(s["looks_like"][0].startswith("RTTY as radio amateurs"))
        self.assertEqual((s["middle_khz"], s["tones_khz"]), (14085, [14084.915, 14085.085]))

    def test_analyze_here(self):
        """With no frequency, what the user hears on the VFO in use: beside the dial on a sideband, at it elsewhere"""
        for vfo, mode, middle in (("A", "AM", 7100), ("B", "USB", 7101.5), ("B", "LSB-D", 7098.5), ("A", "CW", 7100)):
            state = {"vfo": vfo, "vfos": {"A": {"hz": 3600000, "mode": "FM"}, "B": {"hz": 3600000, "mode": "FM"},
                                          vfo: {"hz": 7100000, "mode": mode}}}
            self.gui.starts.clear()
            self.gui.air = {"signal": {"rows": [{"at": time.time(), "seconds": 5, "signals": [], "waterfall": {
                "width": 100, "seconds": 5, "low_hz": 100, "high_hz": 3900, "levels": "+" * 5000}}]}}
            with mock.patch.dict(self.gui.state, state):
                self.tool(self.key, "analyze_signal", {})
            self.assertEqual(self.gui.starts[0]["hz"], middle * 1000, (vfo, mode))

    def test_beacons(self):
        self.gui.air = {"beacons": {"rows": [{"beacon": "4U1UN", "where": "New York", "heard": True, "snr_db": 14, "down_to": "1 W"},
                                             {"beacon": "OH2B", "where": "Finland", "heard": False}]}}
        got = self.tool(self.key, "check_beacons", {"bands": ["20m"], "wait_seconds": 20})
        self.assertEqual((got["beacons"][0]["beacon"], got["not_heard"]), ("4U1UN", {"20m": ["OH2B"]}))


class Record(Base):
    def record(self, args, **air):
        self.gui.air = {k: v for k, v in air.items()}
        return self.tool(self.key, "record", dict({"seconds": 2, "wait_seconds": 20}, **args))

    def test_audio(self):
        name = "mcp-20261230-183000-6195kHz-AM.mp3"
        with open(f"{self.root}/rec/{name}", "wb") as f:
            f.write(b"sound")
        got = self.record({}, record={"file": name, "recording": True})
        self.assertEqual((got["file"], got["frequency_khz"], self.gui.starts[0]["mode"]), (name, 6195, "AM"))
        path = got["link"].split(t.HOST, 1)[1]
        for app in (apps.app, m.entrance):
            status, head, data = t.request(app, "GET", path)
            self.assertEqual((status, data, head["cache-control"]), (200, b"sound", "private, no-store"))
        until, rest = path[len("/mcp/file/"):].split("-", 1)
        sign = rest.split("/")[0]
        for bad in (f"{until}-{'0' * 40}/rec/{name}", f"{int(until) + 9}-{sign}/rec/{name}", f"{until}-{sign}/rec/other.mp3",
                    f"{until}-{sign}/sstv/{name}", f"{until}-{sign}/rec/..%2Fmcp.json", f"{until}-{sign}/keys/{name}"):
            self.assertEqual(t.request(m.entrance, "GET", "/mcp/file/" + bad)[0], 404, bad)
        old = int(time.monotonic()) - 1
        self.assertEqual(t.request(m.entrance, "GET", f"/mcp/file/{old}-{mcp_files.signature(old, 'rec', name)}/rec/{name}")[0], 404)
        self.web("POST", "/api/mcp", {"enabled": False})
        self.assertEqual(t.request(m.entrance, "GET", path)[0], 403)

    def test_link_by_the_tunnel(self):
        got = self.tool(self.key, "record", {"seconds": 1, "wait_seconds": 20, "vfo": "B"}, app=m.entrance, host="radio.example.org",
                        peer="127.0.0.1")
        self.assertEqual((got["frequency_khz"], got["mode"]), (7074, "USB"))
        self.assertNotIn("link", got)           # the stand-in made no file

    def test_spectrum(self):
        got = self.record({"kind": "spectrum", "span_khz": 90, "seconds": 3})
        self.assertTrue(got["file"].startswith("mcp-") and got["file"].endswith("-6195kHz-96kHz.csv"), got)
        with open(f"{self.root}/rec/{got['file']}") as f:
            lines = f.read().splitlines()
        self.assertGreaterEqual(len(lines), 3)
        self.assertEqual({len(line.split(",")) for line in lines}, {961})
        self.assertEqual(lines[0].split(",")[:2], ["utc", "6147.000"])

    def test_no_room(self):
        self.assertIn("not enough room", self.record({"kind": "signal", "seconds": 14400}) if self.full() else "not enough room")

    def full(self):
        import shutil
        import types
        was = shutil.disk_usage
        self.addCleanup(setattr, ls, "shutil", ls.shutil)
        ls.shutil = types.SimpleNamespace(disk_usage=lambda p: was(p)._replace(free=300 * 1000 * 1000))
        return True


if __name__ == "__main__":
    assert settings
    unittest.main()
