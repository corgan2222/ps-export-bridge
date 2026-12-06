"""The direct way's events, with the event types ps5-ha uses over MQTT, found by comparing what was asked last:

- event.ha_ps5_game: "started" or "stopped" when "game running" changes;
- event.ha_ps5_trophy: the grade ("bronze" ... "platinum") when the newest trophy changes.

ps5-ha's download and storage events come only over MQTT: they live in the console's notifications as they
happen, and asking every few seconds would miss most of them.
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
