#!/usr/bin/env python3
"""Cloudflare Tunnel's helper (rootfs/usr/sbin/x6100-tunnel) on a PC, its paths moved into a new folder:

    python3 -I -B tools/mcp/tunnel_test.py [-v]

The download comes from a web server on 127.0.0.1, a Debian package made here; the program in it is a stand-in that
answers /ready and /config as cloudflared does, with what the test writes to a file, and that dials whatever address or
socket the test tells it, as cloudflared does for a route or a private network set in Cloudflare.

Parts 5 to 7 run it as the radio does, in a network and a root directory of its own: that needs root and a kernel that
permits it, and is skipped, with the reason, where it does not (a container without the rights, a normal user).

1. The key: found in the command Cloudflare shows, alone, and not in other text; kept 0600.
2. Where a tunnel leads: the entrance by its two names, http_status rules ignored, everything else named.
3. The download: whole, broken off and taken further, too long, another file, another program: never installed unless
   both checksums are right.
4. The relay: big bodies both ways, an end that hung up its side, a quiet connection, one that breaks off, as many
   as it takes, its end; Cloudflare's addresses in turn.
5. The supervisor: download, connecting, no route yet, running with the radio's name; a tunnel led to the web pages is
   stopped at once and turned off, and says so; off stops the program; SIGTERM keeps the setting; the program's end
   starts it again, and so do its silence and another key; its key is in no command line; its log stays small.
6. The supervisor killed: the program ends with it, and off and status say so.
7. Shut in: the program is nobody, and reaches the entrance and Cloudflare, and no other port, address, socket or file
   of this computer. When the system refuses any part of that, it does not run.
"""
import base64
import contextlib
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
PROGRAM = """#!%s -I
import hashlib, http.server, json, os, signal, socket, sys, urllib.parse
root = %r
with open(root + "/edge") as f:
    if json.load(f).get("stubborn"):
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
with open(root + "/started", "a") as f:
    key = hashlib.sha256(os.environ["TUNNEL_TOKEN"].encode()).hexdigest()
    f.write(json.dumps([sys.argv[1:], key, os.getpid()]) + "\\n")
def say(what):
    print("2026-12-30T19:00:00Z ERR " + what, file=sys.stderr, flush=True)
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(root + "/edge") as f:
            edge = json.load(f)
        if edge.get("exit"):
            say("Register tunnel error from server side error=\\"Unauthorized: Invalid tunnel secret\\"")
            os._exit(1)
        if edge.get("deaf"):
            return
        url = urllib.parse.urlsplit(self.path)
        ask = dict(urllib.parse.parse_qsl(url.query))
        code, answer = 200, {"version": edge["version"], "config": {"ingress": edge["ingress"]}}
        if url.path == "/ready":
            code, answer = 200 if edge["ready"] else 503, {"readyConnections": edge["ready"]}
        elif url.path == "/dial":
            try:
                if "path" in ask:
                    s = socket.socket(socket.AF_UNIX)
                    s.settimeout(3)
                    s.connect(ask["path"].replace("@", chr(0)))
                else:
                    s = socket.create_connection((ask["ip"], int(ask["port"])), timeout=3)
                s.sendall(b"hello")
                s.shutdown(socket.SHUT_WR)
                answer = {"got": s.makefile("rb").read().decode()}
            except OSError as e:
                answer = {"error": e.strerror or str(e)}
        elif url.path == "/list":
            try:
                answer = {"names": sorted(os.listdir(ask["path"]))}
            except OSError as e:
                answer = {"error": e.strerror}
        elif url.path == "/flood":
            for n in range(int(ask["lines"])):
                say("flood " + "x" * 1000)
            say("the last line")
        self.send_response(code)
        self.end_headers()
        self.wfile.write(json.dumps(answer).encode())
    def log_message(self, *a): pass
host, port = sys.argv[sys.argv.index("--metrics") + 1].split(":")
http.server.ThreadingHTTPServer((host, int(port)), H).serve_forever()
"""
OTHER_KEY = base64.b64encode(json.dumps({"a": "b" * 32, "t": "2" * 36, "s": "x" * 40}).encode()).decode()


def load():
    loader = importlib.machinery.SourceFileLoader("x6100_tunnel", SCRIPT)
    mod = importlib.util.module_from_spec(importlib.util.spec_from_loader("x6100_tunnel", loader))
    loader.exec_module(mod)
    return mod


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def refused():
    """Why this system does not let the program be shut in, or None: tried in a process of its own"""
    if os.geteuid() != 0:
        return "needs root"
    r = subprocess.run([sys.executable, "-I", "-c", "import ctypes, os; c = ctypes.CDLL(None, use_errno=True); "
                        "raise SystemExit(c.unshare(0x40020000) and os.strerror(ctypes.get_errno()))"],
                       capture_output=True, text=True)
    return f"this system permits no network and mount namespaces: {r.stderr.strip()}" if r.returncode else None


REFUSED = refused()


def gone(pid):
    """A process that ended, also one that nobody has asked for yet"""
    try:
        with open(f"/proc/{pid}/stat") as f:
            return f.read().rpartition(")")[2].split()[0] == "Z"
    except OSError:
        return True


@contextlib.contextmanager
def listener(at, answer=None, family=socket.AF_INET):
    """Answers each connection, when its asker hung up its side, with `answer` or with what it sent"""
    s = socket.socket(family)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(at)
    s.listen(16)

    def one(c):
        with c, contextlib.suppress(OSError):
            data = b"".join(iter(lambda: c.recv(65536), b""))
            c.sendall(answer or data)

    def run():
        with contextlib.suppress(OSError):
            while True:
                threading.Thread(target=one, args=(s.accept()[0],), daemon=True).start()
    threading.Thread(target=run, daemon=True).start()
    try:
        yield s.getsockname()
    finally:
        with contextlib.suppress(OSError):
            s.shutdown(socket.SHUT_RDWR)
        s.close()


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
        os.chmod(r, 0o755)
        self.shared = r + "/shared"             # what the stand-in reads and writes: also there where it is shut in
        os.mkdir(self.shared)
        os.chmod(self.shared, 0o777)
        self.t = t = load()
        t.CONF, t.DIR, t.KEY, t.RUN = r + "/tunnel.conf", r + "/cloudflared", r + "/etc/key", r + "/run"
        t.BIN = os.path.join(t.DIR, "cloudflared-" + t.VERSION)
        t.STATUS, t.LOCK, t.LOG = (os.path.join(t.RUN, n) for n in ("status", "lock", "log"))
        t.METRICS, t.POLL = free_port(), 0.1
        self.program = (PROGRAM % (os.path.realpath(sys.executable), self.shared)).encode()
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
        self.key(OTHER_KEY)
        self.assertEqual(self.t.key_read(), OTHER_KEY)
        self.assertTrue(self.t.enabled())       # the supervisor starts the program again on it
        self.t.cmd_forget()
        self.assertIsNone(self.t.key_read())
        self.assertFalse(self.t.enabled())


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


class Relay(Base):
    def setUp(self):
        super().setUp()
        self.door = socket.create_server(("127.0.0.1", 0))
        self.addCleanup(self.door.close)

    def relay(self, at):
        relay = self.t.Relay([(self.door, lambda: socket.create_connection(at, timeout=5))])
        self.addCleanup(relay.close)
        return relay

    def connect(self):
        s = socket.create_connection(self.door.getsockname(), timeout=10)
        self.addCleanup(s.close)
        return s

    def test_both_ways(self):
        body = os.urandom(1 << 20) * 8
        with listener(("127.0.0.1", 0)) as at:  # it answers only after the other end hung up its side
            relay = self.relay(at)
            for data in (b"hello", body):
                s = self.connect()
                threading.Thread(target=lambda: (s.sendall(data), s.shutdown(socket.SHUT_WR)), daemon=True).start()
                self.assertTrue(s.makefile("rb").read() == data)
            self.settle(relay)

    def settle(self, relay, count=0):
        end = time.monotonic() + 5
        while sum(map(len, relay.open.values())) != count and time.monotonic() < end:
            time.sleep(0.02)
        self.assertEqual(sum(map(len, relay.open.values())), count)

    def far(self):
        """A connection through the relay and its other end, in hand"""
        s, far = self.connect(), self.beyond.accept()[0]
        self.addCleanup(far.close)
        return s, far

    def test_quiet_broken_full_closed(self):
        self.t.Relay.CONNECTIONS = 2
        self.beyond = socket.create_server(("127.0.0.1", 0))
        self.beyond.settimeout(5)
        self.addCleanup(self.beyond.close)
        relay = self.relay(self.beyond.getsockname())
        a, far_a = self.far()
        b, far_b = self.far()
        time.sleep(2)                           # quiet
        for x, y in ((a, far_a), (far_a, a), (b, far_b)):
            x.sendall(b"still here")
            self.assertEqual(y.recv(100), b"still here")
        self.assertEqual(self.connect().recv(1), b"")   # one more than it takes
        far_b.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, b"\1\0\0\0\0\0\0\0")
        far_b.close()                           # breaks off
        with contextlib.suppress(ConnectionError):
            self.assertEqual(b.recv(1), b"")
        self.settle(relay, 1)
        far_a.shutdown(socket.SHUT_WR)          # one side only: the other goes on
        self.assertEqual(a.recv(1), b"")
        a.sendall(b"more")
        self.assertEqual(far_a.recv(100), b"more")
        c, far_c = self.far()
        relay.close()
        for s in (c, far_c, far_a):
            with contextlib.suppress(ConnectionError):
                self.assertEqual(s.recv(1), b"")
        self.settle(relay)
        self.assertRaises(OSError, self.connect)

    def test_nobody_there(self):
        relay = self.relay(("127.0.0.1", free_port()))
        self.assertEqual(self.connect().recv(1), b"")
        self.assertIn("refused", relay.why)

    def test_addresses_in_turn(self):
        t, asked = self.t, []
        with listener(("127.0.0.2", 0)) as (_, t.EDGE_PORT), listener(("127.0.0.3", t.EDGE_PORT)):
            real, there = socket.getaddrinfo, ["::1", "127.0.0.2", "127.0.0.2", "127.0.0.3", "127.0.0.4"]
            family = lambda ip: socket.AF_INET6 if ":" in ip else socket.AF_INET

            def look_up(name, *a, **kw):
                if name != "edge":
                    return real(name, *a, **kw)
                asked.append(name)
                return [(family(ip), socket.SOCK_STREAM, 6, "", (ip, t.EDGE_PORT)) for ip in there]
            socket.getaddrinfo = look_up
            try:
                edge = t.Edge("edge")
                got = []
                for _ in range(4):
                    with edge.dial() as s:
                        got.append(s.getpeername()[0])
                        self.assertTrue(s.getsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE))
                self.assertEqual(got, ["127.0.0.2", "127.0.0.3", "127.0.0.2", "127.0.0.2"])     # nobody at the last
                self.assertEqual(len(asked), 4)
                there[:] = ["127.0.0.4"]
                self.assertRaises(OSError, edge.dial)
            finally:
                socket.getaddrinfo = real


@unittest.skipIf(REFUSED, REFUSED)
class Supervisor(Base):
    END = {"hostname": "", "service": "http_status:404"}

    def setUp(self):
        super().setUp()
        self.key()
        self.edge(ready=0, version=-1, ingress=[])
        self.t.set_enabled(True)
        self.t.ENTRANCE, self.t.EDGE_PORT = free_port(), free_port()
        self.t.EDGE = ("127.0.0.1", "127.0.0.2")        # Cloudflare's two places
        self.ROUTE = {"hostname": "Radio.example.org", "service": f"http://localhost:{self.t.ENTRANCE}"}
        self.start()

    def start(self, more=""):
        """In a process of its own, as on the radio: the same paths, set by a few lines of Python. Its root directory
        has this computer's Python besides, which the stand-in needs, and the folder it shares with the test"""
        paths = {n: getattr(self.t, n) for n in ("CONF", "DIR", "KEY", "RUN", "BIN", "STATUS", "LOCK", "LOG", "METRICS",
                                                 "POLL", "URL", "DEB_SIZE", "DEB_SHA256", "BIN_SHA256", "ENTRANCE",
                                                 "EDGE", "EDGE_PORT", "SILENT", "LOG_MAX")}
        python = os.path.realpath(sys.base_prefix)
        there = ["/usr", "/lib", "/lib64", "/bin", self.shared] + ([] if python.startswith("/usr") else [python])
        there = [path for path in there if os.path.exists(path)]
        code = f"""
import importlib.machinery as m, importlib.util as u, os
l = m.SourceFileLoader("t", {SCRIPT!r})
t = u.module_from_spec(u.spec_from_loader("t", l))
l.exec_module(t)
t.__dict__.update({paths!r})
furnish = t.furnish
def with_python(root):
    furnish(root)
    for path in {there!r}:
        if os.path.islink(path):
            os.symlink(os.readlink(path), root + path)
        else:
            os.makedirs(root + path)
            t.system("mount", path, root + path, None, t.MS_BIND, None)
t.furnish = with_python
t.launch = lambda: None
{more}
raise SystemExit(t.run())
"""
        self.sup = subprocess.Popen([sys.executable, "-I", "-B", "-c", code])

    def again(self):
        """A new supervisor, and its program on its way"""
        self.t.set_enabled(False)
        self.sup.wait(10)
        self.t.set_enabled(True)
        before = len(self.starts())
        self.start()
        self.started(before + 1)

    def started(self, times):
        end = time.monotonic() + 15
        while len(self.starts()) < times and time.monotonic() < end:
            time.sleep(0.02)
        self.assertEqual(len(self.starts()), times)

    def tearDown(self):
        if self.sup.poll() is None:
            self.t.set_enabled(False)
            self.sup.wait(10)
        super().tearDown()

    def edge(self, **kw):
        with open(self.shared + "/edge.new", "w") as f:
            json.dump(kw, f)
        os.replace(self.shared + "/edge.new", self.shared + "/edge")

    def until(self, state, seconds=15):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            st = self.t.status()
            if st.get("state") == state:
                return st
            time.sleep(0.05)
        self.fail(f"not {state}: {st}")

    def starts(self):
        try:
            with open(self.shared + "/started") as f:
                return [json.loads(line) for line in f]
        except FileNotFoundError:
            return []

    def pid(self):
        return self.starts()[-1][2]

    def running(self):
        self.edge(ready=2, version=1, ingress=[self.ROUTE, self.END])
        self.until("running")
        return self.pid()

    def ended(self, pid, seconds):
        end = time.monotonic() + seconds
        while not gone(pid) and time.monotonic() < end:
            time.sleep(0.02)
        self.assertTrue(gone(pid))

    def shown(self):
        """What `x6100-tunnel status` says"""
        was, sys.stdout = sys.stdout, io.StringIO()
        try:
            self.t.cmd_status()
            return dict(line.split("=", 1) for line in sys.stdout.getvalue().splitlines())
        finally:
            sys.stdout = was

    def ask(self, path):
        """The stand-in's answer, asked in its own network"""
        with open(f"/proc/{self.pid()}/ns/net") as net, self.t.visit("net"):
            self.t.system("setns", net.fileno(), 0)
            s = socket.socket()
        with s:
            s.settimeout(20)
            s.connect(("127.0.0.1", self.t.METRICS))
            s.sendall(f"GET /{path} HTTP/1.0\r\n\r\n".encode())
            return json.loads(s.makefile("rb").read().partition(b"\r\n\r\n")[2])

    def test_running(self):
        self.until("starting")
        self.edge(ready=2, version=0, ingress=[self.END])
        self.assertIn(self.ROUTE["service"], self.until("route")["text"])
        pid = self.running()
        self.assertEqual(self.t.status()["host"], "radio.example.org")
        self.assertEqual(self.shown()["state"], "running")
        args, key, _ = self.starts()[0]
        self.assertEqual(key, hashlib.sha256(KEY.encode()).hexdigest())
        self.assertNotIn(KEY, " ".join(args))
        self.assertIn("--no-autoupdate", args)
        self.t.set_enabled(False)
        self.assertEqual(self.sup.wait(10), 0)
        self.assertEqual(self.t.status()["state"], "off")
        self.assertTrue(gone(pid))

    def test_led_elsewhere(self):
        self.edge(ready=0, version=-1, ingress=[], stubborn=1)
        self.again()
        pid = self.running()
        self.edge(ready=2, version=2, ingress=[
            self.ROUTE, {"hostname": "web.example.org", "service": "http://localhost:80"}, self.END])
        self.ended(pid, 2)                      # at once: it is not asked to end
        st = self.until("refused")
        self.assertIn("web.example.org to http://localhost:80", st["text"])
        self.assertEqual(self.sup.wait(10), 0)
        self.assertFalse(self.t.enabled())
        self.assertEqual(self.shown()["state"], "refused")

    def test_program_ends(self):
        self.until("starting")
        self.edge(exit=1)
        self.assertIn("Invalid tunnel secret", self.until("error")["text"])
        self.edge(ready=1, version=1, ingress=[self.ROUTE, self.END])
        self.until("running", 25)
        self.assertEqual(len(self.starts()), 2)

    def test_silent(self):
        self.t.SILENT = 1
        self.again()
        pid = self.running()
        self.edge(deaf=1)
        self.assertIn("does not answer", self.until("error")["text"])
        self.ended(pid, 0)

    def test_shutdown(self):
        pid = self.running()
        self.sup.send_signal(signal.SIGTERM)
        self.assertEqual(self.sup.wait(10), 0)
        self.assertTrue(self.t.enabled())
        self.assertTrue(gone(pid))

    def test_updated(self):
        """An update puts another x6100-tunnel in its place: that one takes over. A step back to a version without
        one ends it"""
        for step in ("other", "gone"):
            mine, launched = self.shared + "/" + step, self.shared + "/launched-" + step
            shutil.copy(SCRIPT, mine)
            self.t.set_enabled(False)
            self.sup.wait(10)
            self.t.set_enabled(True)
            before = len(self.starts())
            self.start(f"t.__file__ = {mine!r}; t._mine = t.mine(); t.launch = lambda: open({launched!r}, 'w').close()")
            self.started(before + 1)
            pid = self.running()
            if step == "other":
                shutil.copy(SCRIPT, mine + ".new")
                os.replace(mine + ".new", mine)
            else:
                os.remove(mine)
            self.assertEqual(self.sup.wait(10), 0)
            self.assertTrue(gone(pid))
            self.assertEqual(os.path.exists(launched), step == "other")

    def test_one_only(self):
        self.until("starting")
        self.assertEqual(self.t.run(), 0)       # the lock is the other's

    def test_other_key(self):
        was = self.running()
        self.key(OTHER_KEY)                     # and no off and on that it could see
        self.ended(was, 10)
        self.started(2)
        self.assertEqual([key for _, key, _ in self.starts()],
                         [hashlib.sha256(k.encode()).hexdigest() for k in (KEY, OTHER_KEY)])
        self.until("running")

    def test_log(self):
        self.running()
        self.ask("flood?lines=3000")            # 3 MB
        for path in (self.t.LOG, self.t.LOG + ".old"):
            self.assertLessEqual(os.path.getsize(path), self.t.LOG_MAX)
        self.assertEqual(self.until("running")["state"], "running")
        self.edge(ready=1, version=1, ingress=[self.ROUTE, self.END], exit=1)
        self.assertIn("Invalid tunnel secret", self.until("error")["text"])

    def test_killed(self):
        pid = self.running()
        self.sup.kill()
        self.sup.wait()
        self.ended(pid, 2)
        self.assertEqual(self.t.status()["state"], "running")   # what it wrote last
        self.assertEqual((self.shown()["state"], self.shown()["enabled"]), ("error", "1"))
        self.assertNotIn("host", self.shown())
        self.t.cmd_off()
        self.assertEqual(self.t.status()["state"], "off")
        self.assertEqual(self.shown()["enabled"], "0")

    def test_shut_in(self):
        t, pid = self.t, self.running()
        with open(f"/proc/{pid}/status") as f:
            st = dict(line.rstrip("\n").split(":\t", 1) for line in f if ":\t" in line)
        self.assertEqual((st["Uid"], st["Gid"], st["Groups"].strip(), int(st["CapEff"], 16)),
                         ("65534\t" * 3 + "65534", "65534\t" * 3 + "65534", "", 0))
        for ns in ("net", "mnt"):
            self.assertNotEqual(os.readlink(f"/proc/{pid}/ns/{ns}"), os.readlink(f"/proc/self/ns/{ns}"))
        for fd in os.listdir(f"/proc/{pid}/fd"):        # nothing of the supervisor's came along
            self.assertRegex(os.readlink(f"/proc/{pid}/fd/{fd}"), r"^(/dev/null|pipe:|socket:)")
        # What it is there for
        with listener(("127.0.0.1", t.ENTRANCE), b"the entrance"), listener(("127.0.0.1", t.EDGE_PORT), b"one"), \
                listener(("127.0.0.2", t.EDGE_PORT), b"two"):
            self.assertEqual(self.ask(f"dial?ip=localhost&port={t.ENTRANCE}"), {"got": "the entrance"})
            self.assertEqual([self.ask(f"dial?ip=127.0.0.{n}&port={t.EDGE_PORT}") for n in range(1, 5)],
                             [{"got": "one"}, {"got": "two"}] * 2)
        # Another port of this computer, this computer's own address, a private network, sockets: whatever /config says
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            lan = "127.0.0.1"
            with contextlib.suppress(OSError):
                s.connect(("192.0.2.1", 9))     # sends nothing
                lan = s.getsockname()[0]
        path = f"/tmp/x6100-tun-{os.getpid()}.sock"
        with listener(("0.0.0.0", 0), b"reached") as (_, port), listener(path, b"reached", socket.AF_UNIX), \
                listener("\0" + path, b"reached", socket.AF_UNIX):
            try:
                os.chmod(path, 0o666)
                for ip in ("127.0.0.1", lan):
                    with socket.create_connection((ip, port), timeout=3) as s:
                        s.shutdown(socket.SHUT_WR)
                        self.assertEqual(s.makefile("rb").read(), b"reached")   # it is there for everyone else
                    self.assertIn("error", self.ask(f"dial?ip={ip}&port={port}"))
                for ip in ("192.168.1.1", "10.0.0.1", "1.1.1.1", "::1"):
                    self.assertIn("error", self.ask(f"dial?ip={ip}&port={port}"))
                self.assertEqual(self.ask(f"dial?path={path}"), {"error": "No such file or directory"})
                self.assertEqual(self.ask(f"dial?path=@{path}"), {"error": "Connection refused"})
            finally:
                os.remove(path)
        self.assertIn("error", self.ask("list?path=/run"))
        self.assertIn("error", self.ask("list?path=/proc"))
        self.assertEqual(self.ask("list?path=/etc"), {"names": ["hosts", "ssl"]})
        self.assertEqual(os.listdir(t.RUN + "/root"), [])       # none of it is mounted out here


@unittest.skipIf(REFUSED, REFUSED)
class Refused(Supervisor):
    """The same supervisor where the system refuses one part of it"""

    def setUp(self):
        super().setUp()
        self.t.set_enabled(False)
        self.sup.wait(10)
        with contextlib.suppress(FileNotFoundError):
            os.remove(self.shared + "/started")
        self.t.set_enabled(True)

    def test_not_run(self):
        for call in ("unshare", "mount", "pivot_root", "umount2"):
            with self.subTest(call):
                self.start(f"""
real = t.system
def refusing(name, *args):
    if name == {call!r}:
        raise OSError(1, name + ": Operation not permitted")
    real(name, *args)
t.system = refusing""")
                self.assertIn(f"does not run ({call}: Operation not permitted)", self.until("error")["text"])
                self.sup.send_signal(signal.SIGTERM)
                self.assertEqual(self.sup.wait(10), 0)
                self.assertEqual(self.starts(), [])
                os.remove(self.t.STATUS)


for name in dir(Supervisor):                    # only its own test, not those it inherits
    if name.startswith("test_"):
        setattr(Refused, name, None)


if __name__ == "__main__":
    unittest.main()
