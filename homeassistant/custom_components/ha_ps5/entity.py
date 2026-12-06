"""What the integration's entities share: their device, and the entity IDs ps5-ha uses over MQTT.

The integration makes the console a device of its own, apart from the device MQTT discovery makes, and names its
entities with the prefix ha_ps5 where MQTT uses ps5.
"""

from __future__ import annotations

from typing import Any

from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.update_coordinator import CoordinatorEntity

from .const import CONF_CONSOLE_ID, DOMAIN, PREFIX, WEB_PORT


def device_info(entry, host: str, coordinator=None) -> DeviceInfo:
    """The console as the integration's own device, apart from MQTT's."""
    console_id = entry.data.get(CONF_CONSOLE_ID)
    console = ((coordinator.data if coordinator else None) or {}).get("console", {})
    return DeviceInfo(
        identifiers={(DOMAIN, console_id or entry.unique_id or entry.entry_id)},
        name="PS5",
        manufacturer="Sony Interactive Entertainment",
        model=console.get("model"),
        sw_version=console.get("firmware"),
        configuration_url=f"http://{host}:{WEB_PORT}/",
    )


class Ps5Entity(CoordinatorEntity):
    """An entity of one console, on one of the coordinators."""

    _attr_has_entity_name = True

    def __init__(self, coordinator, entry, key: str, name: str, domain: str) -> None:
        super().__init__(coordinator)
        self._attr_unique_id = f"{entry.unique_id or entry.entry_id}_{PREFIX}_{key}"
        self._attr_name = name
        # sensor.ha_ps5_temperature and so on: the names MQTT gives, with the integration's own prefix, so both
        # can run side by side and the cards find them through the device.
        self.entity_id = f"{domain}.{PREFIX}_{key}"
        self._attr_device_info = device_info(entry, entry.data["host"], entry.runtime_data.coordinator)

    @property
    def readings(self) -> dict[str, Any]:
        return (self.coordinator.data or {}).get("readings", {})
