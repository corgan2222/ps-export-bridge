"""media_player.ha_ps5_console: the console as a media player.

- State: playing while a game runs, on while ps5-ha answers; when it does not, the console's own DDP answer tells
  standby (rest mode) from off.
- Title and picture of the running game, the app name, and the titles to choose from as sources.
- Turning off sends the console to rest mode (through ps5-ha); turning on wakes it through Sony's cloud; choosing a
  source starts that game or app.
"""

from __future__ import annotations

from typing import Any

from homeassistant.components.media_player import (MediaPlayerEntity, MediaPlayerEntityFeature, MediaPlayerState,
                                                   MediaType)
from homeassistant.core import HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import Ps5ConfigEntry
from .cloud import ddp_state, start_title, wake
from .console import ConsoleError
from .const import PREFIX
from .coordinator import post
from .entity import Ps5Entity


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry, add: AddEntitiesCallback) -> None:
    """Only for the direct way: it lives on ps5-ha's live values."""
    if entry.runtime_data.coordinator is not None:
        add([ConsolePlayer(entry.runtime_data.coordinator, entry)])


class ConsolePlayer(Ps5Entity, MediaPlayerEntity):
    """The PS5 as a media player."""

    _attr_media_content_type = MediaType.GAME
    _attr_supported_features = (MediaPlayerEntityFeature.TURN_ON | MediaPlayerEntityFeature.TURN_OFF
                                | MediaPlayerEntityFeature.SELECT_SOURCE)

    def __init__(self, coordinator, entry) -> None:
        super().__init__(coordinator, entry, "console", "Console", "media_player")
        self._entry = entry
        self._ddp: str | None = None
        self._asking = False

    @property
    def available(self) -> bool:
        return True  # off and rest mode are states of the player, not a missing player

    @callback
    def _handle_coordinator_update(self) -> None:
        if not self.coordinator.last_update_success and not self._asking:
            self._asking = True
            self.hass.async_create_task(self._ask_console())
        self.async_write_ha_state()

    async def _ask_console(self) -> None:
        try:
            self._ddp = await ddp_state(self._entry.data["host"])
        finally:
            self._asking = False
        self.async_write_ha_state()

    @property
    def state(self) -> MediaPlayerState:
        if self.coordinator.last_update_success and self.coordinator.data:
            return MediaPlayerState.PLAYING if self.readings.get("game_running") else MediaPlayerState.ON
        return MediaPlayerState.STANDBY if self._ddp == "standby" else MediaPlayerState.OFF

    @property
    def _running(self) -> bool:
        return self.state == MediaPlayerState.PLAYING

    @property
    def media_title(self) -> str | None:
        return self.readings.get("game") if self._running else None

    @property
    def media_content_id(self) -> str | None:
        return self.readings.get("game_id") if self._running else None

    @property
    def app_name(self) -> str | None:
        return self.media_title

    @property
    def entity_picture(self) -> str | None:
        if not self._running:
            return None
        art = self.hass.states.get(f"image.{PREFIX}_game_art")
        return art.attributes.get("entity_picture") if art else None

    @property
    def _titles(self) -> list[dict[str, Any]]:
        extras = self._entry.runtime_data.extras
        return ((extras.data or {}).get("titles") if extras else None) or []

    @property
    def source_list(self) -> list[str]:
        return [t.get("name") or t.get("id") for t in self._titles]

    @property
    def source(self) -> str | None:
        return self.media_title

    async def async_select_source(self, source: str) -> None:
        await start_title(self.hass, self._entry, source)

    async def async_turn_off(self) -> None:
        try:
            await post(self.hass, self._entry.data["host"], "/api/command/rest", "PRESS")
        except ConsoleError as err:
            raise HomeAssistantError(str(err)) from err

    async def async_turn_on(self) -> None:
        await wake(self.hass, self._entry)
