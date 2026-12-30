"""What the tools of the MCP server share (mcp_server.py and mcp_info.py): the question to the radio's screen program,
a refusal, and the words their arguments are described in."""

from . import apps


class Refused(Exception):
    """Why a tool did not do it, for the model to read"""


def ask(cmd, **fields):
    reply = apps.display_call(dict(fields, cmd=cmd))
    if not isinstance(reply, dict):
        raise Refused("The radio's screen program doesn't answer")
    if reply.get("t") == "err":
        raise Refused(str(reply.get("err", "Refused")))
    return reply


def khz(hz):
    return round(hz / 1000, 3)


def number(text, low, high, whole=False):
    return {"type": "integer" if whole else "number", "minimum": low, "maximum": high, "description": text}


def choice(text, *names):
    return {"type": "string", "enum": list(names), "description": text}


def switch(text):
    return {"type": "boolean", "description": text}


def words(text, most=60):
    return {"type": "string", "maxLength": most, "description": text}
