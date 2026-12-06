"""What the direct way's entities share: the console as their device, and the entity IDs ps5-ha uses over MQTT."""

from __future__ import annotations

from typing import Any

from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.update_coordinator import CoordinatorEntity

from .const import DOMAIN, WEB_PORT


def device_info(entry, host: str, coordinator) -> DeviceInfo:
    """The console as the device of every entity of the direct way."""
    console = ((coordinator.data if coordinator else None) or {}).get("console", {})
    return DeviceInfo(
        identifiers={(DOMAIN, entry.unique_id or entry.entry_id)},
        name="PS5",
        manufacturer="Sony Interactive Entertainment",
        model=console.get("model"),
        sw_version=console.get("firmware"),
        configuration_url=f"http://{host}:{WEB_PORT}/",
    )


class Ps5Entity(CoordinatorEntity):
    """An entity of one console."""

    _attr_has_entity_name = True

    def __init__(self, coordinator, entry, key: str, name: str, domain: str) -> None:
        super().__init__(coordinator)
        console_id = entry.unique_id or entry.entry_id
        self._attr_unique_id = f"{console_id}_{key}"
        self._attr_name = name
        # sensor.ps5_temperature and so on, as the cards expect; Home Assistant adds _2 when MQTT has it already.
        self.entity_id = f"{domain}.ps5_{key}"
        self._attr_device_info = device_info(entry, coordinator.host, coordinator)

    @property
    def readings(self) -> dict[str, Any]:
        return (self.coordinator.data or {}).get("readings", {})
