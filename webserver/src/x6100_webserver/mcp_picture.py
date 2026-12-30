"""Pictures for the model to look at (mcp_server.py): a waterfall, frequency across, time down, the colour how strong; and
the letters Hell paints. PNGs with a palette, made with nothing but zlib: the radio's Python has no library for them."""

import base64
import binascii
import struct

try:
    from zlib import compress
except ImportError:             # card images built before python3-zlib was selected: the library the GUI has its PNGs by
    import ctypes

    def compress(data, level):
        z, size = ctypes.CDLL("libz.so.1"), ctypes.c_ulong(len(data) + len(data) // 1000 + 64)
        out = ctypes.create_string_buffer(size.value)
        if z.compress2(out, ctypes.byref(size), data, ctypes.c_ulong(len(data)), level):
            raise OSError("libz: compress2 failed")
        return out.raw[:size.value]

LEVELS = 57                     # of a cell, a dB each; mcp_signal.h's
NOISE = 8                       # the level of the band's own noise
INK, PAPER = 57, 58             # the palette's entries after the levels'
WIDTH, HEIGHT = 1000, 640       # of the cells, at most
LEFT, TOP = 62, 30
HELL_ROWS = 14                  # half dots of a column, the lowest first; feld_hell.h's
HELL_LINE, HELL_DOT = 320, 3    # columns in a line of the picture, and how large each half dot is

# five rows of three dots each, a digit a row
GLYPHS = {"0": "75557", "1": "26227", "2": "71747", "3": "71717", "4": "55711", "5": "74717", "6": "74757",
          "7": "71111", "8": "75757", "9": "75717", ".": "00002", "-": "00700", "k": "45655", "H": "55755",
          "z": "00727", "s": "03616", " ": "00000", ":": "02020", "M": "57755"}


def palette():
    """Dark blue noise, through green and yellow to white: lighter is always stronger"""
    stops = ((0, (4, 6, 22)), (NOISE, (16, 22, 66)), (18, (22, 92, 128)), (28, (40, 160, 96)), (38, (222, 200, 40)),
             (48, (250, 120, 40)), (LEVELS - 1, (255, 250, 240)))
    out = bytearray()
    for v in range(LEVELS):
        (a, low), (b, high) = next(p for p in zip(stops, stops[1:]) if v <= p[1][0])
        out += bytes(round(x + (y - x) * (v - a) / (b - a)) for x, y in zip(low, high))
    return bytes(out) + bytes((232, 236, 244)) + bytes((10, 12, 18))


def write(canvas, width, x, y, text, size=2):
    """text with its top left corner at x, y"""
    for c in text:
        for row, dots in enumerate(GLYPHS.get(c, GLYPHS[" "])):
            for col in range(3):
                if int(dots) >> 2 - col & 1:
                    for dy in range(size):
                        at = (y + row * size + dy) * width + x + col * size
                        if 0 <= at and at + size <= len(canvas):
                            canvas[at:at + size] = bytes((INK,)) * size
        x += 4 * size


def nice(span, most):
    """A round step that parts span into at most so many"""
    step = 1e-3
    while True:
        for k in (1, 2, 5):
            if span / (step * k) <= most:
                return step * k
        step *= 10


def png(canvas, width, height, colours=None):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", binascii.crc32(kind + data))
    rows = b"".join(b"\0" + canvas[y * width:(y + 1) * width] for y in range(height))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0)) + \
        chunk(b"PLTE", colours or palette()) + chunk(b"IDAT", compress(rows, 6)) + chunk(b"IEND", b"")


def waterfall(rows, low_khz, high_khz, seconds):
    """rows: bytes of levels (0 to LEVELS - 1), the oldest first, from low_khz to high_khz. The picture as base64, and
    what a reader has to know of it"""
    cells, across = len(rows[0]), max(1, WIDTH // len(rows[0]))
    if cells > WIDTH:               # the strongest of the bins that share a dot
        by = -(-cells // WIDTH)
        rows = [bytes(max(r[i:i + by]) for i in range(0, cells, by)) for r in rows]
        cells = len(rows[0])
    down = max(1, min(HEIGHT // len(rows), 40))
    width, height = LEFT + cells * across + 24, TOP + len(rows) * down + 8
    canvas = bytearray(bytes((PAPER,)) * (width * height))
    for i, r in enumerate(rows):
        line = bytes(v for v in r for _ in range(across)) if across > 1 else bytes(r)
        for k in range(down):
            at = (TOP + i * down + k) * width + LEFT
            canvas[at:at + len(line)] = line
    span, wide, tall = high_khz - low_khz, cells * across, len(rows) * down
    step = nice(span, wide / 110)
    digits = max(0, min(3, 3 if step < 0.01 else 2 if step < 0.1 else 1 if step < 1 else 0))
    tick = -(-low_khz // step) * step
    while tick <= high_khz + 1e-9:
        x, text = LEFT + round((tick - low_khz) / span * (wide - 1)), f"{tick:.{digits}f}"
        for y in range(TOP - 6, TOP):
            canvas[y * width + x] = INK
        write(canvas, width, min(max(0, x - 4 * len(text)), width - 8 * len(text)), 8, text)
        tick += step
    write(canvas, width, 4, 8, "kHz")
    step = nice(seconds, tall / 40)
    for i in range(int(seconds / step + 1e-6) + 1):
        y = TOP + min(tall - 1, round(i * step / seconds * tall))
        for x in range(LEFT - 6, LEFT):
            canvas[y * width + x] = INK
        text = f"{i * step:g}s"
        write(canvas, width, LEFT - 10 - 8 * len(text), max(TOP, min(y - 5, height - 10)), text)
    return base64.b64encode(png(bytes(canvas), width, height)).decode()



def hell(columns):
    """Hell's columns, HELL_ROWS characters each as mcp_signal.h's levels, as black letters in lines on white. Each line
    is there twice, one over the other: where a letter begins in the column is not known, so one of the two is whole"""
    cells = [max(0, min(LEVELS - 1, ord(c) - 35)) for c in columns]
    count = len(cells) // HELL_ROWS
    lines, tall = max(1, -(-count // HELL_LINE)), 2 * HELL_ROWS * HELL_DOT + 12
    width, height = HELL_LINE * HELL_DOT, lines * tall
    canvas = bytearray(width * height)
    for line in range(lines):
        first = line * HELL_LINE
        many = min(HELL_LINE, count - first)
        for row in range(2 * HELL_ROWS):
            at = HELL_ROWS - 1 - row % HELL_ROWS
            dots = bytes(v for i in range(first, first + many) for v in (cells[i * HELL_ROWS + at],) * HELL_DOT)
            for k in range(HELL_DOT):
                start = (line * tall + row * HELL_DOT + k) * width
                canvas[start:start + len(dots)] = dots
    greys = b"".join(bytes((255 - 255 * v // (LEVELS - 1),)) * 3 for v in range(LEVELS))
    return base64.b64encode(png(bytes(canvas), width, height, greys)).decode()


HOW_TO_READ = ("The picture is a waterfall: frequency across in kHz, time downwards in seconds from the start. Dark "
               "blue is the band's noise, then green, yellow, orange and white, about 10 dB from one to the next.")
