"""ha_ps5: the console's screenshots and videos in Home Assistant's media browser, and optionally all its
values straight from ps5-ha instead of MQTT.

It also relays ps5-ha's requests to Sony when the console cannot reach the PlayStation Network itself
(views.RelayView), and brings ps5-ha's dashboard cards along (frontend/ps5-cards.js).

Over MQTT the console's live values, games and trophies come from ps5-ha's MQTT discovery; this integration joins
that device and adds the captures. With "direct" on, it asks ps5-ha's web API itself and makes the same entities
MQTT would. The captures are passed through from the console while they are looked at, never copied.
"""

from __future__ import annotations

import logging
from dataclasses import dataclass
from datetime import timedelta
from pathlib import Path

import aiohttp
import voluptuous as vol

from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_HOST, CONF_PORT, Platform
from homeassistant.components.frontend import add_extra_js_url
from homeassistant.components.http import StaticPathConfig
from homeassistant.core import HomeAssistant, ServiceCall, ServiceResponse, SupportsResponse
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import config_validation as cv
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.event import async_track_time_interval
from homeassistant.helpers.network import NoURLAvailableError, get_url
from homeassistant.helpers.update_coordinator import UpdateFailed

from .account import AccountCoordinator, borrowed_npsso, hand_to_console
from .console import Console
from .const import CONF_CONSOLE_ID, CONF_DIRECT, CONF_NPSSO, CONF_TOKEN, DOMAIN, WEB_PORT
from .coordinator import (TOKENS, CapturesCoordinator, EventsCoordinator, ExtrasCoordinator, GamesCoordinator,
                          Ps5Coordinator, get_json, headers)
from .cloud import Cloud, start_title
from .views import MediaProxyView, RelayView

_LOGGER = logging.getLogger(__name__)
CARDS = Path(__file__).parent / "frontend" / "ps5-cards.js"
CARDS_URL = "/ha_ps5/ps5-cards.js"

PLATFORMS = [Platform.SENSOR, Platform.BINARY_SENSOR, Platform.IMAGE, Platform.BUTTON, Platform.NOTIFY,
             Platform.SELECT, Platform.EVENT, Platform.MEDIA_PLAYER]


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
    events: EventsCoordinator | None  # the direct way's download and storage events
    cloud: Cloud  # waking and starting through Sony's cloud


type Ps5ConfigEntry = ConfigEntry[Ps5Data]


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry) -> bool:
    """Set up one console."""
    host = entry.data[CONF_HOST]
    console = Console(hass, host, entry.data[CONF_PORT], entry.data[CONF_TOKEN])
    TOKENS[host] = entry.data[CONF_TOKEN]
    direct = bool(entry.options.get(CONF_DIRECT, entry.data.get(CONF_DIRECT, False)))
    # The console's ID names its MQTT device (identifier ps5_<id>); learned once, while the console answers.
    if not entry.data.get(CONF_CONSOLE_ID):
        try:
            state = await get_json(hass, host, "/api/state", 8)
            if console_id := (state.get("console") or {}).get("id"):
                hass.config_entries.async_update_entry(entry, data={**entry.data, CONF_CONSOLE_ID: console_id})
        except UpdateFailed:
            pass
    coordinator = extras = games = events = None
    if direct:
        coordinator = Ps5Coordinator(hass, host)
        extras = ExtrasCoordinator(hass, host)
        games = GamesCoordinator(hass, host)
        events = EventsCoordinator(hass, host)
        # A console that is off still sets up: its entities start unavailable.
        for c in (coordinator, extras, games, events):
            await c.async_refresh()
    # The account: over MQTT ps5-ha sends it itself; this integration makes it with the direct way, or when it has
    # an NPSSO of its own because neither ps5-ha nor the PlayStation Network integration has the account.
    npsso = entry.options.get(CONF_NPSSO) or None
    account = None
    if direct or npsso:
        account = AccountCoordinator(hass, host, npsso)
        await account.async_refresh()
    elif borrowed := borrowed_npsso(hass) or npsso:
        # Over MQTT ps5-ha sends the account itself, once it has one: hand it the PlayStation Network integration's.
        # ponytail: looked at once at setup; a PSN integration that loads later is picked up at the next reload.
        entry.async_create_background_task(hass, hand_to_console(hass, host, borrowed), f"{DOMAIN} hand over the account")
    captures = CapturesCoordinator(hass, console)
    await captures.async_refresh()
    entry.runtime_data = Ps5Data(console, direct, coordinator, extras, games, account, captures, events, Cloud(hass, entry))
    # One view of each serves every console; it finds the console by the config entry in its path.
    if not hass.data.get(f"{DOMAIN}_view"):
        hass.http.register_view(MediaProxyView(hass))
        hass.http.register_view(RelayView(hass))
        await _serve_cards(hass)
        _register_actions(hass)
        hass.data[f"{DOMAIN}_view"] = True
    # Tell ps5-ha where the relay is, now and every two minutes: ps5-ha forgets it when it starts again, and its web
    # page shows Home Assistant as connected while it knows the relay.
    await _offer_relay(hass, entry)
    async def offer_again(_now) -> None:
        # A coroutine function: Home Assistant runs it in its loop. A plain lambda would run in a worker thread,
        # where creating the task fails without a word.
        await _offer_relay(hass, entry)

    entry.async_on_unload(async_track_time_interval(hass, offer_again, timedelta(minutes=2)))
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    entry.async_on_unload(entry.add_update_listener(_reload))
    return True


async def _reload(hass: HomeAssistant, entry: Ps5ConfigEntry) -> None:
    await hass.config_entries.async_reload(entry.entry_id)


async def async_unload_entry(hass: HomeAssistant, entry: Ps5ConfigEntry) -> bool:
    """Unload one console."""
    return await hass.config_entries.async_unload_platforms(entry, PLATFORMS)


async def _offer_relay(hass: HomeAssistant, entry: Ps5ConfigEntry) -> None:
    """PUT /api/psn/relay on ps5-ha with this Home Assistant's own address; ps5-ha uses it only when it cannot
    reach Sony itself."""
    try:
        base = get_url(hass, allow_external=False, allow_cloud=False, prefer_external=False)
    except NoURLAvailableError:
        return
    host = entry.data[CONF_HOST]
    try:
        async with async_get_clientsession(hass).put(
            f"http://{host}:{WEB_PORT}/api/psn/relay", json={"url": f"{base}/api/ha_ps5/relay/{entry.entry_id}"},
            headers=headers(host), timeout=aiohttp.ClientTimeout(total=8),
        ) as answer:
            if answer.status != 200:
                _LOGGER.debug("ps5-ha at %s did not take the relay: %s", host, answer.status)
    except (aiohttp.ClientError, TimeoutError):
        pass  # the console is off; the next try comes in two minutes


async def _serve_cards(hass: HomeAssistant) -> None:
    """ps5-ha's dashboard cards, loaded on every page: no resource to add by hand. A copy added by hand as well does
    no harm, the cards define their elements only once."""
    if not CARDS.is_file():
        return
    await hass.http.async_register_static_paths([StaticPathConfig(CARDS_URL, str(CARDS), True)])
    version = (await hass.async_add_executor_job(CARDS.stat)).st_mtime_ns
    add_extra_js_url(hass, f"{CARDS_URL}?v={version}")


def _register_actions(hass: HomeAssistant) -> None:
    """ha_ps5.start_game: a game or app by name or title ID, on one console or the only one."""

    async def start_game(call: ServiceCall) -> ServiceResponse:
        entries = [e for e in hass.config_entries.async_loaded_entries(DOMAIN)]
        wanted = call.data.get("console")
        if wanted:
            entries = [e for e in entries if wanted in (e.entry_id, e.data.get(CONF_HOST), e.title)]
        if len(entries) != 1:
            raise HomeAssistantError("Name the console (its address) when ha_ps5 has none or several.")
        title_id = await start_title(hass, entries[0], call.data["title"])
        return {"title_id": title_id}

    hass.services.async_register(
        DOMAIN, "start_game", start_game,
        schema=vol.Schema({vol.Required("title"): cv.string, vol.Optional("console"): cv.string}),
        supports_response=SupportsResponse.OPTIONAL,
    )
