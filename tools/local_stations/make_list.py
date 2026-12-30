#!/usr/bin/env python3
"""Makes rootfs/usr/share/x6100/local_stations.csv, the FM and AM broadcast transmitters the frequency strip names by
the locator (src/local_stations.h): a line per transmitter, sorted by frequency, "kHz;lat;lon;kW;m;name", with a directed
aerial "kHz;lat;lon;kW;m;name;aerial".

  python3 -I tools/local_stations/make_list.py --fm us_fm.txt --am us_am.txt --uk TxParams.xlsx

A country not given stays as the list there has it, so one can be brought up to date without the other's files:

  python3 -I tools/local_stations/make_list.py --uk TxParams.xlsx

The sources, downloaded by hand:
  - US: the FCC's FM Query and AM Query (https://www.fcc.gov/media/radio/fm-query and am-query), all stations, output
    "text file (pipe delimited)", without a header line. US public data.
  - UK: Ofcom's technical parameters of the broadcast radio transmitters ("TxParams", from
    https://www.ofcom.org.uk/spectrum/information/radio-tech-parameters): the Excel file, or its CSV files (--uk takes
    several). Open Government Licence v3.0. The site refuses scripts: use a browser. Its columns are found by their
    names; what was found, and what was not, is printed. The DAB sheet is left out. The Channel Islands, the Isle of Man
    and Gibraltar are in it too.

Kept: the US stations with a licence, their translators and boosters, not applications, construction permits,
allotments or a station's spare transmitter; the UK ones with a power in use. The FCC's lists do not say when a licensed
station is silent. An AM station is one line, with its daytime power; one with a licence for the day alone has a "D" at
the end, in the place of the aerial, "kHz;lat;lon;kW;;name;D": the radio takes it for off from sunset to sunrise. "N" is
the other way round, a station that is on another frequency by day (WNZK, 690 kHz by day and 680 by night). The name is the UK station's own ("Classic FM"),
without the "(FM)" or the region some have in the list, in the US the call and the city ("WKIV Westerly").

The height is that of the aerial over the country around, from which the range follows: the FCC's HAAT; in the UK the
mast's on its hill, over country taken at 100 m. Empty: not known (most translators), or AM.

The aerial is what it takes off the power by bearing, from Ofcom's list (the FCC's two do not have it): 12 letters, for
north and each 30 degrees on, A for nothing, B 2 dB, C 4 dB ... Most UK aerials favour a side: without it 18 % of the
names at 90 UK towns were those of transmitters that send the other way (in York, BBC Radio Manchester on 95.1 MHz).
From this short form 2.5 % of the names differ from those by all of Ofcom's 36 bearings, all of them hardly heard.

Only the Python standard library. `make -C tools/local_stations` tests it.

SPDX-License-Identifier: LGPL-2.1-or-later
"""
import argparse
import collections
import csv
import datetime
import io
import math
import os
import re
import sys
import unicodedata
import xml.etree.ElementTree as ET
import zipfile

TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
LIST = os.path.join(TOP, "rootfs", "usr", "share", "x6100", "local_stations.csv")

FM = (87500, 108000)            # kHz: what the radios receive
AM = (525, 1710)                # medium wave
UK_BOX = (36.0, 61.5, -9.0, 2.5)    # latitudes and longitudes, from Gibraltar to Shetland: a line there is the UK's
UK_GROUND_M = 100               # the country around a UK mast

Tx = collections.namedtuple("Tx", "khz lat lon kw m name aerial", defaults=[""])      # aerial: or AM's "D", "N"


def say(text):
    print(text, file=sys.stderr)


def number(text):
    """The first number of a field ("29.5   kW", "-", "1,000"), None without one."""
    m = re.search(r"[-+]?(\d+\.?\d*|\.\d+)", str(text).replace(",", ""))
    return float(m.group()) if m else None


def plain(text):
    """Plain ASCII on one line, without the list's own separators: the radio's fonts, and one name for one station."""
    text = text.replace("\u2019", "'").replace("\u2018", "'").replace("\u2013", "-").replace("\u2014", "-")
    text = unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode()
    return re.sub(r"[;#\s]+", " ", text).strip()


def in_range(khz):
    return FM[0] <= khz <= FM[1] or AM[0] <= khz <= AM[1]


# ---- US: the FCC's lists -------------------------------------------------------------------------------------------

# The fields of a line between its |, the empty one before the first counted; the FM list has some more at the end
US_COLS = 35
CALL, FREQ, SERVICE, HOURS, STATUS, CITY, COUNTRY, FILE, KW_H, KW_V, M_H, M_V, FACILITY, LAT, LON = \
    1, 2, 3, 5, 9, 10, 12, 13, 14, 15, 16, 17, 18, 19, 23
SERVICES = ("FM", "FL", "FX", "FB", "AM")   # full service, low power, translators, boosters; not FS, the spare ones
SMALL = {"And", "At", "By", "In", "Of", "On", "The"}


def city(text):
    """"ST. MARY'S CITY" as it is written; without the FCC's "..., ETC." for the places after the first."""
    text = re.sub(r",\s*(E(T(C\.?)?)?)?$", "", plain(text))
    text = re.sub(r"[A-Za-z]+('S\b)?", lambda m: m.group().capitalize(), text)
    text = re.sub(r"\bMc([a-z])", lambda m: "Mc" + m.group(1).upper(), text)
    first, *rest = text.split(" ")
    return " ".join([first] + [w.lower() if w in SMALL else w for w in rest])


def us_degrees(c, at):
    d, m, s = (number(x) or 0 for x in c[at + 1:at + 4])
    return (d + m / 60 + s / 3600) * (-1 if c[at] in ("S", "W") else 1)


def filing(text):
    """The order of two licences of one station: the file numbers are plain numbers now, had a date in them before."""
    if text.isdigit():
        return 1, int(text)
    m = re.search(r"-(\d{8})", text)
    return 0, int(m.group(1)) if m else 0


def us_stations(path):
    """The licensed transmitters of one FCC list, FM or AM."""
    found, left, hours = {}, collections.Counter(), collections.defaultdict(set)
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            c = [x.strip() for x in line.rstrip("\r\n").split("|")]
            if len(c) < US_COLS:
                left["broken lines"] += 1
                continue
            if c[STATUS] != "LIC" or c[COUNTRY] != "US" or c[SERVICE] not in SERVICES:
                left["not licensed, not in the US or a spare transmitter"] += 1
                continue
            if not re.match(r"[KW][A-Z0-9]", c[CALL]):      # "DWAIV": a D before the call, its licence is gone
                left["licence deleted"] += 1
                continue
            am = c[SERVICE] == "AM"
            khz = round((number(c[FREQ]) or 0) * (1 if am else 1000))
            kw = max(number(c[KW_H]) or 0, 0 if am else number(c[KW_V]) or 0)
            lat, lon = us_degrees(c, LAT), us_degrees(c, LON)
            if not in_range(khz) or kw <= 0 or not (lat or lon):
                left["without a frequency, power or place"] += 1
                continue
            m = 0 if am else max(number(c[M_H]) or 0, number(c[M_V]) or 0, 0)
            name = f"{re.sub(r'-FM[0-9]*$', '', c[CALL])} {city(c[CITY])}"
            # The records of one station on one frequency are one line. AM has one for the day, the night, the critical
            # hours or round the clock: the strongest by day. FM: the latest licence
            order = (c[HOURS] in ("DAY", "UNL"), kw) if am else filing(c[FILE])
            key = c[CALL], khz, c[FACILITY]
            left["further records of a station"] += key in found
            hours[key].add(c[HOURS])
            if key not in found or order > found[key][0]:
                found[key] = order, Tx(khz, lat, lon, kw, m, name)
    day = {k for k in found if "DAY" in hours[k] and not hours[k] & {"NIG", "UNL"}}
    night = {k for k in found if hours[k] == {"NIG"} and any(d[0] == k[0] and d[2] == k[2] for d in day)}
    say(f"{path}: {len(found)} transmitters, {len(day)} of them by day only. Left out: "
        + "; ".join(f"{n} {why}" for why, n in left.items() if n))
    return [tx._replace(aerial="D" if k in day else "N" if k in night else "") for k, (_, tx) in found.items()]


# ---- UK: Ofcom's list ----------------------------------------------------------------------------------------------

# The columns by their names, in lower case and without signs: the first pattern that fits one. Of several that fit,
# the parameters in use come before the highest a licence allows
UK_COLUMNS = {
    "station":       [r"^(station|service|programme)( name)?$", r"^(station|service|programme)\b", r"^rds ps\b",
                      r"^licen[cs]e( name)?$"],
    "frequency":     [r"^(in use )?freq(uency)?\b", r"\bfreq(uency)?\b"],
    "site":          [r"^(transmitter |tx )?site( name)?$", r"^transmitter( name)?$"],
    "grid ref":      [r"\bngr\b", r"\bgrid ref"],
    "latitude":      [r"^lat"],
    "longitude":     [r"^lon"],
    "power":         [r"\be(m)?rp\b.*\btotal\b", r"\btotal\b.*\be(m)?rp\b", r"\be(m)?rp( k?w)?$", r"\bpower( k?w)?$"],
    "power hor.":    [r"\berp\b.*\b(h|hp|hor\w*)\b", r"\b(h|hp|hor\w*)\b.*\berp\b"],
    "power vert.":   [r"\berp\b.*\b(v|vp|ver\w*)\b", r"\b(v|vp|ver\w*)\b.*\berp\b"],
    "aerial height": [r"\b(ae|aer|aerial|ant|antenna|mast)\b.*\b(ht|hgt|height)\b", r"\b(ht|hgt|height)\b.*\bagl\b"],
    "site height":   [r"\bsite\b.*\b(ht|hgt|height|elevation)\b", r"\b(ht|hgt|height)\b.*\b(asl|amsl|aod)\b"],
    "in use":        [r"^in use( y n)?$", r"^(status|on air|operational)$"],
    "rds name":      [r"^rds ps\b"],
}
NOT_IN_USE = {"n", "no", "false", "0", "off", "off air", "not in use", "planned", "closed"}

# What a listener calls a station the list has under another name: the BBC's local ones, renamed since
UK_NAMES = {
    "BBC Coventry and Warwickshire": "BBC CWR",
    "BBC Guernsey": "BBC Radio Guernsey",
    "BBC Hereford and Worcester": "BBC Hereford & Worcester",
    "BBC Lincolnshire": "BBC Radio Lincolnshire",
    "BBC London 94.9": "BBC Radio London",
    "BBC Newcastle": "BBC Radio Newcastle",
    "BBC Oxford": "BBC Radio Oxford",
    "BBC Somerset": "BBC Radio Somerset",
    "BBC Tees": "BBC Radio Tees",
    "BBC WM": "BBC Radio WM",
    "BBC Wiltshire": "BBC Radio Wiltshire",
    "Talk Sport": "talkSPORT",
}
UK_NETWORKS = ("Greatest Hits Radio", "Hits Radio", "Heart")    # some of their transmitters have a region behind it
# Two stations in one name, "BBC Surrey/Sussex": which it is, by what the transmitter sends as its RDS name
UK_PAIRS = {"BBCSurry": "BBC Radio Surrey", "BBCSussx": "BBC Radio Sussex", "BBC_Ulst": "BBC Radio Ulster",
            "BBC_Fyle": "BBC Radio Foyle", "COOL_FM_": "Cool FM", "Downtown": "Downtown Radio", "CAPITAL_": "Capital",
            "Heart___": "Heart", "Chnl_103": "Channel 103", "_Soleil": "Soleil Radio"}


BEARINGS = [str(x) for x in range(0, 360, 10)]      # the names of the columns with the aerial's loss in dB


def header(text):
    return re.sub(r"[^a-z0-9]+", " ", str(text).lower().replace("in-use", "in use ")).strip()     # "In-UseERP/HP"


def uk_columns(row):
    """Where each of UK_COLUMNS is in a header row."""
    names, at = [header(x) for x in row], {}
    for what, patterns in UK_COLUMNS.items():
        for p in patterns:
            fit = [i for i, n in enumerate(names) if n and re.search(p, n)]
            if fit:
                at[what] = min(fit, key=lambda i: (bool(re.search(r"\b(max\w*|allowed|licensed|permitted)\b", names[i])),
                                                   "in use" not in names[i], i))
                break
    return at


def uk_bearings(names):
    """Where the aerials' losses in use start, in a header row: one set for each polarisation. Behind the first "Licensed
    ..." come the most a licence allows."""
    end = next((i for i, n in enumerate(names) if n.startswith("licensed ")), len(names))
    return [i for i in range(end) if names[i:i + len(BEARINGS)] == BEARINGS]


def aerial(sets):
    """The letters of an aerial, "" for one that favours no side: [(kW, its loss on each of BEARINGS)], a polarisation
    each. A letter is the mean of three bearings."""
    total = sum(kw for kw, _ in sets)
    loss = [-10 * math.log10(sum(kw * 10 ** (-db[i] / 10) for kw, db in sets) / total) for i in range(len(BEARINGS))]
    text = "".join(chr(ord("A") + min(round((loss[i - 1] + loss[i] + loss[i + 1]) / 6), 25))
                   for i in range(0, len(BEARINGS), 3))
    return text if text.strip("A") else ""


def from_grid(e, n, a, b, f0, lat0, lon0, e0, n0, shift):
    """Easting and northing on a national grid (a transverse Mercator projection on its own ellipsoid) to WGS84."""
    lat0, lon0, e2, r = math.radians(lat0), math.radians(lon0), 1 - b * b / (a * a), (a - b) / (a + b)

    def arc(lat):       # along the meridian from lat0
        d, s = lat - lat0, lat + lat0
        return b * f0 * ((1 + r + 5 / 4 * r**2 + 5 / 4 * r**3) * d
                         - (3 * r + 3 * r**2 + 21 / 8 * r**3) * math.sin(d) * math.cos(s)
                         + (15 / 8 * r**2 + 15 / 8 * r**3) * math.sin(2 * d) * math.cos(2 * s)
                         - 35 / 24 * r**3 * math.sin(3 * d) * math.cos(3 * s))

    lat = lat0
    for _ in range(10):
        lat += (n - n0 - arc(lat)) / (a * f0)
    sin, cos, t = math.sin(lat), math.cos(lat), math.tan(lat)
    nu = a * f0 / math.sqrt(1 - e2 * sin * sin)
    rho = nu * (1 - e2) / (1 - e2 * sin * sin)
    x, eta = (e - e0) / nu, nu / rho - 1
    lon = lon0 + (x - x**3 / 6 * (nu / rho + 2 * t * t) + x**5 / 120 * (5 + 28 * t * t + 24 * t**4)) / cos
    lat -= t * nu / rho * (x**2 / 2 - x**4 / 24 * (5 + 3 * t * t + eta - 9 * t * t * eta)
                           + x**6 / 720 * (61 + 90 * t * t + 45 * t**4))
    # To WGS84 by the shift of the ellipsoid's centre (NIMA TR8350.2), good to some 20 m
    nu = a / math.sqrt(1 - e2 * math.sin(lat)**2)
    x = nu * math.cos(lat) * math.cos(lon) + shift[0]
    y = nu * math.cos(lat) * math.sin(lon) + shift[1]
    z = nu * (1 - e2) * math.sin(lat) + shift[2]
    a, e2, p = 6378137.0, 0.00669437999014, math.hypot(x, y)
    for _ in range(5):
        nu = a / math.sqrt(1 - e2 * math.sin(lat)**2)
        lat = math.atan2(z + e2 * nu * math.sin(lat), p)
    return math.degrees(lat), math.degrees(math.atan2(y, x))


BRITISH = (6377563.396, 6356256.909, 0.9996012717, 49, -2, 400000, -100000, (375, -111, 431))
IRISH = (6377340.189, 6356034.447, 1.000035, 53.5, -8, 200000, 250000, (506, -122, 611))


def grid_position(ref):
    """The position of a national grid reference, "TQ 332 697" (Great Britain) or "J 286 750", "IJ286750" (Ireland)."""
    m = re.fullmatch(r"([A-Z]{1,2})(\d+)", re.sub(r"[^A-Z0-9]", "", str(ref).upper()))
    if not m or len(m.group(2)) % 2 or len(m.group(2)) > 10:
        return None
    letters, digits = m.groups()
    half = len(digits) // 2
    e, n = (int(d) * 10 ** (5 - half) for d in (digits[:half], digits[half:]))
    at = [ord(x) - ord("A") - (x > "I") for x in letters]     # in squares of 5 x 5 letters, without the I
    if len(letters) == 1 or letters[0] == "I":
        return from_grid(e + at[-1] % 5 * 100000, n + (4 - at[-1] // 5) * 100000, *IRISH)
    if letters[0] not in "HJNOST" or "I" in letters:
        return None         # "WV...", the Channel Islands: another grid
    return from_grid(e + ((at[0] - 2) % 5 * 5 + at[1] % 5) * 100000,
                     n + (19 - at[0] // 5 * 5 - at[1] // 5) * 100000, *BRITISH)


def uk_degrees(text):
    """"53.5", "-1.66", "53 32 04 N" or "001W40"."""
    text = str(text).upper()
    parts = [float(x) for x in re.findall(r"\d+(?:\.\d+)?", text)[:3]]
    if not parts:
        return None
    west = re.search(r"[WS]", text) or text.strip().startswith("-")
    return sum(x / 60**i for i, x in enumerate(parts)) * (-1 if west else 1)


def uk_position(get):
    lat, lon = uk_degrees(get("latitude")), uk_degrees(get("longitude"))
    if lat and lon is not None and UK_BOX[0] <= lat <= UK_BOX[1] and UK_BOX[2] <= lon <= UK_BOX[3]:
        return lat, lon
    return grid_position(get("grid ref"))


def uk_name(station, rds):
    """"BBC Radio 4 (FM)", "Hits Radio (North East)", "Greatest Hits Radio Oxfordshire" without what is behind."""
    name = plain(re.sub(r"(?<=\S)\s*\(.*", "", station))
    for network in UK_NETWORKS:
        if name.startswith(network + " "):
            name = network
    if "/" in name and rds in UK_PAIRS:
        return UK_PAIRS[rds]
    return UK_NAMES.get(name, name)


def uk_sheet(title, rows):
    """The transmitters in use of one sheet, FM or AM."""
    if re.search(r"\bdab\b", title, re.I):
        say(f"{title}: left out, DAB")
        return []
    start, at = next(((i, c) for i, c in enumerate(map(uk_columns, rows[:30])) if "station" in c and "frequency" in c),
                     (None, None))
    if at is None:
        say(f"{title}: left out, no row with a station and a frequency column in the first 30")
        return []
    names = [header(x) for x in rows[start]]
    if any(re.search(r"\b(eid|ensemble|multiplex)\b", n) for n in names):
        say(f"{title}: left out, a list of multiplexes")
        return []
    say(f"{title}: columns " + ", ".join(f'{what} = "{str(rows[start][i]).strip()}"' for what, i in at.items()))
    sets = uk_bearings(names)
    powers = 2 if "power hor." in at and "power vert." in at and "power" not in at else 1
    if len(sets) != powers:
        say(f"{title}: the aerial's loss by bearing (columns 0 to 350): {len(sets)} for {powers} powers, left out")
        sets = []
    missed = [what for what in UK_COLUMNS if what not in at and not (what.startswith("power") and
                                                                     any(x.startswith("power") for x in at))]
    if missed:
        say(f"{title}: NOT found: " + ", ".join(missed))
    if not any(x in at for x in ("power", "power hor.", "power vert.")) or \
            not ("grid ref" in at or ("latitude" in at and "longitude" in at)):
        say(f"{title}: left out, it needs a power, and a grid reference or a latitude and longitude")
        return []

    found, left = {}, collections.Counter()
    for row in rows[start + 1:]:
        def get(what):
            return str(row[at[what]]).strip() if what in at and at[what] < len(row) else ""

        def power(what):
            kw = number(get(what)) or 0
            return kw / 1000 if what in at and re.search(r"\b(w|watts?)$", names[at[what]]) else kw

        if not any(str(x).strip() for x in row):
            continue
        name, freq, place = uk_name(get("station"), get("rds name")), number(get("frequency")) or 0, uk_position(get)
        # MHz on FM, kHz on AM, or either in the other unit: the two do not meet
        khz = next((k for k in (round(freq * 1000), round(freq)) if FM[0] <= k <= FM[1]),
                   next((k for k in (round(freq), round(freq * 1000)) if AM[0] <= k <= AM[1]), 0))
        fm = khz >= FM[0]
        kw = power("power") or power("power hor.") + power("power vert.")   # what the two polarisations send together
        if get("in use").lower() in NOT_IN_USE:
            left["not in use"] += 1
        elif not khz or not name:
            left["without a station or an FM or AM frequency"] += 1
        elif kw <= 0:
            left["without a power in use"] += 1
        elif not place:
            left[f'without a place we can read, as "{get("grid ref")}" ({name})'] += 1
        else:
            mast, hill = number(get("aerial height")) or 0, number(get("site height")) or 0
            m = max(mast, mast + hill - UK_GROUND_M, 0) if fm else 0
            sent = [power("power hor."), power("power vert.")] if len(sets) == 2 else [kw]
            loss = [[number(x) or 0 for x in (row + [""] * len(names))[i:i + len(BEARINGS)]] for i in sets]
            tx = Tx(khz, *place, kw, m, name, aerial(list(zip(sent, loss))) if sets else "")
            key = name, khz, round(tx.lat, 2), round(tx.lon, 2)
            if key in found:
                left["further records of a transmitter"] += 1
            if key not in found or kw > found[key].kw:
                found[key] = tx
    say(f"{title}: {len(found)} transmitters, {sum(t.khz >= FM[0] for t in found.values())} of them on FM, "
        f"{sum(bool(t.aerial) for t in found.values())} with a directed aerial. Left out: "
        + ("; ".join(f"{n} {why}" for why, n in left.items()) or "none"))
    return list(found.values())


def xlsx_sheets(path):
    """The sheets of an .xlsx as (name, rows of texts). It is a zip of XML files."""
    main = "{http://schemas.openxmlformats.org/spreadsheetml/2006/main}"
    rel = "{http://schemas.openxmlformats.org/officeDocument/2006/relationships}id"

    def text(e):        # the runs of a text, without the readings some languages add
        return "".join(t.text or "" for r in e if r.tag in (main + "t", main + "r")
                       for t in ([r] if r.tag == main + "t" else r.iter(main + "t")))

    with zipfile.ZipFile(path) as z:
        files = z.namelist()
        shared = [text(e) for e in ET.fromstring(z.read("xl/sharedStrings.xml"))] if "xl/sharedStrings.xml" in files else []
        target = {r.get("Id"): r.get("Target") for r in ET.fromstring(z.read("xl/_rels/workbook.xml.rels"))}
        for sheet in ET.fromstring(z.read("xl/workbook.xml")).iter(main + "sheet"):
            part, rows = target[sheet.get(rel)], []
            part = part.lstrip("/") if part.startswith("/") else "xl/" + part
            for r in ET.fromstring(z.read(part)).iter(main + "row"):
                row = []
                for c in r.iter(main + "c"):
                    ref = re.match(r"[A-Z]+", c.get("r") or "")
                    col = 0
                    for letter in ref.group() if ref else "":
                        col = col * 26 + ord(letter) - ord("A") + 1
                    v, kind, inline = c.find(main + "v"), c.get("t"), c.find(main + "is")
                    value = text(inline) if inline is not None else v.text or "" if v is not None else ""
                    if kind == "s" and value:
                        value = shared[int(value)]
                    row += [""] * (col - 1 - len(row))      # a cell left empty is not in the file
                    row.append(value)
                rows.append(row)
            yield sheet.get("name"), rows


def uk_stations(paths):
    found = []
    for path in paths:
        if path.lower().endswith(".xlsx"):
            for name, rows in xlsx_sheets(path):
                found += uk_sheet(f"{os.path.basename(path)}, sheet {name}", rows)
        else:
            data = open(path, "rb").read()
            try:
                text = data.decode("utf-8-sig")
            except UnicodeDecodeError:
                text = data.decode("cp1252", "replace")
            top = text[:4000]
            sep = max(",;\t|", key=top.count)
            found += uk_sheet(os.path.basename(path), list(csv.reader(io.StringIO(text), delimiter=sep)))
    return found


# ---- The list ------------------------------------------------------------------------------------------------------

def line(tx):
    kw = f"{tx.kw:.0f}" if tx.kw >= 100 else f"{max(tx.kw, 0.001):.3g}"
    return (f"{tx.khz};{round(tx.lat, 2):g};{round(tx.lon, 2):g};{kw};{f'{tx.m:.0f}' if tx.m >= 1 else ''};{tx.name}"
            + (f";{tx.aerial}" if tx.aerial else ""))


SOURCE = {      # the comment of each part, with the date of its file
    "US": "US: the FCC's FM Query and AM Query (US public data), {}",
    "UK": "UK: Ofcom, technical parameters of broadcast radio transmitters, {}. Contains public sector information "
          "licensed under the Open Government Licence v3.0",
}


def read_list(path):
    """The lines and the dates of each country in a list made before."""
    lines, dates = {"US": [], "UK": []}, {}
    if os.path.exists(path):
        for text in open(path, encoding="ascii"):
            c, date = text.rstrip("\n").split(";"), re.match(r"# (US|UK): .*?(\d{4}-\d\d-\d\d)", text)
            if date:
                dates[date.group(1)] = date.group(2)
            elif not text.startswith("#") and len(c) in (6, 7):
                uk = UK_BOX[0] <= float(c[1]) <= UK_BOX[1] and UK_BOX[2] <= float(c[2]) <= UK_BOX[3]
                lines["UK" if uk else "US"].append(text.rstrip("\n"))
    return lines, dates


def file_date(path):
    """The day an .xlsx was made, as it says itself; for another file that of the download."""
    if path.lower().endswith(".xlsx"):
        with zipfile.ZipFile(path) as z:
            if "docProps/core.xml" in z.namelist():
                made = re.search(rb"<dcterms:created[^>]*>(\d{4}-\d\d-\d\d)", z.read("docProps/core.xml"))
                if made:
                    return made.group(1).decode()
    return str(datetime.date.fromtimestamp(os.path.getmtime(path)))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--fm", help="the FCC's FM Query, a text file")
    ap.add_argument("--am", help="the FCC's AM Query, a text file")
    ap.add_argument("--uk", nargs="+", default=[], help="Ofcom's TxParams .xlsx, or its .csv files")
    ap.add_argument("--date", help="the date of the files (YYYY-MM-DD); without it their own")
    ap.add_argument("-o", "--out", default=LIST, help="the list to make, or to bring up to date (%(default)s)")
    a = ap.parse_args()
    if bool(a.fm) != bool(a.am):
        ap.error("--fm and --am go together")
    if not a.fm and not a.uk:
        ap.error("nothing to read: --fm and --am, --uk, or all three")

    def date(paths):
        return a.date or max(file_date(p) for p in paths)

    lines, dates = read_list(a.out)
    if a.fm:
        lines["US"] = [line(t) for t in us_stations(a.fm) + us_stations(a.am)]
        dates["US"] = date([a.fm, a.am])
    if a.uk:
        lines["UK"] = [line(t) for t in uk_stations(a.uk)]
        dates["UK"] = date(a.uk)
        if not lines["UK"]:
            sys.exit("No UK transmitter found: the list is left as it was")
    rows = sorted(set(lines["US"] + lines["UK"]), key=lambda x: (int(x.split(";")[0]), x.split(";")[5], x))
    with open(a.out + ".new", "w", encoding="ascii") as f:
        f.write("# FM and AM broadcast transmitters, for the names on the frequency strip (src/local_stations.c).\n"
                "# Made by tools/local_stations/make_list.py\n")
        for part in ("US", "UK"):
            if lines[part]:
                f.write(f"# {SOURCE[part].format(dates.get(part, 'no date'))}\n")
        f.write("# kHz;latitude;longitude;kW;height in m;name;aerial: its loss from north on each 30 degrees, A 0 dB, B 2 dB ...;\n"
                "# D there: sends by day only, N: by night only\n")
        f.writelines(x + "\n" for x in rows)
    os.replace(a.out + ".new", a.out)
    say(f"{a.out}: {len(rows)} transmitters, {len(lines['US'])} US and {len(lines['UK'])} UK, {os.path.getsize(a.out)} bytes")
    if not lines["UK"]:
        say("No UK transmitters in it: give Ofcom's file with --uk")


if __name__ == "__main__":
    main()
