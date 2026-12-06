"""What the integration asks ps5-ha for, each on its own schedule.

- Ps5Coordinator: /api/state every 10 s, for the direct way's live values.
- ExtrasCoordinator: /api/ha/extras every 30 s (newest trophy, the running game's trophies, trophy history, the
  chosen game) and /api/games (the games to choose from), for the direct way.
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
from .const import DOMAIN, PREFIX, WEB_PORT

_LOGGER = logging.getLogger(__name__)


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
        async with session.get(f"http://{host}:{WEB_PORT}{path}", timeout=aiohttp.ClientTimeout(total=timeout)) as answer:
            if answer.status != 200:
                raise UpdateFailed(f"{path}: the console answered {answer.status}")
            return await answer.json(content_type=None)
    except (aiohttp.ClientError, TimeoutError, ValueError) as err:
        # The console is off or asleep: the entities go unavailable, as over MQTT.
        raise UpdateFailed(f"{path}: the console does not answer: {err}") from err


async def post(hass: HomeAssistant, host: str, path: str, body: str) -> None:
    """A command to ps5-ha (/api/command/<action>), as MQTT would carry it."""
    session = async_get_clientsession(hass)
    async with session.post(f"http://{host}:{WEB_PORT}{path}", data=body.encode(), headers={"X-PS5-HA": "1"},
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
    """{"last_trophy", "game_trophies", "history": [10], "selected", "games": [{"id", "name"}]}."""

    def __init__(self, hass: HomeAssistant, host: str) -> None:
        super().__init__(hass, _LOGGER, name=f"{DOMAIN} extras {host}", update_interval=timedelta(seconds=30))
        self.host = host

    async def _async_update_data(self) -> dict[str, Any]:
        data = own_names(await get_json(self.hass, self.host, "/api/ha/extras", 20))
        games = await get_json(self.hass, self.host, "/api/games", 20)
        data["games"] = games.get("games", [])
        return data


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
