"""The games Home Assistant gets, as image entities, for the direct way: image.ps5_game_<key> with the attributes
ps5-ha sends over MQTT (/api/ha/games), so the cards read them the same. The picture is the game's icon from Sony's
servers when ps5-ha knows it, else from the console."""

from __future__ import annotations

import logging
from datetime import timedelta
from typing import Any

import aiohttp

from homeassistant.components.image import ImageEntity
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.entity_platform import AddEntitiesCallback
from homeassistant.helpers.update_coordinator import CoordinatorEntity, DataUpdateCoordinator, UpdateFailed
from homeassistant.util import dt as dt_util

from . import Ps5ConfigEntry
from .const import WEB_PORT
from .entity import device_info

_LOGGER = logging.getLogger(__name__)


class GamesCoordinator(DataUpdateCoordinator[dict[str, dict[str, Any]]]):
    """The games by their key, every minute."""

    def __init__(self, hass: HomeAssistant, host: str) -> None:
        super().__init__(hass, _LOGGER, name=f"ps5_ha games {host}", update_interval=timedelta(minutes=1))
        self.host = host

    async def _async_update_data(self) -> dict[str, dict[str, Any]]:
        session = async_get_clientsession(self.hass)
        try:
            async with session.get(f"http://{self.host}:{WEB_PORT}/api/ha/games", timeout=aiohttp.ClientTimeout(total=30)) as answer:
                if answer.status != 200:
                    raise UpdateFailed(f"the console answered {answer.status}")
                data = await answer.json(content_type=None)
        except (aiohttp.ClientError, TimeoutError, ValueError) as err:
            raise UpdateFailed(f"the console does not answer: {err}") from err
        return {g["key"]: g.get("attributes") or {} for g in data.get("games", []) if g.get("key")}


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry, add: AddEntitiesCallback) -> None:
    """Only for the direct way; games that appear later are added then."""
    data = entry.runtime_data
    if data.coordinator is None:
        return
    games = GamesCoordinator(hass, entry.data["host"])
    await games.async_refresh()
    known: set[str] = set()

    @callback
    def _new() -> None:
        fresh = [key for key in (games.data or {}) if key not in known]
        known.update(fresh)
        if fresh:
            add(GameImage(hass, games, entry, key) for key in fresh)

    _new()
    entry.async_on_unload(games.async_add_listener(_new))


class GameImage(CoordinatorEntity[GamesCoordinator], ImageEntity):
    """One game."""

    _attr_has_entity_name = True

    def __init__(self, hass: HomeAssistant, coordinator: GamesCoordinator, entry, key: str) -> None:
        CoordinatorEntity.__init__(self, coordinator)
        ImageEntity.__init__(self, hass)
        self._key = key
        console_id = entry.unique_id or entry.entry_id
        self._attr_unique_id = f"{console_id}_game_{key}"
        self.entity_id = f"image.ps5_game_{key}"
        self._attr_device_info = device_info(entry, coordinator.host, entry.runtime_data.coordinator)
        self._url: str | None = None
        self._attr_image_last_updated = dt_util.utcnow()

    @property
    def _attrs(self) -> dict[str, Any]:
        return (self.coordinator.data or {}).get(self._key, {})

    @property
    def name(self) -> str:
        return f"Game {self._attrs.get('name') or self._key}"

    @property
    def available(self) -> bool:
        # A game stays while the console is off, as its MQTT entity does.
        return bool(self._attrs) or self._url is not None

    @property
    def extra_state_attributes(self) -> dict[str, Any]:
        return self._attrs

    @property
    def image_url(self) -> str | None:
        a = self._attrs
        console_key = (a.get("title_id") or a.get("set") or self._key).upper()
        url = a.get("icon_url") or f"http://{self.coordinator.host}:{WEB_PORT}/api/game-icon/{console_key}"
        if url != self._url:
            self._url = url
            self._attr_image_last_updated = dt_util.utcnow()
        return url
