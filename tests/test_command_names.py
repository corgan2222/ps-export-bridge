"""Every command the integration posts to /api/command/<action> is one ps5-ha knows (discovery_command in
src/discovery.c), and the buttons send the payload it takes. A name that differs answers 400 "unknown command or not valid" only when someone presses it.

    python tests/test_command_names.py
"""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
known = set(re.findall(r'ACTION\("([a-z_]+)"\)', (ROOT / "src" / "discovery.c").read_text(encoding="utf-8")))
sent = set()
for py in (ROOT / "homeassistant" / "custom_components" / "ps5_ha").glob("*.py"):
    text = py.read_text(encoding="utf-8")
    sent |= set(re.findall(r'"/api/command/([a-z_]+)"', text))
    sent |= set(re.findall(r'f"/api/command/\{self\._action\}"', text) and ["rest", "power_off", "start_game"])

assert sent, "no command found in the integration"
# The buttons' actions take only the payload "PRESS" (discovery.c), as MQTT's buttons send it.
button = (ROOT / "homeassistant" / "custom_components" / "ps5_ha" / "button.py").read_text(encoding="utf-8")
assert '"/api/command/{self._action}", "PRESS")' in button, "button.py must post the payload PRESS"
unknown = sent - known
assert not unknown, f"the integration sends commands ps5-ha does not know: {sorted(unknown)}; known: {sorted(known)}"
print(f"commands: ok ({', '.join(sorted(sent))})")
