"""Remote Play registration with a PS5: the PIN from Settings > System > Remote Play > Link Device gives the
RegistKey, from which the DDP wake-up credential is made (titles.wake_credential).

Ported from pyremoteplay's register.py and crypt.py (github.com/ktnrg45/pyremoteplay, GPL-3.0, like ps5-ha),
reduced to the PS5 and to what the registration uses: the 16 bytes each of Sony's two key tables that the key
derivation reads, the HMAC key for the IV, AES-128-CFB. Plain Python plus `cryptography`; tested without a console in
tests/test_remoteplay.py.
"""

from __future__ import annotations

import asyncio
import base64
import hashlib
import hmac
import os

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms

try:  # cryptography 47 and later keep CFB here; older ones only in modes
    from cryptography.hazmat.decrepit.ciphers.modes import CFB
except ImportError:
    from cryptography.hazmat.primitives.ciphers.modes import CFB

RP_PORT = 9295
# The bytes of Sony's registration key tables the derivation reads (REG_KEY_0_PS5[i*32+1], REG_KEY_1_PS5[i*32+8]).
KEY_0 = bytes.fromhex("d860e146bdb0bd94b460070bb14fe723")
KEY_1 = bytes.fromhex("a83761b527fc076e62433aa701958a85")
HMAC_KEY = bytes.fromhex("464687b349ca8ce859c5270f5d7a69d6")
CLIENT_TYPE = "dabfa2ec873de5839bee8d3f4c0239c4282c07c25c6077a2931afcf0adc0d34f"
FILLER = b"A" * 480


class RegisterError(Exception):
    """The console refused, or is not in the Link Device screen."""


def psn_id(account_id: int | str) -> str:
    """The account's number as Remote Play wants it: 8 bytes little-endian, base64."""
    return base64.b64encode(int(account_id).to_bytes(8, "little")).decode()


def key_0(pin: int) -> bytes:
    """The cipher key: the first table's bytes with the PIN in the last four."""
    key = bytearray(KEY_0)
    for i in range(4):
        key[12 + i] ^= (pin >> (24 - 8 * i)) & 0xFF
    return bytes(key)


def key_1(nonce: bytes) -> bytes:
    """The key hidden in the payload: the second table's bytes mixed with the nonce."""
    return bytes(((nonce[i] ^ KEY_1[i]) - 45 + i) % 256 for i in range(16))


def iv(nonce: bytes, counter: int = 0) -> bytes:
    """HMAC-SHA256 of the nonce and the big-endian counter, cut to 16 bytes."""
    return hmac.new(HMAC_KEY, nonce + counter.to_bytes(8, "big"), hashlib.sha256).digest()[:16]


def _cfb(key: bytes, nonce: bytes, data: bytes, encrypt: bool) -> bytes:
    cipher = Cipher(algorithms.AES(key), CFB(iv(nonce)))
    worker = cipher.encryptor() if encrypt else cipher.decryptor()
    return worker.update(data) + worker.finalize()


def request(account_id: int | str, pin: int, nonce: bytes) -> tuple[bytes, bytes]:
    """The registration request (headers and body) and the cipher key to read the answer with."""
    k0, k1 = key_0(pin), key_1(nonce)
    body = FILLER[0:199] + k1[8:] + FILLER[207:401] + k1[0:8] + FILLER[409:]
    secret = f"Client-Type: {CLIENT_TYPE}\r\nNp-AccountId: {psn_id(account_id)}\r\n".encode()
    body += _cfb(k0, nonce, secret, encrypt=True)
    head = ("POST /sie/ps5/rp/sess/rgst HTTP/1.1\r\n HTTP/1.1\r\nHOST: 10.0.2.15\r\n"
            "User-Agent: remoteplay Windows\r\nConnection: close\r\n"
            f"Content-Length: {len(body)}\r\nRP-Version: 1.0\r\n\r\n").encode()
    return head + body, k0


def parse_answer(answer: bytes, k0: bytes, nonce: bytes) -> dict[str, str]:
    """The console's answer: "200 OK" and, encrypted after the headers, "Name: value" lines."""
    lines = answer.split(b"\r\n")
    if not lines or b"200 OK" not in lines[0]:
        raise RegisterError(f"the console refused: {lines[0][:60].decode(errors='replace') if lines else 'no answer'}")
    text = _cfb(k0, nonce, lines[-1], encrypt=False).decode(errors="replace")
    return dict(line.split(": ", 1) for line in text.split("\r\n") if ": " in line)


async def register(host: str, account_id: int | str, pin: str, timeout: float = 5.0) -> dict[str, str]:
    """Registers with the PS5 at host; the answer's fields, among them PS5-RegistKey."""
    if not (pin.isdigit() and len(pin) == 8):
        raise RegisterError("the PIN has 8 digits")
    loop = asyncio.get_running_loop()
    started: asyncio.Future[bytes] = loop.create_future()

    class Listen(asyncio.DatagramProtocol):
        def datagram_received(self, data: bytes, addr) -> None:
            if not started.done():
                started.set_result(data)

    transport, _ = await loop.create_datagram_endpoint(Listen, local_addr=("0.0.0.0", 0))
    try:
        transport.sendto(b"SRC3", (host, RP_PORT))
        reply = await asyncio.wait_for(started, timeout)
    except (TimeoutError, OSError) as err:
        raise RegisterError("the console does not answer: is Link Device open on it, and Remote Play on?") from err
    finally:
        transport.close()
    if reply[:4] != b"RES3":
        raise RegisterError("the console is not waiting for a device to link")
    nonce = os.urandom(16)
    payload, k0 = request(account_id, int(pin), nonce)
    try:
        reader, writer = await asyncio.wait_for(asyncio.open_connection(host, RP_PORT), timeout)
        writer.write(payload)
        await writer.drain()
        answer = await asyncio.wait_for(reader.read(1024), timeout)
        writer.close()
    except (TimeoutError, OSError) as err:
        raise RegisterError(f"no answer to the registration: {err}") from err
    return parse_answer(answer, k0, nonce)
