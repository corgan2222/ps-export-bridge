"""Finding a game or app among the console's titles; plain Python, tested without Home Assistant."""

from __future__ import annotations


def find_title(titles: list[dict], wanted: str) -> dict | None:
    """The title by its ID or its name, case and spacing ignored; a name may also be a part of the full one."""
    key = " ".join(wanted.split()).casefold()
    for match in (lambda t: (t.get("id") or "").casefold() == key,
                  lambda t: " ".join((t.get("name") or "").split()).casefold() == key,
                  lambda t: key in " ".join((t.get("name") or "").split()).casefold()):
        hits = [t for t in titles if match(t)]
        if hits:
            return hits[0]
    return None


def wake_credential(text: str) -> str | None:
    """The DDP user-credential as a decimal number, from what the user pastes: the decimal number itself, or the
    Remote Play RegistKey (hex of an ASCII hex string). None when it is neither."""
    text = text.strip()
    # A RegistKey is 16 hex characters and may be digits only; a decimal credential has at most 10 digits.
    if text.isdigit() and len(text) != 16:
        return text
    try:
        # The RegistKey's bytes spell a hex number in ASCII; that number, big-endian, is the credential.
        return str(int(bytes.fromhex(text).decode("ascii"), 16)) if len(text) >= 2 else None
    except (ValueError, UnicodeDecodeError):
        return None


def wake_packet(credential: str) -> bytes:
    """The DDP wake-up a PS5 takes on UDP 9302, lines split by LF only."""
    return ("WAKEUP * HTTP/1.1\nclient-type:vr\nauth-type:R\nmodel:w\napp-type:r\n"
            f"user-credential:{credential}\ndevice-discovery-protocol-version:00030010\n").encode()
