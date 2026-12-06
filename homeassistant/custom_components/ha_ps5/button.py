"""The direct way's buttons, as over MQTT: rest mode, power off, start the chosen game (/api/command/<action>)."""

from __future__ import annotations

from homeassistant.components.button import ButtonEntity
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import Ps5ConfigEntry
from .console import ConsoleError
from .coordinator import post
from .entity import Ps5Entity

BUTTONS = (("rest", "Rest mode", "mdi:power-sleep"), ("power_off", "Power off", "mdi:power"), ("start_game", "Start game", "mdi:play"))


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry, add: AddEntitiesCallback) -> None:
    """Only for the direct way."""
    coordinator = entry.runtime_data.coordinator
    if coordinator is not None:
        add(Ps5Button(coordinator, entry, *b) for b in BUTTONS)


class Ps5Button(Ps5Entity, ButtonEntity):
    """One command."""

    def __init__(self, coordinator, entry, action: str, name: str, icon: str) -> None:
        super().__init__(coordinator, entry, action, name, "button")
        self._action = action
        self._attr_icon = icon

    @property
    def available(self) -> bool:
        return True  # a command may wake nothing, but it is sent anyway; the console answers or not

    async def async_press(self) -> None:
        try:
            # "PRESS", as Home Assistant's MQTT button sends it: ps5-ha takes nothing else as a press.
            await post(self.hass, self.coordinator.host, f"/api/command/{self._action}", "PRESS")
        except ConsoleError as err:
            raise HomeAssistantError(str(err)) from err
