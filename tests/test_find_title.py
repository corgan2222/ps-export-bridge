"""How ha_ps5 finds a game by name or title ID (custom_components/ha_ps5/titles.py).

    python tests/test_find_title.py
"""

import importlib.util
from pathlib import Path

path = Path(__file__).resolve().parent.parent / "homeassistant" / "custom_components" / "ha_ps5" / "titles.py"
spec = importlib.util.spec_from_file_location("titles", path)
titles = importlib.util.module_from_spec(spec)
spec.loader.exec_module(titles)

LIST = [{"id": "PPSA38500", "name": "Grand Theft Auto VI"}, {"id": "PPSA01603", "name": "Hogwarts Legacy"},
        {"id": "CUSA09216", "name": "Die Sims™ 4"}]
find = titles.find_title
assert find(LIST, "ppsa01603")["name"] == "Hogwarts Legacy", "by title ID, any case"
assert find(LIST, "grand theft  auto vi")["id"] == "PPSA38500", "by full name, case and spaces ignored"
assert find(LIST, "hogwarts")["id"] == "PPSA01603", "by a part of the name"
assert find(LIST, "Sims")["id"] == "CUSA09216", "a part with a trademark sign after it"
assert find(LIST, "Tetris") is None, "nothing found is None"
print("find_title: ok")

cred = titles.wake_credential
assert cred(" 123456789 ") == "123456789", "a decimal credential as it is"
assert cred("3132333435363738") == str(0x12345678), "a RegistKey (16 hex characters, digits only here)"
assert cred("6162636465663031") == str(0xABCDEF01), "a RegistKey with letters"
assert cred("zz") is None and cred("") is None, "anything else is no credential"
packet = titles.wake_packet("42").decode()
assert packet.startswith("WAKEUP * HTTP/1.1\n") and "user-credential:42\n" in packet and "\r" not in packet
print("wake credential: ok")
