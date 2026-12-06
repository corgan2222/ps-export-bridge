"""ha_ps5's Remote Play registration (custom_components/ha_ps5/remoteplay.py) against a vector made with
pyremoteplay 0.7.6 on 2026-12-06: same nonce, PIN and account, the same request byte for byte.

    python tests/test_remoteplay.py   (a Python with the cryptography package, as Home Assistant has)
"""

import hashlib
import importlib.util
from pathlib import Path

path = Path(__file__).resolve().parent.parent / "homeassistant" / "custom_components" / "ha_ps5" / "remoteplay.py"
spec = importlib.util.spec_from_file_location("remoteplay", path)
rp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rp)

nonce = bytes(range(16))
request, k0 = rp.request(1234567890123456789, 12345678, nonce)
assert len(request) == 743, len(request)
assert hashlib.sha256(request).hexdigest() == "899f422f0347847c2758eeb79072d69bba372d56f8f85a68e60c44865139e629", "request"
answer = bytes.fromhex("348c3ab58e20bd908fee01d63eb7833afc916a3ec032a07053fd17752df60987"
                       "168b19e631e7246429a583b4cfe3cc202abbc55083")
fields = rp.parse_answer(b"HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\n" + answer, k0, nonce)
assert fields == {"PS5-RegistKey": "3132333435363738", "PS5-Nickname": "test"}, fields
try:
    rp.parse_answer(b"HTTP/1.1 403 Forbidden\r\n\r\n", k0, nonce)
    raise AssertionError("a refusal must raise")
except rp.RegisterError:
    pass
print("remoteplay: ok")
