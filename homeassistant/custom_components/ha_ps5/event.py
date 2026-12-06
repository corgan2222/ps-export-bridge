"""The direct way's events, with the event types ps5-ha uses over MQTT, found by comparing what was asked last:

- event.ha_ps5_game: "started" or "stopped" when "game running" changes;
- event.ha_ps5_trophy: the grade ("bronze" ... "platinum") when the newest trophy changes;
- event.ha_ps5_download and event.ha_ps5_storage: what ps5-ha keeps of the console's notifications and of
  ShadowMountPlus' storage jobs (/api/ha/events), with MQTT's event types and payloads;
- event.ha_ps5_psn: a friend came online, a chat has something new (ps5-ha reads the presence every 5 minutes).
"""

from __future__ import annotations

from typing import Any

from homeassistant.components.event import EventEntity
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import Ps5ConfigEntry
from .entity import Ps5Entity


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry, add: AddEntitiesCallback) -> None:
    """Only for the direct way."""
    data = entry.runtime_data
    if data.coordinator is not None:
        add([GameEvent(data.coordinator, entry), TrophyEvent(data.extras, entry)])
    if data.events is not None:
        add([KeptEvent(data.events, entry, "download", "Download", "mdi:download",
                       ["installed", "ready", "addon_ready", "update_added", "other"]),
             KeptEvent(data.events, entry, "storage", "Storage job", "mdi:harddisk", ["completed", "failed", "cancelled"]),
             KeptEvent(data.events, entry, "psn", "PlayStation Network", "mdi:account-multiple", ["friend_online", "message"])])


class GameEvent(Ps5Entity, EventEntity):
    """A game started or stopped."""

    _attr_event_types = ["started", "stopped"]
    _attr_icon = "mdi:gamepad-variant"

    def __init__(self, coordinator, entry) -> None:
        super().__init__(coordinator, entry, "game", "Game started or stopped", "event")
        self._running: bool | None = None
        self._game: dict[str, Any] = {}

    @callback
    def _handle_coordinator_update(self) -> None:
        readings = self.readings
        running = readings.get("game_running")
        if running is not None and self._running is not None and running != self._running:
            if running:
                self._game = {"game": readings.get("game"), "title_id": readings.get("game_id")}
            self._trigger_event("started" if running else "stopped", self._game)
        if running is not None:
            self._running = running
        self.async_write_ha_state()


class TrophyEvent(Ps5Entity, EventEntity):
    """A trophy was earned."""

    _attr_event_types = ["bronze", "silver", "gold", "platinum"]
    _attr_icon = "mdi:trophy"

    def __init__(self, coordinator, entry) -> None:
        super().__init__(coordinator, entry, "trophy", "Trophy", "event")
        self._seen: tuple | None = None

    @callback
    def _handle_coordinator_update(self) -> None:
        last = (self.coordinator.data or {}).get("last_trophy") or {}
        key = (last.get("trophy_set") or last.get("game"), last.get("trophy_id"), last.get("trophy"))
        if last and self._seen is not None and key != self._seen and last.get("grade") in self._attr_event_types:
            self._trigger_event(last["grade"], last)
        if last:
            self._seen = key
        self.async_write_ha_state()


class KeptEvent(Ps5Entity, EventEntity):
    """One kind of the events ps5-ha keeps: each new one of this object fires with its event_type."""

    def __init__(self, coordinator, entry, key: str, name: str, icon: str, types: list[str]) -> None:
        super().__init__(coordinator, entry, key, name, "event")
        self._key = key
        self._attr_icon = icon
        self._attr_event_types = types

    @callback
    def _handle_coordinator_update(self) -> None:
        for item in self.coordinator.data or []:
            payload = item.get("payload") or {}
            if item.get("object") == self._key and payload.get("event_type") in self._attr_event_types:
                self._trigger_event(payload["event_type"], {k: v for k, v in payload.items() if k != "event_type"})
        self.async_write_ha_state()
