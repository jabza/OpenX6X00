"""What the tools of the MCP server share (mcp_server.py, mcp_info.py and mcp_listen.py): the question to the radio's
screen program, a refusal, the spectrum, and the words their arguments are described in."""

import contextlib
import os
import statistics
import threading
import time

import bottle

from . import apps


class Refused(Exception):
    """Why a tool did not do it, for the model to read"""


def behind():
    """This thread's work waits for the radio's own: the screen, the audio, the decoders and the web pages come first"""
    with contextlib.suppress(OSError):
        os.setpriority(os.PRIO_PROCESS, threading.get_native_id(), 10)      # Linux: of one thread


def client_name():
    """Who asks, for the radio's screen"""
    try:
        return bottle.request.environ.get("mcp.client", "MCP")
    except RuntimeError:        # no request: a job's thread
        return "MCP"


def ask(cmd, **fields):
    reply = apps.display_call(dict(fields, cmd=cmd))
    if not isinstance(reply, dict):
        raise Refused("The radio's screen program doesn't answer")
    if reply.get("t") == "err":
        raise Refused(str(reply.get("err", "Refused")))
    return reply


def khz(hz):
    return round(hz / 1000, 3)


def to_hz(value):
    return int(round(value * 1000))


VFOS = ("A", "B")


def dial_of(args, now=None):
    """(Hz, mode) of what a tool is to look at: the frequency_khz given, or a VFO's own, the one in use unless named.
    The mode None: not known for a frequency"""
    if "frequency_khz" in args:
        if "vfo" in args:
            raise Refused("Give a frequency or a VFO, not both")
        return to_hz(args["frequency_khz"]), None
    now = now or ask("rx_get")
    vfo = now["vfos"][args.get("vfo", now["vfo"])]
    return vfo["hz"], vfo["mode"]


def s_units(dbm):
    """S9 is -73 dBm, 6 dB an S unit, as the radio's own meter"""
    if dbm > -73:
        return f"S9+{round(dbm + 73)}" if dbm >= -72.5 else "S9"
    return f"S{max(0, round(9 + (dbm + 73) / 6))}"


def spectra(seconds):
    """The spectra of so long, the settling ones after a tune left out: (the last one's answer, dB a bin averaged)"""
    got, seen, last, end = [], None, None, time.monotonic() + seconds
    while time.monotonic() < end or not got:
        r = ask("rx_spectrum")
        if last and (r["centre"], r["span"], len(r["tenths"])) != (last["centre"], last["span"], len(last["tenths"])):
            got = []            # tuned meanwhile: the ones before are of another place
        if r["seq"] != seen and not r["settling"]:
            got.append(r["tenths"])
            seen, last = r["seq"], r
        if not got and time.monotonic() > end + 3:
            raise Refused("No spectrum now: the radio may be transmitting or asleep")
        time.sleep(0.1)
    return last, [sum(b) / len(b) / 10 for b in zip(*got)]


def glimpse(seconds, low, high):
    """As spectra() of a part of the span, for what goes on for hours: (Hz of the first bin, Hz of each, dB over the noise
    averaged). Four spectra a second are enough, and the radio sends no more than these bins"""
    got, seen, last, end = [], None, None, time.monotonic() + seconds
    while time.monotonic() < end or not got:
        r = ask("rx_spectrum", **{"from": low, "to": high})
        if last and (r["low"], len(r["tenths"])) != (last["low"], len(last["tenths"])):
            got = []
        if r["seq"] != seen and not r["settling"]:
            got.append([v - r["noise"] for v in r["tenths"]])
            seen, last = r["seq"], r
        if not got and time.monotonic() > end + 3:
            raise Refused("No spectrum now: the radio may be transmitting or asleep")
        time.sleep(0.25)
    return last["low"], last["width"], [sum(b) / len(b) / 10 for b in zip(*got)]


def noise_of(db):
    """The band's own noise: under the middle of the bins, since signals only add to them"""
    real = sorted(v for v in db if v > -900)
    return statistics.median(real[:max(1, len(real) * 2 // 3)]) if real else 0


def peaks(last, db, over):
    """The signals: runs of bins over the noise, a gap of two bins in one of them allowed, at their strongest bin. The
    FFT's bin len/2 is the centre itself"""
    noise, width, low = noise_of(db), last["span"] / len(db), last["centre"] - last["span"] / 2
    runs, gap = [], 99
    for i, v in enumerate(db):
        if v >= noise + over / 2:
            if gap > 2:
                runs.append([i, i])
            runs[-1][1] = i
            gap = 0
        else:
            gap += 1
    out = []
    for a, b in runs:
        top = max(range(a, b + 1), key=lambda i: db[i])
        if db[top] >= noise + over:
            out.append({"frequency_khz": round((low + top * width) / 1000, 1),
                        "over_noise_db": round(db[top] - noise), "width_khz": round((b - a + 1) * width / 1000, 1)})
    return noise, sorted(out, key=lambda p: -p["over_noise_db"])


def number(text, low, high, whole=False):
    return {"type": "integer" if whole else "number", "minimum": low, "maximum": high, "description": text}


def choice(text, *names):
    return {"type": "string", "enum": list(names), "description": text}


def switch(text):
    return {"type": "boolean", "description": text}


def words(text, most=60):
    return {"type": "string", "maxLength": most, "description": text}


def several(text, most, *names):
    """A list of names, or of words when no names are given"""
    return {"type": "array", "minItems": 1, "maxItems": most, "description": text,
            "items": {"type": "string", "enum": list(names)} if names else {"type": "string", "maxLength": 40}}
