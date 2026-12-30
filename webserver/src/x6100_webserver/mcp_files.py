"""Links to the files the MCP server's tools tell of: the recordings and the pictures the radio received. A client's own
downloader and a browser have no key of the MCP server, so the link has what opens it: until when, and a signature of
that and the file's name that only this web server can make. A link opens one file, for an hour; the file stays on the
radio until the user deletes it (the Recorder app, or the web Gallery), and no tool deletes one."""

import hashlib
import hmac
import secrets
import time

import bottle

from . import apps

LINK_S = 3600
KINDS = ("rec", "sstv", "wefax")        # of the web Gallery (apps.GALLERY_DIRS)
TYPES = {".mp3": "audio/mpeg", ".wav": "audio/wav", ".csv": "text/csv", ".png": "image/png"}

secret = secrets.token_bytes(32)        # links end with the web server too


def signature(until, kind, name):
    return hmac.new(secret, f"{until}/{kind}/{name}".encode(), hashlib.sha256).hexdigest()[:40]


def base():
    """The address the client itself came by: the tunnel's name on the internet, or the radio's at home"""
    request = bottle.request
    if request.environ.get("mcp.entrance"):
        return "https://" + request.get_header("Host", "")
    return f"{request.urlparts.scheme}://{request.urlparts.netloc}"


def link(kind, name):
    until = int(time.monotonic()) + LINK_S
    return f"{base()}/mcp/file/{until}-{signature(until, kind, name)}/{kind}/{bottle.urlquote(name)}"


def send(until, sign, kind, name):
    """The file of a link, or 404 for whatever is not right with it"""
    if kind not in KINDS or not hmac.compare_digest(sign, signature(until, kind, name)) or \
            int(until) < time.monotonic():
        raise bottle.HTTPError(404, "This link is over, or was never one: ask for a new one")
    root, path = apps.gallery_path(kind, name)
    r = bottle.static_file(path[len(root) + 1:], root, mimetype=TYPES.get(name[name.rfind("."):].lower(), "auto"))
    r.set_header("Cache-Control", "private, no-store")      # here: the bottle of older card images takes no headers
    r.set_header("X-Content-Type-Options", "nosniff")
    return r
