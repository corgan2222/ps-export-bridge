"""Whether a game runs, for the direct way (binary_sensor.ha_ps5_game_running, like binary_sensor.ps5_game_running over MQTT)."""

from __future__ import annotations

from homeassistant.components.binary_sensor import BinarySensorEntity
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import Ps5ConfigEntry
from .entity import Ps5Entity


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry, add: AddEntitiesCallback) -> None:
    """Only for the direct way."""
    coordinator = entry.runtime_data.coordinator
    if coordinator is not None:
        add([GameRunning(coordinator, entry)])


class GameRunning(Ps5Entity, BinarySensorEntity):
    """On while a game runs."""

    _attr_icon = "mdi:gamepad-variant"

    def __init__(self, coordinator, entry) -> None:
        super().__init__(coordinator, entry, "game_running", "Game running", "binary_sensor")

    @property
    def is_on(self) -> bool | None:
        return self.readings.get("game_running")
