"""select.ha_ps5_game_select for the direct way: the game "Start game" starts, chosen from the installed ones."""

from __future__ import annotations

from homeassistant.components.select import SelectEntity
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import Ps5ConfigEntry
from .console import ConsoleError
from .coordinator import post
from .entity import Ps5Entity


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry, add: AddEntitiesCallback) -> None:
    """Only for the direct way."""
    extras = entry.runtime_data.extras
    if extras is not None:
        add([GameSelect(extras, entry)])


def _option(game: dict) -> str:
    # The same form ps5-ha's MQTT select uses, so ps5-ha reads the title ID back from it.
    return f"{game.get('name') or game.get('id')} ({game.get('id')})"


class GameSelect(Ps5Entity, SelectEntity):
    """The installed games; choosing one tells ps5-ha (/api/command/game_select)."""

    _attr_icon = "mdi:gamepad-variant-outline"

    def __init__(self, coordinator, entry) -> None:
        super().__init__(coordinator, entry, "game_select", "Game to start", "select")

    @property
    def options(self) -> list[str]:
        return [_option(g) for g in (self.coordinator.data or {}).get("titles", [])]

    @property
    def current_option(self) -> str | None:
        chosen = (self.coordinator.data or {}).get("selected")
        return next((o for o in self.options if o.endswith(f"({chosen})")), None) if chosen else None

    async def async_select_option(self, option: str) -> None:
        try:
            await post(self.hass, self.coordinator.host, "/api/command/game_select", option)
        except ConsoleError as err:
            raise HomeAssistantError(str(err)) from err
        await self.coordinator.async_request_refresh()
