#!/usr/bin/env python3
"""make_list.py on made-up files: the FCC's lines as they are, Ofcom's list as .xlsx (written here, shared and inline
texts, empty cells left out) with the columns it has, the aerials' losses by bearing among them, and as .xlsx and .csv
with others; a UK part put into a US list and the other way round; the stations' names; national grid references against
positions known from elsewhere.

    python3 -I -B tools/local_stations/make_list_test.py [-v]

The UK stations here are invented: none of them goes into the shipped list.

SPDX-License-Identifier: LGPL-2.1-or-later
"""
import contextlib
import io
import os
import sys
import tempfile
import unittest
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import make_list  # noqa: E402


def fcc(call, freq, service, status="LIC", city="WESTERLY", country="US", file="BLED-20171228AAK", kw=("1.", "1."),
        m=("64.0", "64.0"), facility="84180", lat=("N", "41", "24", "18.7"), lon=("W", "71", "48", "41.8"), hours=""):
    """A line of the FCC's lists, the fields after the place left empty."""
    power = [f"{x:<6} kW " if x else "" for x in kw]
    c = [f"{call:<12}", f"{freq:<5} {'kHz' if service == 'AM' else 'MHz'} ", f"{service} ", "201 ", hours or "ND ", "", "A ", "- ",
         f"{status:<7}", f"{city:<25}", "RI ", f"{country} ", f"{file:<20}", *power, *m, facility, *lat, *lon, "LICENSEE"]
    return "|" + "|".join(c + [""] * (41 - 1 - len(c))) + "|\n"


def xlsx(path, sheets, made=None):
    """A workbook as Excel writes it: texts in the shared table, numbers as they are, no cell where nothing is."""
    texts = []

    def cell(col, row, v):
        if v == "":
            return ""
        ref = (chr(ord("A") + col // 26 - 1) if col >= 26 else "") + chr(ord("A") + col % 26) + str(row)
        if isinstance(v, (int, float)):
            return f'<c r="{ref}"><v>{v!r}</v></c>'
        v = v.replace("&", "&amp;")
        if v.startswith("="):       # one written in the cell itself, in two runs
            return f'<c r="{ref}" t="inlineStr"><is><r><t>{v[1:3]}</t></r><r><t>{v[3:]}</t></r></is></c>'
        if v not in texts:
            texts.append(v)
        return f'<c r="{ref}" t="s"><v>{texts.index(v)}</v></c>'

    ns = 'xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"'
    rel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
    with zipfile.ZipFile(path, "w") as z:
        for i, (_, rows) in enumerate(sheets, 1):
            body = "".join(f'<row r="{r}">' + "".join(cell(c, r, v) for c, v in enumerate(row)) + "</row>"
                           for r, row in enumerate(rows, 1))
            z.writestr(f"xl/worksheets/sheet{i}.xml", f"<worksheet {ns}><sheetData>{body}</sheetData></worksheet>")
        z.writestr("xl/workbook.xml", f'<workbook {ns} xmlns:r="{rel}"><sheets>' + "".join(
            f'<sheet name="{n}" sheetId="{i}" r:id="rId{i}"/>' for i, (n, _) in enumerate(sheets, 1)) + "</sheets></workbook>")
        z.writestr("xl/_rels/workbook.xml.rels",
                   '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">' + "".join(
                       f'<Relationship Id="rId{i}" Target="worksheets/sheet{i}.xml"/>' for i in range(1, len(sheets) + 1))
                   + "</Relationships>")
        z.writestr("xl/sharedStrings.xml", f"<sst {ns}>" + "".join(
            f"<si><t>{t}</t></si>" for t in texts) + "</sst>")
        if made:
            z.writestr("docProps/core.xml", '<coreProperties xmlns:dcterms="http://purl.org/dc/terms/" '
                       'xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">'
                       f'<dcterms:created xsi:type="dcterms:W3CDTF">{made}T11:11:38Z</dcterms:created></coreProperties>')


FM_LINES = [
    fcc("WKIV", "88.1", "FM"),
    fcc("WXXX-FM", "88.3", "FM", city="ST. MARY'S CITY", kw=("50.", "49."), m=("150.0", "-20.0")),
    fcc("WXXX-FM1", "88.3", "FB", city="MCALLEN, ETC.", kw=("-", "0.1"), m=("0.0", "0.0")),
    fcc("W227AB", "93.3", "FX", city="BOSTON", kw=("0.25", "0.25"), m=("0.0", "0.0"), facility="1"),
    fcc("KOUO-LP", "92.9", "FL", city="TOWN AND COUNTRY"),
    fcc("WOLD", "95.1", "FM", file="0000240055", kw=("6.", "6."), facility="7"),       # two licences, the later counts
    fcc("WOLD", "95.1", "FM", file="0000277412", kw=("14.5", "14.5"), facility="7"),
    fcc("WOLD", "95.1", "FM", file="BLED-19951207KB", kw=("3.", "3."), facility="7"),
    fcc("KGUM", "100.3", "FM", city="HAGATNA", lat=("N", "13", "29", "17."), lon=("E", "144", "49", "35.")),
    fcc("KPAG", "100.3", "FM", city="PAGO PAGO", lat=("S", "14", "16", "0."), lon=("W", "170", "41", "0.")),
    # none of these
    fcc("WAPP", "89.1", "FM", status="APP"), fcc("WCPX", "89.3", "FM", status="CP"), fcc("WSTA", "89.5", "FM", status="STA"),
    fcc("ALLOT", "89.7", "FA", status="USE"), fcc("WAUX", "89.9", "FS"), fcc("CBLA", "94.1", "FM", country="CA"),
    fcc("DWAIV", "94.1", "FM"), fcc("WNOP", "94.3", "FM", kw=("0.", "-")), "broken|line\n", "\n",
]
AM_LINES = [
    fcc("WDAY", "1030", "AM", kw=("50.0", ""), m=("", ""), hours="NIG", facility="2"),     # day before night
    fcc("WDAY", "1030", "AM", kw=("5.0", ""), m=("", ""), hours="DAY", facility="2"),
    fcc("WDAY", "1030", "AM", kw=("20.0", ""), m=("", ""), hours="CRI", facility="2"),
    fcc("WUNL", "540", "AM", kw=("0.23", ""), m=("", ""), hours="UNL", facility="3"),      # a second transmitter
    fcc("WUNL", "540", "AM", kw=("1.0", ""), m=("", ""), hours="DAY", facility="3"),
    fcc("WNIT", "680", "AM", kw=("2.5", ""), m=("", ""), hours="NIG", facility="4"),       # by night alone,
    fcc("WNIT", "690", "AM", kw=("2.5", ""), m=("", ""), hours="DAY", facility="4"),       # and by day here
    fcc("WRUF", "850", "AM", kw=("0.086", ""), m=("", ""), hours="NIG", facility="5"),     # its day record is missing
    fcc("WSUN", "770", "AM", kw=("5.0", ""), m=("", ""), hours="DAY", facility="6"),       # by day alone
    fcc("WSUN", "770", "AM", kw=("1.0", ""), m=("", ""), hours="CRI", facility="6"),
    fcc("WSUN", "770", "AM", kw=("0.", ""), m=("", ""), hours="NIG", facility="6"),
    fcc("WSUN", "770", "AM", kw=("1.0", ""), m=("", ""), hours="NIG", facility="6", status="CP"),
    fcc("XEXX", "690", "AM", kw=("50.", ""), m=("", ""), country="MX", status="CP"),
]
US = [
    "540;41.41;-71.81;1;;WUNL Westerly",
    "680;41.41;-71.81;2.5;;WNIT Westerly;N",
    "690;41.41;-71.81;2.5;;WNIT Westerly;D",
    "770;41.41;-71.81;5;;WSUN Westerly;D",
    "850;41.41;-71.81;0.086;;WRUF Westerly",
    "1030;41.41;-71.81;5;;WDAY Westerly",
    "88100;41.41;-71.81;1;64;WKIV Westerly",
    "88300;41.41;-71.81;0.1;;WXXX McAllen",
    "88300;41.41;-71.81;50;150;WXXX St. Mary's City",
    "92900;41.41;-71.81;1;64;KOUO-LP Town and Country",
    "93300;41.41;-71.81;0.25;;W227AB Boston",
    "95100;41.41;-71.81;14.5;64;WOLD Westerly",
    "100300;13.49;144.83;1;64;KGUM Hagatna",
    "100300;-14.27;-170.68;1;64;KPAG Pago Pago",
]
# "in use" stands beside the highest the licence allows; one row by grid reference alone, one in Northern Ireland
VHF = [["Example radio transmitters, made up"], [],
       ["Date", "Station Name", "Area", "Site", "Max ERP Total (kW)", "Frequency (MHz)", "In Use", "NGR", "Lat", "Long",
        "In-Use ERP H (kW)", "In-Use ERP V (kW)", "In-Use ERP Total (kW)", "Site Height (m)", "In-Use Aerial Ht (m)"],
       [44000, "Alpha FM", "North", "High Moss", 300, 101.09999999999999, "Y", "SE 095 040", "", "", 125, 125, 250, 524, 230],
       [44000, "=Beta & Son \u2013 Cymru", "", "Low Mast", 1, 96.4, "y", "", 53.4, -1.5, 0.5, "", "", 20, 30],
       [44000, "Gamma; Radio", "", "Divis Hill", 9, "97.4 MHz", "", "J 286 750", "", "", "", 2, 2, "", ""],
       [44000, "Not On Air", "", "High Moss", 1, 99.9, "N", "SE 095 040", "", "", 1, "", 1, "", ""],
       [44000, "No Place", "", "Nowhere", 1, 99.9, "Y", "?", "", "", 1, "", 1, "", ""],
       [44000, "Alpha FM", "", "High Moss", 1, 101.1, "Y", "SE 095 040", "", "", 1, "", 1, 524, 230]]
MF = [["Station", "Freq kHz", "National Grid Ref", "EMRP (W)"], ["Medium One", 909, "TQ332697", 150000],
      ["Medium Two", 1215, "SO 929 657", "500,000"], ["Too Low", 198, "SO 929 657", "500,000"], []]
DAB = [["Ensemble", "EID", "Station", "Freq", "NGR", "In-Use ERP Total"], ["Example 1", "CE15", "X", 225.648, "SE095040", 10]]
UK = [
    "909;51.41;-0.09;150;;Medium One",
    "1215;52.29;-2.11;500;;Medium Two",
    "96400;53.4;-1.5;0.5;30;Beta & Son - Cymru",
    "97400;54.61;-6.01;2;;Gamma Radio",
    "101100;53.53;-1.86;250;654;Alpha FM",
]

# The sheets as Ofcom's file of November 2026 has them: "In-UseERP/HP" in one word, what the aerial takes off in dB on 36
# bearings for each polarisation in use, then the most the licence allows with its own 36, the place at the end
DEG = [str(x) for x in range(0, 360, 10)]
OFCOM_VHF = ["Date", "Station", "Area", "Site", "Licence ", "Frequency", "NGR", "RDS PS", "RDS PI", "Switched PI", "TP/TA",
             "TMC", "Site Ht", "In-Use Aerial Ht", "In-UseERP/HP", "In-Use ERP/VP", "Max Dir", *DEG, *DEG,
             "Licensed ERP/HP ", "Licensed ERP/VP", *DEG, *DEG, "Lat", "Long"]
OFCOM_MF = ["Date", "Station", "Area", "Site", "Licence", "Frequency", "NGR", "Site Ht", "In-Use Aerial Ht",
            "In-Use EMRP (kW)", "Max Dir", *DEG, "Licensed Aerial Ht", "Licensed EMRP", *DEG, "Lat", "Long"]
NONE = [""] * 36
EAST = ["20"] * 4 + ["0"] * 11 + ["20"] * 21        # full power from 40 to 140 degrees


def vhf(station, mhz, h, v, loss_h=NONE, loss_v=NONE, rds="", hill="250", mast="50", lat="53.504", lon="-1.496"):
    return ["01/01/1900", station, "", "", "AN1", mhz, "", rds, "", "", "", "", hill, mast, h, v, "", *loss_h, *loss_v,
            "99.000", "99.000", *EAST, *EAST, lat, lon]


class MakeList(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        for name, lines in (("fm.txt", FM_LINES), ("am.txt", AM_LINES)):
            with open(self.path(name), "w") as f:
                f.writelines(lines)
        self.out = self.path("list.csv")

    def path(self, name):
        return os.path.join(self.dir, name)

    def make(self, *args):
        """Runs it; the list's lines without the comments, the comments, and what it said."""
        said, argv = io.StringIO(), sys.argv
        sys.argv = ["make_list.py", "-o", self.out, *args]
        try:
            with contextlib.redirect_stderr(said):
                make_list.main()
        finally:
            sys.argv = argv
        with open(self.out, encoding="ascii") as f:
            lines = f.read().splitlines()
        return [x for x in lines if x[0] != "#"], "\n".join(x for x in lines if x[0] == "#"), said.getvalue()

    def us(self):
        return "--fm", self.path("fm.txt"), "--am", self.path("am.txt")

    def test_us(self):
        rows, comments, said = self.make(*self.us(), "--date", "2026-12-30")
        self.assertEqual(rows, US)
        self.assertIn("US public data), 2026-12-30", comments)
        self.assertNotIn("Ofcom", comments)
        self.assertIn("1 licence deleted", said)
        self.assertIn("2 broken lines", said)
        self.assertIn("No UK transmitters", said)
        self.assertIn("2 of them by day only", said)

    def test_uk_excel(self):
        xlsx(self.path("Tx.xlsx"), [("VHF", VHF), ("MF", MF), ("DAB", DAB), ("Notes", [["Read me"]])])
        rows, comments, said = self.make("--uk", self.path("Tx.xlsx"), "--date", "2026-12-31")
        self.assertEqual(rows, UK)
        self.assertIn("Contains public sector information licensed under the Open Government Licence v3.0", comments)
        for text in ('frequency = "Frequency (MHz)"', 'power = "In-Use ERP Total (kW)"', 'power = "EMRP (W)"',
                     "sheet MF: NOT found: site, latitude, longitude", "sheet DAB: left out, DAB", "1 not in use",
                     "1 without a station or an FM or AM frequency",
                     'as "?" (No Place)', "1 further records", "sheet Notes: left out"):
            self.assertIn(text, said)

    def test_uk_as_ofcom_has_it(self):
        rows = [OFCOM_VHF,
                vhf("Alpha FM", "101.1", "125.000", "125.000"),
                vhf("Beta FM", "102", "0.000", "2.000", loss_v=EAST),               # one polarisation
                vhf("Gamma FM", "103.5", "1.000", "1.000", loss_h=EAST),            # the other sends all round: 3 dB at most
                vhf("Delta FM", "104.1", "0.500", "", hill="20", mast=""),          # no height
                vhf("Little Loss", "104.2", "1.000", "", loss_h=["0.4"] * 36),
                vhf("Switched Off", "104.3", "0.000", "0.000"), vhf("Not Built", "104.4", "", ""),
                vhf("Rock Radio", "91.3", "0", "0.200", lat="36.148333", lon="-5.365833")]
        mf = [OFCOM_MF, ["", "Medium One", "", "", "", "1089", "", "20", "76", "400.000,008", "270", *EAST, "76",
                         "500.000,000", *NONE, "51.727848", "-0.176463"],
              ["", "Ward Radio", "", "", "", "1287", "", "100", "10", "0.001,000", "", *NONE, "10", "0.001,000", *NONE,
               "53.079062", "-1.250137"]]
        xlsx(self.path("Tx.xlsx"), [("MF", mf), ("VHF", rows)], made="2026-11-11")
        got, comments, said = self.make("--uk", self.path("Tx.xlsx"))
        # The mean of three bearings by 2 dB: at 30 degrees of 20, 20 and 0 dB is H, 14 dB (13.3)
        self.assertEqual(got, [
            "1089;51.73;-0.18;400;;Medium One;KHAAAHKKKKKK",
            "1287;53.08;-1.25;0.001;;Ward Radio",
            "91300;36.15;-5.37;0.2;200;Rock Radio",
            "101100;53.5;-1.5;250;200;Alpha FM",
            "102000;53.5;-1.5;2;200;Beta FM;KHAAAHKKKKKK",
            "103500;53.5;-1.5;2;200;Gamma FM;BBAAABBBBBBB",
            "104100;53.5;-1.5;0.5;;Delta FM",
            "104200;53.5;-1.5;1;200;Little Loss",
        ])
        self.assertIn("transmitters, 2026-11-11", comments)     # the file's own date
        self.assertNotIn("NOT found: power", said)
        for text in ('power hor. = "In-UseERP/HP"', 'power vert. = "In-Use ERP/VP"', "6 transmitters, 6 of them on FM, "
                     "2 with a directed aerial. Left out: 2 without a power in use", "2 transmitters, 0 of them on FM, 1 with"):
            self.assertIn(text, said)

        # A column gone: it says so, and takes the power as it is
        rows = [r[:20] + r[21:] for r in rows]
        xlsx(self.path("Tx.xlsx"), [("VHF", rows)])
        got, _, said = self.make("--uk", self.path("Tx.xlsx"))
        self.assertIn("102000;53.5;-1.5;2;200;Beta FM", got)
        self.assertIn("the aerial's loss by bearing (columns 0 to 350): 1 for 2 powers, left out", said)

    def test_uk_names(self):
        for station, rds, want in (
                ("Classic FM", "Classic_", "Classic FM"), ("BBC Radio 4 (FM)", "_BBC_R4_", "BBC Radio 4"),
                ("BBC Radio 5 live", "", "BBC Radio 5 live"), ("BBC London 94.9", "BBCLondn", "BBC Radio London"),
                ("BBC Newcastle (FM)", "", "BBC Radio Newcastle"), ("Talk Sport", "", "talkSPORT"),
                ("BBC Surrey/Sussex (FM)", "BBCSurry", "BBC Radio Surrey"),
                ("BBC Surrey/Sussex (FM)", "BBCSussx", "BBC Radio Sussex"),
                ("BBC Surrey/Sussex (FM)", "", "BBC Surrey/Sussex"), ("Capital/Heart", "Heart___", "Heart"),
                ("Heart", "Heart___", "Heart"), ("Heart Hertfordshire", "HEART_Ht", "Heart"),
                ("Hits Radio (Black Country and Shropshire)", "Hits", "Hits Radio"),
                ("Greatest Hits Radio (Scottish Borders & N Northumb", "", "Greatest Hits Radio"),      # cut in the list
                ("Greatest Hits Radio Oxfordshire", "", "Greatest Hits Radio"), ("Heartland FM", "", "Heartland FM"),
                ("BFBS Gurkha Radio(Holywood)", "Gurkha_R", "BFBS Gurkha Radio"),
                ("Raidi\u00f3 F\u00e1ilte", "R.Failte", "Raidio Failte"), ("(Test)", "", "(Test)")):
            self.assertEqual(make_list.uk_name(station, rds), want)

    def test_uk_csv(self):
        """The same as Ofcom's .csv files: a semicolon between, a DAB file known by its columns, a cp1252 dash."""
        paths = []
        for name, rows in (("a.csv", VHF), ("b.csv", MF), ("c.csv", DAB)):
            paths.append(self.path(name))
            text = "\r\n".join(";".join(f'"{x}"' if ";" in str(x) else str(x).lstrip("=") for x in row) for row in rows)
            with open(paths[-1], "wb") as f:
                f.write(text.encode("cp1252"))
        rows, _, said = self.make("--uk", *paths)
        self.assertEqual(rows, UK)
        self.assertIn("c.csv: left out, a list of multiplexes", said)

    def test_each_country_keeps_the_other(self):
        xlsx(self.path("Tx.xlsx"), [("VHF", VHF), ("MF", MF)])
        self.make(*self.us(), "--date", "2026-01-01")
        rows, comments, said = self.make("--uk", self.path("Tx.xlsx"), "--date", "2026-02-02")
        both = sorted(US + UK, key=lambda x: (int(x.split(";")[0]), x.split(";")[5], x))
        self.assertEqual(rows, both)
        self.assertIn("US public data), 2026-01-01", comments)
        self.assertIn("transmitters, 2026-02-02", comments)
        self.assertIn("14 US and 5 UK", said)
        with open(self.path("fm.txt"), "w") as f:
            f.write(FM_LINES[0])
        rows, comments, _ = self.make(*self.us(), "--date", "2026-03-03")
        self.assertEqual([x for x in rows if x in UK], UK)
        self.assertEqual(len(rows), len(UK) + 7)
        self.assertIn("transmitters, 2026-02-02", comments)

    def test_no_uk_station_found(self):
        """A file whose columns are all others: the list stays, and it says why."""
        self.make(*self.us())
        with open(self.path("x.csv"), "w") as f:
            f.write("Name,Where\nAlpha,Here\n")
        with self.assertRaises(SystemExit) as e:
            self.make("--uk", self.path("x.csv"))
        self.assertIn("left as it was", str(e.exception))
        with open(self.out) as f:
            self.assertIn(US[0], f.read())

    def test_grid(self):
        # The Ordnance Survey's worked example (Caister water tower) and Dublin's Spire, their WGS84 positions
        for ref, lat, lon in (("TG 51409 13177", 52.65798, 1.71605), ("O 1590 3467", 53.3498, -6.2603),
                              ("IO15903467", 53.3498, -6.2603), ("HU 396 753", 60.460, -1.281)):
            at = make_list.grid_position(ref)
            self.assertAlmostEqual(at[0], lat, delta=0.001, msg=ref)
            self.assertAlmostEqual(at[1], lon, delta=0.002, msg=ref)
        for ref in ("", "TQ 33 697", "WV 600 500", "TQ", "332697", "TI 100 100"):
            self.assertIsNone(make_list.grid_position(ref), ref)

    def test_degrees(self):
        for text, want in (("53.5", 53.5), ("-1.66", -1.66), ("53 32 06 N", 53.535), ("001W30", -1.5), ("", None)):
            got = make_list.uk_degrees(text)
            self.assertEqual(got if want is None else round(got, 6), want)


if __name__ == "__main__":
    unittest.main()
