"""PS5 (ps5-ha): the console's screenshots and videos in Home Assistant's media browser.

The console's live values, games and trophies come over MQTT and need nothing here. This integration adds what
MQTT cannot carry: the captures, passed through from the console while they are looked at, never copied.
"""

from __future__ import annotations

from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_HOST, CONF_PORT
from homeassistant.core import HomeAssistant

from .console import Console
from .const import CONF_TOKEN, DOMAIN
from .views import MediaProxyView

type Ps5ConfigEntry = ConfigEntry[Console]


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry) -> bool:
    """Set up one console."""
    entry.runtime_data = Console(hass, entry.data[CONF_HOST], entry.data[CONF_PORT], entry.data[CONF_TOKEN])
    # One view serves every console; it finds the console by the config entry in its path.
    if not hass.data.get(f"{DOMAIN}_view"):
        hass.http.register_view(MediaProxyView(hass))
        hass.data[f"{DOMAIN}_view"] = True
    return True


async def async_unload_entry(hass: HomeAssistant, entry: Ps5ConfigEntry) -> bool:
    """Unload one console."""
    return True
