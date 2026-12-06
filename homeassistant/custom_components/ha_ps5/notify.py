"""notify.ha_ps5_notify for the direct way: a message on the console's screen, as over MQTT."""

from __future__ import annotations

import json

from homeassistant.components.notify import NotifyEntity
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import Ps5ConfigEntry
from .console import ConsoleError
from .coordinator import post
from .entity import Ps5Entity


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry, add: AddEntitiesCallback) -> None:
    """Only for the direct way."""
    coordinator = entry.runtime_data.coordinator
    if coordinator is not None:
        add([Ps5Notify(coordinator, entry)])


class Ps5Notify(Ps5Entity, NotifyEntity):
    """Sends {"title", "message"} to /api/command/notify."""

    def __init__(self, coordinator, entry) -> None:
        super().__init__(coordinator, entry, "notify", "Notification", "notify")

    async def async_send_message(self, message: str, title: str | None = None) -> None:
        body = json.dumps({"message": message, **({"title": title} if title else {})})
        try:
            await post(self.hass, self.coordinator.host, "/api/command/notify", body)
        except ConsoleError as err:
            raise HomeAssistantError(str(err)) from err
