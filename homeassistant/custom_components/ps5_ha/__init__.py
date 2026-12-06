"""PS5 (ps5-ha): the console's screenshots and videos in Home Assistant's media browser, and optionally all its
values straight from ps5-ha instead of MQTT.

Over MQTT the console's live values, games and trophies come from ps5-ha's MQTT discovery; this integration joins
that device and adds the captures. With "direct" on, it asks ps5-ha's web API itself and makes the same entities
MQTT would. The captures are passed through from the console while they are looked at, never copied.
"""

from __future__ import annotations

from dataclasses import dataclass

from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_HOST, CONF_PORT, Platform
from homeassistant.core import HomeAssistant
from homeassistant.helpers.update_coordinator import UpdateFailed

from .account import AccountCoordinator, borrowed_npsso, hand_to_console
from .console import Console
from .const import CONF_CONSOLE_ID, CONF_DIRECT, CONF_NPSSO, CONF_TOKEN, DOMAIN
from .coordinator import CapturesCoordinator, ExtrasCoordinator, GamesCoordinator, Ps5Coordinator, get_json
from .views import MediaProxyView

PLATFORMS = [Platform.SENSOR, Platform.BINARY_SENSOR, Platform.IMAGE, Platform.BUTTON, Platform.NOTIFY,
             Platform.SELECT, Platform.EVENT]


@dataclass
class Ps5Data:
    """What one console's entry keeps."""

    console: Console
    direct: bool
    coordinator: Ps5Coordinator | None  # the direct way's live values
    extras: ExtrasCoordinator | None  # the direct way's trophies, history, games to choose
    games: GamesCoordinator | None  # the direct way's games with their attributes
    account: AccountCoordinator | None  # with the direct way or an NPSSO of its own
    captures: CapturesCoordinator


type Ps5ConfigEntry = ConfigEntry[Ps5Data]


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry) -> bool:
    """Set up one console."""
    host = entry.data[CONF_HOST]
    console = Console(hass, host, entry.data[CONF_PORT], entry.data[CONF_TOKEN])
    direct = bool(entry.options.get(CONF_DIRECT, entry.data.get(CONF_DIRECT, False)))
    # The console's ID names its MQTT device (identifier ps5_<id>); learned once, while the console answers.
    if not entry.data.get(CONF_CONSOLE_ID):
        try:
            state = await get_json(hass, host, "/api/state", 8)
            if console_id := (state.get("console") or {}).get("id"):
                hass.config_entries.async_update_entry(entry, data={**entry.data, CONF_CONSOLE_ID: console_id})
        except UpdateFailed:
            pass
    coordinator = extras = games = None
    if direct:
        coordinator = Ps5Coordinator(hass, host)
        extras = ExtrasCoordinator(hass, host)
        games = GamesCoordinator(hass, host)
        # A console that is off still sets up: its entities start unavailable.
        for c in (coordinator, extras, games):
            await c.async_refresh()
    # The account: over MQTT ps5-ha sends it itself; this integration makes it with the direct way, or when it has
    # an NPSSO of its own because neither ps5-ha nor the PlayStation Network integration has the account.
    npsso = entry.options.get(CONF_NPSSO) or None
    account = None
    if direct or npsso:
        account = AccountCoordinator(hass, host, npsso)
        await account.async_refresh()
    elif borrowed := borrowed_npsso(hass):
        # Over MQTT ps5-ha sends the account itself, once it has one: hand it the PlayStation Network integration's.
        # ponytail: looked at once at setup; a PSN integration that loads later is picked up at the next reload.
        entry.async_create_background_task(hass, hand_to_console(hass, host, borrowed), f"{DOMAIN} hand over the account")
    captures = CapturesCoordinator(hass, console)
    await captures.async_refresh()
    entry.runtime_data = Ps5Data(console, direct, coordinator, extras, games, account, captures)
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
