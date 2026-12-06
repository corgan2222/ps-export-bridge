"""The direct way's pictures, with the entity IDs and attributes ps5-ha sends over MQTT:

- image.ha_ps5_game_<key>: each game Home Assistant gets (/api/ha/games), its icon from Sony's servers when ps5-ha
  knows it, else from the console;
- image.ha_ps5_game_art: the running game's art;
- image.ha_ps5_trophy_icon: the newest trophy's icon;
- image.ha_ps5_trophy_history_1 to _10: the latest trophies, newest first.
"""

from __future__ import annotations

from typing import Any

from homeassistant.components.image import ImageEntity
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.entity_platform import AddEntitiesCallback
from homeassistant.helpers.update_coordinator import CoordinatorEntity
from homeassistant.util import dt as dt_util

from . import Ps5ConfigEntry
from .const import PREFIX, WEB_PORT
from .entity import device_info

HISTORY_SLOTS = 10


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry, add: AddEntitiesCallback) -> None:
    """Only for the direct way; games that appear later are added then."""
    data = entry.runtime_data
    if data.coordinator is None:
        return
    base = f"http://{entry.data['host']}:{WEB_PORT}"
    add([
        UrlImage(hass, data.coordinator, entry, "game_art", "Game art", lambda d: _art(base, d)),
        UrlImage(hass, data.extras, entry, "trophy_icon", "Last trophy icon", _last_icon(base), lambda d: d.get("last_trophy") or {}),
    ])
    add(UrlImage(hass, data.extras, entry, f"trophy_history_{slot}", f"Trophy history {slot}",
                 _history_url(base, slot), _history_item(slot)) for slot in range(1, HISTORY_SLOTS + 1))
    screenshot = ScreenshotImage(hass, data.captures, entry)
    screenshot._path = (data.captures.data or {}).get("newest_screenshot")
    add([screenshot])
    games, known = data.games, set()

    @callback
    def _new() -> None:
        fresh = [key for key in (games.data or {}) if key not in known]
        known.update(fresh)
        if fresh:
            add(GameImage(hass, games, entry, key) for key in fresh)

    _new()
    entry.async_on_unload(games.async_add_listener(_new))


def _art(base: str, state: dict[str, Any]) -> str | None:
    readings = state.get("readings") or {}
    game_id = readings.get("game_id")
    # The shrunk JPEG MQTT sends (some 20 KB), not the console's own PNG of several megabytes.
    return f"{base}/api/game-art-mqtt/{game_id}" if readings.get("game_running") and game_id else None


def _last_icon(base: str):
    def url(data: dict[str, Any]) -> str | None:
        last = data.get("last_trophy") or {}
        # The address changes with the trophy, so Home Assistant fetches the new icon.
        return f"{base}/api/last-trophy/icon?{last.get('trophy_set', '')}-{last.get('trophy_id', '')}" if last else None
    return url


def _history_item(slot: int):
    def item(data: dict[str, Any]) -> dict[str, Any]:
        history = data.get("history") or []
        return history[slot - 1] if len(history) >= slot and history[slot - 1].get("trophy") else {"trophy": None}
    return item


def _history_url(base: str, slot: int):
    def url(data: dict[str, Any]) -> str | None:
        h = _history_item(slot)(data)
        return f"{base}/api/trophy-icon/{h['trophy_set']}/{h['trophy_id']}" if h.get("trophy_set") and h.get("trophy_id") is not None else None
    return url


class UrlImage(CoordinatorEntity, ImageEntity):
    """A picture ps5-ha serves, its address from a coordinator's data; attributes from it too."""

    _attr_has_entity_name = True

    def __init__(self, hass: HomeAssistant, coordinator, entry, key: str, name: str, url, attributes=None) -> None:
        CoordinatorEntity.__init__(self, coordinator)
        ImageEntity.__init__(self, hass)
        self._url_of, self._attributes_of = url, attributes
        self._attr_name = name
        self._attr_unique_id = f"{entry.unique_id or entry.entry_id}_{PREFIX}_{key}"
        self.entity_id = f"image.{PREFIX}_{key}"
        self._attr_device_info = device_info(entry, entry.data["host"], entry.runtime_data.coordinator)
        self._url: str | None = None
        self._attr_image_last_updated = dt_util.utcnow()

    @callback
    def _handle_coordinator_update(self) -> None:
        # A new address is a new picture: the kept bytes go, and the state (the time of the last change) moves, so
        # the frontend loads it. Done here, before the state is written; image_url alone is read too late for that.
        url = self._url_of(self.coordinator.data or {})
        if url != self._url:
            self._url = url
            self._cached_image = None
            self._attr_image_last_updated = dt_util.utcnow()
        super()._handle_coordinator_update()

    @property
    def image_url(self) -> str | None:
        return self._url_of(self.coordinator.data or {})

    @property
    def extra_state_attributes(self) -> dict[str, Any] | None:
        return self._attributes_of(self.coordinator.data or {}) if self._attributes_of else None


class GameImage(CoordinatorEntity, ImageEntity):
    """One game."""

    _attr_has_entity_name = True

    def __init__(self, hass: HomeAssistant, coordinator, entry, key: str) -> None:
        CoordinatorEntity.__init__(self, coordinator)
        ImageEntity.__init__(self, hass)
        self._key = key
        self._attr_unique_id = f"{entry.unique_id or entry.entry_id}_{PREFIX}_game_{key}"
        self.entity_id = f"image.{PREFIX}_game_{key}"
        self._attr_device_info = device_info(entry, entry.data["host"], entry.runtime_data.coordinator)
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

    def _address(self) -> str:
        a = self._attrs
        console_key = (a.get("title_id") or a.get("set") or self._key).upper()
        return a.get("icon_url") or f"http://{self.coordinator.host}:{WEB_PORT}/api/game-icon/{console_key}"

    @callback
    def _handle_coordinator_update(self) -> None:
        url = self._address()
        if url != self._url:
            if self._url is not None:  # the first address is no change
                self._cached_image = None
                self._attr_image_last_updated = dt_util.utcnow()
            self._url = url
        super()._handle_coordinator_update()

    @property
    def image_url(self) -> str | None:
        if self._url is None:
            self._url = self._address()
        return self._url


class ScreenshotImage(CoordinatorEntity, ImageEntity):
    """image.ha_ps5_screenshot: the newest screenshot, fetched from the media server with the token, as MQTT's
    image.ps5_screenshot shows it."""

    _attr_has_entity_name = True
    _attr_name = "Latest screenshot"
    _attr_content_type = "image/jpeg"

    def __init__(self, hass: HomeAssistant, coordinator, entry) -> None:
        CoordinatorEntity.__init__(self, coordinator)
        ImageEntity.__init__(self, hass)
        self._console = entry.runtime_data.console
        self._attr_unique_id = f"{entry.unique_id or entry.entry_id}_{PREFIX}_screenshot"
        self.entity_id = f"image.{PREFIX}_screenshot"
        self._attr_device_info = device_info(entry, entry.data["host"], entry.runtime_data.coordinator)
        self._path: str | None = None
        self._bytes: bytes | None = None
        self._attr_image_last_updated = dt_util.utcnow()

    @property
    def available(self) -> bool:
        return self._bytes is not None or bool((self.coordinator.data or {}).get("newest_screenshot"))

    @property
    def extra_state_attributes(self) -> dict[str, Any]:
        data = self.coordinator.data or {}
        return {"file": (data.get("newest_screenshot") or "").rsplit("/", 1)[-1], "title_id": data.get("newest_screenshot_title_id"),
                "taken": dt_util.utc_from_timestamp(data["newest_screenshot_time"]).isoformat() if data.get("newest_screenshot_time") else None}

    @callback
    def _handle_coordinator_update(self) -> None:
        path = (self.coordinator.data or {}).get("newest_screenshot")
        if path and path != self._path:
            self._path, self._bytes = path, None
            self._attr_image_last_updated = dt_util.utcnow()
        super()._handle_coordinator_update()

    async def async_image(self) -> bytes | None:
        if self._bytes is None and self._path:
            from homeassistant.helpers.aiohttp_client import async_get_clientsession
            session = async_get_clientsession(self.hass)
            async with session.get(f"{self._console.base}/media/file/{self._path}", headers=self._console.headers) as answer:
                if answer.status == 200:
                    self._bytes = await answer.read()
        return self._bytes
