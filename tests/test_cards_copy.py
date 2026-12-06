"""The integration brings the dashboard cards along (custom_components/ha_ps5/frontend/ps5-cards.js); that copy is
the same file as homeassistant/ps5-cards.js.

    python tests/test_cards_copy.py
"""

from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
card = ROOT / "homeassistant" / "ps5-cards.js"
copy = ROOT / "homeassistant" / "custom_components" / "ha_ps5" / "frontend" / "ps5-cards.js"
assert copy.read_bytes().replace(b"\r\n", b"\n") == card.read_bytes().replace(b"\r\n", b"\n"), (
    f"{copy.relative_to(ROOT)} differs from {card.relative_to(ROOT)}: copy the card over after changing it")
print("cards copy: ok")
