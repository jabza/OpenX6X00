#!/usr/bin/env python3
"""Cloudflare Tunnel's helper (rootfs/usr/sbin/x6100-tunnel) on a PC, its paths moved into a new folder:

    python3 -I -B tools/mcp/tunnel_test.py [-v]

The download comes from a web server on 127.0.0.1, a Debian package made here; the program in it is a stand-in that
answers /ready and /config as cloudflared does, with what the test writes to a file.

1. The key: found in the command Cloudflare shows, alone, and not in other text; kept 0600.
2. Where a tunnel leads: the entrance by its two names, http_status rules ignored, everything else named.
3. The download: whole, broken off and taken further, too long, another file, another program: never installed unless
   both checksums are right.
4. The supervisor: download, connecting, no route yet, running with the radio's name; a tunnel led to the web pages is
   stopped and turned off, and says so; off stops the program; SIGTERM keeps the setting; the program's end starts it
   again; its key is in no command line.
"""
import base64
import gzip
import hashlib
import http.server
import importlib.machinery
import importlib.util
import io
import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "..", "rootfs", "usr", "sbin", "x6100-tunnel")
KEY = base64.b64encode(json.dumps({"a": "a" * 32, "t": "11111111-1111-1111-1111-111111111111", "s": "c2VjcmV0" * 5})
                       .encode()).decode()
PROGRAM = """#!%s
import http.server, json, os, sys
root = %r
with open(root + "/started", "a") as f:
    f.write(json.dumps([sys.argv[1:], "TUNNEL_TOKEN" in os.environ]) + "\\n")
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(root + "/edge") as f:
            edge = json.load(f)
        if edge.get("exit"):
            print("2026-12-30T19:00:00Z ERR Register tunnel error from server side error=\\"Unauthorized: Invalid tunnel secret\\"", file=sys.stderr, flush=True)
            os._exit(1)
        ready = self.path == "/ready"
        self.send_response(503 if ready and not edge["ready"] else 200)
        self.end_headers()
        self.wfile.write(json.dumps({"readyConnections": edge["ready"]} if ready else
            {"version": edge["version"], "config": {"ingress": edge["ingress"]}}).encode())
    def log_message(self, *a): pass
host, port = sys.argv[sys.argv.index("--metrics") + 1].split(":")
http.server.HTTPServer((host, int(port)), H).serve_forever()
"""


def load():
    loader = importlib.machinery.SourceFileLoader("x6100_tunnel", SCRIPT)
    mod = importlib.util.module_from_spec(importlib.util.spec_from_loader("x6100_tunnel", loader))
    loader.exec_module(mod)
    return mod


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def package(program, name="./usr/bin/cloudflared"):
    tar = io.BytesIO()
    with tarfile.open(fileobj=tar, mode="w") as t:
        for n, data in (("./usr/share/doc/odd", b"odd"), (name, program)):
            info = tarfile.TarInfo(n)
            info.size = len(data)
            t.addfile(info, io.BytesIO(data))
    out = b"!<arch>\n"
    for n, data in (("debian-binary", b"2.0\n"), ("control.tar.gz", b"odd"), ("data.tar.gz", gzip.compress(tar.getvalue()))):
        out += f"{n:<16}{0:<12}{0:<6}{0:<6}{'100644':<8}{len(data):<10}`\n".encode() + data + b"\n" * (len(data) % 2)
    return out


class Base(unittest.TestCase):
    def setUp(self):
        self.root = r = tempfile.mkdtemp(prefix="x6100-tun.")
        self.t = t = load()
        t.CONF, t.DIR, t.KEY, t.RUN = r + "/tunnel.conf", r + "/cloudflared", r + "/etc/key", r + "/run"
        t.BIN = os.path.join(t.DIR, "cloudflared-" + t.VERSION)
        t.STATUS, t.LOCK, t.LOG = (os.path.join(t.RUN, n) for n in ("status", "lock", "log"))
        t.METRICS, t.POLL = free_port(), 0.1
        self.program = (PROGRAM % (sys.executable, r)).encode()
        self.serve(package(self.program))
        t.BIN_SHA256 = hashlib.sha256(self.program).hexdigest()

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        shutil.rmtree(self.root, ignore_errors=True)

    def serve(self, deb):
        """The package on 127.0.0.1; self.cut: how many bytes an answer ends after"""
        test, self.deb, self.cut, self.ranges = self, deb, None, []

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                want = self.headers.get("Range")
                test.ranges.append(want)
                start = int(want[6:-1]) if want else 0
                self.send_response(206 if want else 200)
                self.end_headers()
                self.wfile.write(test.deb[start:][:test.cut])

            def log_message(self, *a):
                pass
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.t.URL = f"http://127.0.0.1:{self.server.server_port}/c.deb"
        self.t.DEB_SIZE, self.t.DEB_SHA256 = len(deb), hashlib.sha256(deb).hexdigest()

    def key(self, text=KEY):
        was, sys.stdin = sys.stdin, io.StringIO(text)
        try:
            return self.t.cmd_key()
        finally:
            sys.stdin = was


class Key(Base):
    def test_found(self):
        t = self.t
        for text in (KEY, f"  {KEY}\n", f"sudo cloudflared service install {KEY}",
                     f"docker run cloudflare/cloudflared:latest tunnel --no-autoupdate run --token {KEY}"):
            self.assertEqual(t.key_in(text), KEY)
        for text in ("", "eyJ", "cloudflared service install", KEY[3:], "eyJ" + "x" * 100,
                     base64.b64encode(b'{"alg": "none", "and": "something else that is long enough to look like one"}').decode()):
            self.assertIsNone(t.key_in(text), text)

    def test_kept(self):
        self.assertRaises(self.t.Fail, self.key, "nothing here")
        self.assertRaises(self.t.Fail, self.t.cmd_on)
        self.key()
        self.assertEqual(os.stat(self.t.KEY).st_mode & 0o777, 0o600)
        self.t.set_enabled(True)
        self.key()
        self.assertTrue(self.t.enabled())
        self.key(base64.b64encode(json.dumps({"a": "b" * 32, "t": "2" * 36, "s": "x" * 40}).encode()).decode())
        self.assertFalse(self.t.enabled())      # another tunnel: the one that runs goes
        self.t.cmd_forget()
        self.assertIsNone(self.t.key_read())


class Leads(Base):
    def test_leads(self):
        def leads(*rules):
            return self.t.leads({"config": {"ingress": [{"hostname": h, "path": None, "service": s} for h, s in rules]}})
        end = ("", "http_status:404")
        self.assertEqual(leads(("r.example.org", "http://localhost:50080"), end), (["r.example.org"], []))
        self.assertEqual(leads(("r.example.org", "http://127.0.0.1:50080/"), end)[0], ["r.example.org"])
        self.assertEqual(leads(end), ([], []))
        self.assertEqual(self.t.leads({}), ([], []))
        for service in ("http://localhost", "http://localhost:80", "https://localhost:50080", "http://192.168.1.1:50080",
                        "tcp://localhost:50080", "ssh://localhost:22", "http://localhost:50001", "http://localhost:x",
                        "unix:/tmp/x6100_cfg.sock", "hello_world", "bastion", ""):
            self.assertEqual(leads(("r.example.org", service), end), ([], [("r.example.org", service)]))
        self.assertEqual(len(leads(("a", "http://localhost:50080"), ("b", "http://localhost:80"), end)[1]), 1)


class Download(Base):
    def setUp(self):
        super().setUp()
        self.t.set_enabled(True)

    def test_whole(self):
        os.makedirs(self.t.DIR)
        open(self.t.DIR + "/cloudflared-2020.1.1", "w").close()
        self.t.download()
        self.assertEqual(os.listdir(self.t.DIR), [os.path.basename(self.t.BIN)])
        self.assertTrue(os.access(self.t.BIN, os.X_OK))

    def test_taken_further(self):
        self.cut = 100
        self.assertRaises(self.t.Fail, self.t.download)
        self.cut = None
        self.t.download()
        self.assertEqual(self.ranges, [None, "bytes=100-"])
        self.assertEqual(self.t.sha256(self.t.BIN), self.t.BIN_SHA256)

    def test_wrong(self):
        good = self.deb
        for deb in (b"x" * len(good), good + b"more", good[:-1] + b"?", b""):
            self.deb = deb
            self.assertRaises(self.t.Fail, self.t.download)
            self.assertFalse(os.path.exists(self.t.BIN))
            for name in os.listdir(self.t.DIR):
                os.remove(os.path.join(self.t.DIR, name))
        self.deb, self.t.BIN_SHA256 = good, "0" * 64
        self.assertRaises(self.t.Fail, self.t.download)
        self.assertFalse(os.path.exists(self.t.BIN))

    def test_no_program(self):
        deb = package(self.program, "./usr/bin/other")
        self.deb, self.t.DEB_SIZE, self.t.DEB_SHA256 = deb, len(deb), hashlib.sha256(deb).hexdigest()
        self.assertRaises(self.t.Fail, self.t.download)


class Supervisor(Base):
    ROUTE = {"hostname": "Radio.example.org", "service": "http://localhost:50080"}
    END = {"hostname": "", "service": "http_status:404"}

    def setUp(self):
        super().setUp()
        self.key()
        self.edge(ready=0, version=-1, ingress=[])
        self.t.set_enabled(True)
        # in a process of its own, as on the radio: the same paths, set by a line of Python
        paths = {n: getattr(self.t, n) for n in ("CONF", "DIR", "KEY", "RUN", "BIN", "STATUS", "LOCK", "LOG", "METRICS",
                                                 "POLL", "URL", "DEB_SIZE", "DEB_SHA256", "BIN_SHA256")}
        code = (f"import importlib.machinery as m, importlib.util as u; l = m.SourceFileLoader('t', {SCRIPT!r}); "
                f"t = u.module_from_spec(u.spec_from_loader('t', l)); l.exec_module(t); t.__dict__.update({paths!r}); "
                "raise SystemExit(t.run())")
        self.sup = subprocess.Popen([sys.executable, "-I", "-B", "-c", code])

    def tearDown(self):
        if self.sup.poll() is None:
            self.t.set_enabled(False)
            self.sup.wait(10)
        super().tearDown()

    def edge(self, **kw):
        with open(self.root + "/edge.new", "w") as f:
            json.dump(kw, f)
        os.replace(self.root + "/edge.new", self.root + "/edge")

    def until(self, state, seconds=15):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            st = self.t.status()
            if st.get("state") == state:
                return st
            time.sleep(0.05)
        self.fail(f"not {state}: {st}")

    def starts(self):
        with open(self.root + "/started") as f:
            return [json.loads(line) for line in f]

    def test_running(self):
        self.until("starting")
        self.edge(ready=2, version=0, ingress=[self.END])
        self.assertIn("http://localhost:50080", self.until("route")["text"])
        self.edge(ready=2, version=1, ingress=[self.ROUTE, self.END])
        self.assertEqual(self.until("running")["host"], "radio.example.org")
        args, token = self.starts()[0]
        self.assertTrue(token)
        self.assertNotIn(KEY, " ".join(args))
        self.assertIn("--no-autoupdate", args)
        self.t.set_enabled(False)
        self.assertEqual(self.sup.wait(10), 0)
        self.assertEqual(self.t.status()["state"], "off")
        self.assertEqual(self.t.local("ready"), {})

    def test_led_elsewhere(self):
        self.edge(ready=2, version=1, ingress=[self.ROUTE, {"hostname": "web.example.org", "service": "http://localhost:80"},
                                               self.END])
        st = self.until("refused")
        self.assertIn("web.example.org to http://localhost:80", st["text"])
        self.assertEqual(self.sup.wait(10), 0)
        self.assertFalse(self.t.enabled())
        self.assertEqual(self.t.local("ready"), {})
        self.assertEqual(self.t.status()["state"], "refused")

    def test_program_ends(self):
        self.until("starting")
        self.edge(exit=1)
        self.assertIn("Invalid tunnel secret", self.until("error")["text"])
        self.edge(ready=1, version=1, ingress=[self.ROUTE, self.END])
        self.until("running", 25)
        self.assertEqual(len(self.starts()), 2)

    def test_shutdown(self):
        self.edge(ready=1, version=1, ingress=[self.ROUTE, self.END])
        self.until("running")
        self.sup.send_signal(signal.SIGTERM)
        self.assertEqual(self.sup.wait(10), 0)
        self.assertTrue(self.t.enabled())
        self.assertEqual(self.t.local("ready"), {})

    def test_one_only(self):
        self.until("starting")
        self.assertEqual(self.t.run(), 0)       # the lock is the other's


if __name__ == "__main__":
    unittest.main()
