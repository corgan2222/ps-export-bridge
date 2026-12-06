"""PS5 (ps5-ha): the console's screenshots and videos in Home Assistant's media browser, and optionally its values
straight from ps5-ha instead of MQTT.

Over MQTT the console's live values, games and trophies need nothing here. With "direct" on, this integration asks
ps5-ha's web API itself and makes the same entities. The captures are passed through from the console while they
are looked at, never copied.
"""

from __future__ import annotations

from dataclasses import dataclass

from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_HOST, CONF_PORT, Platform
from homeassistant.core import HomeAssistant

from .console import Console
from .account import AccountCoordinator
from .const import CONF_DIRECT, CONF_NPSSO, CONF_TOKEN, DOMAIN
from .coordinator import Ps5Coordinator
from .views import MediaProxyView

PLATFORMS = [Platform.SENSOR, Platform.BINARY_SENSOR, Platform.IMAGE]


@dataclass
class Ps5Data:
    """What one console's entry keeps."""

    console: Console
    coordinator: Ps5Coordinator | None  # None over MQTT
    account: AccountCoordinator | None  # with the direct way or an NPSSO of its own


type Ps5ConfigEntry = ConfigEntry[Ps5Data]


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry) -> bool:
    """Set up one console."""
    console = Console(hass, entry.data[CONF_HOST], entry.data[CONF_PORT], entry.data[CONF_TOKEN])
    coordinator = None
    if entry.options.get(CONF_DIRECT, entry.data.get(CONF_DIRECT, False)):
        coordinator = Ps5Coordinator(hass, entry.data[CONF_HOST])
        # A console that is off still sets up: its entities start unavailable.
        await coordinator.async_refresh()
    # The account: over MQTT ps5-ha sends it itself; this integration makes it with the direct way, or when it has
    # an NPSSO of its own because neither ps5-ha nor the PlayStation Network integration has the account.
    npsso = entry.options.get(CONF_NPSSO) or None
    account = None
    if coordinator is not None or npsso:
        account = AccountCoordinator(hass, entry.data[CONF_HOST], npsso)
        await account.async_refresh()
    entry.runtime_data = Ps5Data(console, coordinator, account)
    # One view serves every console; it finds the console by the config entry in its path.
    if not hass.data.get(f"{DOMAIN}_view"):
        hass.http.register_view(MediaProxyView(hass))
        hass.data[f"{DOMAIN}_view"] = True
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    entry.async_on_unload(entry.add_update_listener(_reload))
    return True


async def _reload(hass: HomeAssistant, entry: Ps5ConfigEntry) -> None:
    await hass.config_entries.async_reload(entry.entry_id)


async def async_unload_entry(hass: HomeAssistant, entry: Ps5ConfigEntry) -> bool:
    """Unload one console."""
    return await hass.config_entries.async_unload_platforms(entry, PLATFORMS)
