"""What the integration asks ps5-ha for, each on its own schedule.

- Ps5Coordinator: /api/state every 10 s, for the direct way's live values.
- ExtrasCoordinator: /api/ha/extras every 30 s (newest trophy, the running game's trophies, trophy history, the
  titles to choose from and the chosen one), for the direct way.
- EventsCoordinator: /api/ha/events every 5 s, the download and storage events ps5-ha also sends over MQTT.
- CapturesCoordinator: the media server's list every 10 minutes, for the captures sensor in both ways.
"""

from __future__ import annotations

import logging
from datetime import timedelta
from typing import Any

import aiohttp

from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.update_coordinator import DataUpdateCoordinator, UpdateFailed

from .console import Console, ConsoleError
from .const import DOMAIN, PREFIX, TOKEN_HEADER, WEB_PORT

_LOGGER = logging.getLogger(__name__)


# The token each console paired with, by address: ps5-ha takes it as login when its web page has a password.
TOKENS: dict[str, str] = {}


def headers(host: str) -> dict[str, str]:
    """What every request to ps5-ha's web API carries."""
    return {"X-PS5-HA": "1", TOKEN_HEADER: TOKENS.get(host, "")}


def own_names(value: Any) -> Any:
    """ps5-ha names entities in its answers as MQTT makes them (image.ps5_game_ppsa38500); the integration's carry
    its own prefix (image.ha_ps5_game_ppsa38500), so a card following such a name stays with the integration."""
    if isinstance(value, dict):
        return {k: own_names(v) for k, v in value.items()}
    if isinstance(value, list):
        return [own_names(v) for v in value]
    if isinstance(value, str) and "." in value and value.split(".", 1)[1].startswith("ps5_") and " " not in value:
        domain, rest = value.split(".", 1)
        return f"{domain}.{PREFIX}_{rest[4:]}"
    return value


async def get_json(hass: HomeAssistant, host: str, path: str, timeout: float = 10) -> Any:
    """GET one of ps5-ha's web API answers; UpdateFailed when the console does not answer."""
    session = async_get_clientsession(hass)
    try:
        async with session.get(f"http://{host}:{WEB_PORT}{path}", headers=headers(host),
                               timeout=aiohttp.ClientTimeout(total=timeout)) as answer:
            if answer.status != 200:
                raise UpdateFailed(f"{path}: the console answered {answer.status}")
            return await answer.json(content_type=None)
    except (aiohttp.ClientError, TimeoutError, ValueError) as err:
        # The console is off or asleep: the entities go unavailable, as over MQTT.
        raise UpdateFailed(f"{path}: the console does not answer: {err}") from err


async def post(hass: HomeAssistant, host: str, path: str, body: str) -> None:
    """A command to ps5-ha (/api/command/<action>), as MQTT would carry it."""
    session = async_get_clientsession(hass)
    async with session.post(f"http://{host}:{WEB_PORT}{path}", data=body.encode(), headers=headers(host),
                            timeout=aiohttp.ClientTimeout(total=15)) as answer:
        if answer.status != 200:
            raise ConsoleError(f"{path}: the console answered {answer.status}: {await answer.text()}")


class Ps5Coordinator(DataUpdateCoordinator[dict[str, Any]]):
    """/api/state of one console: {"version", "console": {...}, "readings": {...}, "trophies": {...}}."""

    def __init__(self, hass: HomeAssistant, host: str) -> None:
        super().__init__(hass, _LOGGER, name=f"{DOMAIN} {host}", update_interval=timedelta(seconds=10))
        self.host = host

    async def _async_update_data(self) -> dict[str, Any]:
        return await get_json(self.hass, self.host, "/api/state", 8)


class ExtrasCoordinator(DataUpdateCoordinator[dict[str, Any]]):
    """{"last_trophy", "game_trophies", "history": [10], "titles": [{"id", "name"}], "selected"}: the titles
    are the game select's, the same list MQTT offers."""

    def __init__(self, hass: HomeAssistant, host: str) -> None:
        super().__init__(hass, _LOGGER, name=f"{DOMAIN} extras {host}", update_interval=timedelta(seconds=30))
        self.host = host

    async def _async_update_data(self) -> dict[str, Any]:
        return own_names(await get_json(self.hass, self.host, "/api/ha/extras", 20))


class CapturesCoordinator(DataUpdateCoordinator[dict[str, Any]]):
    """How many screenshots and videos the console keeps, and the newest of each."""

    def __init__(self, hass: HomeAssistant, console: Console) -> None:
        super().__init__(hass, _LOGGER, name=f"{DOMAIN} captures {console.host}", update_interval=timedelta(minutes=10))
        self.console = console

    async def _async_update_data(self) -> dict[str, Any]:
        try:
            items = await self.console.items(fresh=True)
        except ConsoleError as err:
            raise UpdateFailed(str(err)) from err
        out: dict[str, Any] = {"screenshots": 0, "videos": 0}
        for item in items:  # newest first
            kind = "screenshot" if item.get("type") == "photo" else "video"
            out[f"{kind}s"] += 1
            out.setdefault(f"newest_{kind}", item.get("path"))
            out.setdefault(f"newest_{kind}_title_id", item.get("title_id"))
            out.setdefault(f"newest_{kind}_time", item.get("time"))
        return out


class GamesCoordinator(DataUpdateCoordinator[dict[str, dict[str, Any]]]):
    """The games by their key, every minute."""

    def __init__(self, hass: HomeAssistant, host: str) -> None:
        super().__init__(hass, _LOGGER, name=f"{DOMAIN} games {host}", update_interval=timedelta(minutes=1))
        self.host = host

    async def _async_update_data(self) -> dict[str, dict[str, Any]]:
        data = own_names(await get_json(self.hass, self.host, "/api/ha/games", 30))
        return {g["key"]: g.get("attributes") or {} for g in data.get("games", []) if g.get("key")}


class EventsCoordinator(DataUpdateCoordinator[list[dict[str, Any]]]):
    """The events ps5-ha kept since the last look (/api/ha/events/<n>): [{"seq", "object", "payload"}]. The first
    look only learns where the list stands, so a restart does not fire old events again."""

    def __init__(self, hass: HomeAssistant, host: str) -> None:
        super().__init__(hass, _LOGGER, name=f"{DOMAIN} events {host}", update_interval=timedelta(seconds=5))
        self.host = host
        self._seq: int | None = None

    async def _async_update_data(self) -> list[dict[str, Any]]:
        data = await get_json(self.hass, self.host, f"/api/ha/events/{self._seq or 0}", 8)
        newest = int(data.get("seq") or 0)
        if self._seq is not None and newest < self._seq:
            # ps5-ha started again and counts from 1: everything it kept since then is new.
            data = await get_json(self.hass, self.host, "/api/ha/events/0", 8)
            newest = int(data.get("seq") or 0)
        first, self._seq = self._seq is None, newest
        return [] if first else own_names(data.get("events") or [])
