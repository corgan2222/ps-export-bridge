"""The console's live values as sensors, for the direct way. Their entity IDs are those ps5-ha gives over MQTT, so
the cards work the same either way."""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any

from homeassistant.components.sensor import SensorDeviceClass, SensorEntity, SensorStateClass
from homeassistant.const import PERCENTAGE, UnitOfFrequency, UnitOfInformation, UnitOfPower, UnitOfTemperature, UnitOfTime
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import Ps5ConfigEntry
from .entity import Ps5Entity


@dataclass(frozen=True)
class Reading:
    key: str
    name: str
    unit: str | None = None
    device_class: SensorDeviceClass | None = None
    icon: str | None = None
    numeric: bool = True


TEMP = (UnitOfTemperature.CELSIUS, SensorDeviceClass.TEMPERATURE)
READINGS = [
    Reading("temperature", "Temperature", *TEMP),
    Reading("temp_cpu", "CPU temperature", *TEMP),
    Reading("temp_soc_max", "SoC temperature (hottest)", *TEMP),
    Reading("temp_soc_avg", "SoC temperature (average)", *TEMP),
    Reading("cpu_frequency", "CPU clock", UnitOfFrequency.MEGAHERTZ, SensorDeviceClass.FREQUENCY),
    Reading("power", "Power", UnitOfPower.WATT, SensorDeviceClass.POWER),
    Reading("gpu_power", "GPU power", UnitOfPower.WATT, SensorDeviceClass.POWER),
    Reading("fan", "Fan", PERCENTAGE, icon="mdi:fan"),
    Reading("cpu_load", "CPU load", PERCENTAGE, icon="mdi:cpu-64-bit"),
    Reading("gpu_clock", "GPU clock", UnitOfFrequency.MEGAHERTZ, SensorDeviceClass.FREQUENCY),
    Reading("fps", "Frame rate", "fps", icon="mdi:speedometer"),
    Reading("play_run", "Playing for", UnitOfTime.MINUTES, SensorDeviceClass.DURATION),
    Reading("play_today", "Played today", UnitOfTime.MINUTES, SensorDeviceClass.DURATION),
    Reading("play_total", "Played in total", UnitOfTime.HOURS, SensorDeviceClass.DURATION),
    Reading("uptime", "Uptime", UnitOfTime.SECONDS, SensorDeviceClass.DURATION),
    Reading("free_space", "Free space", UnitOfInformation.GIGABYTES, SensorDeviceClass.DATA_SIZE),
    Reading("free_ext", "Free space (extended storage)", UnitOfInformation.GIGABYTES, SensorDeviceClass.DATA_SIZE),
    Reading("free_usb", "Free space (USB)", UnitOfInformation.GIGABYTES, SensorDeviceClass.DATA_SIZE),
    Reading("game", "Game", icon="mdi:gamepad-variant", numeric=False),
    Reading("game_id", "Game title ID", icon="mdi:identifier", numeric=False),
    Reading("ip_address", "IP address", icon="mdi:ip-network", numeric=False),
]
# The drive's size goes along as the attribute "total", as over MQTT.
TOTALS = {"free_space": "size_space", "free_ext": "size_ext", "free_usb": "size_usb"}


async def async_setup_entry(hass: HomeAssistant, entry: Ps5ConfigEntry, add: AddEntitiesCallback) -> None:
    """Only for the direct way."""
    coordinator = entry.runtime_data.coordinator
    if coordinator is not None:
        add(Ps5Sensor(coordinator, entry, r) for r in READINGS)


class Ps5Sensor(Ps5Entity, SensorEntity):
    """One reading of /api/state."""

    def __init__(self, coordinator, entry, reading: Reading) -> None:
        super().__init__(coordinator, entry, reading.key, reading.name, "sensor")
        self._reading = reading
        self._attr_native_unit_of_measurement = reading.unit
        self._attr_device_class = reading.device_class
        self._attr_icon = reading.icon
        if reading.numeric:
            self._attr_state_class = SensorStateClass.MEASUREMENT

    @property
    def native_value(self) -> Any:
        return self.readings.get(self._reading.key)

    @property
    def extra_state_attributes(self) -> dict[str, Any] | None:
        total = TOTALS.get(self._reading.key)
        return {"total": self.readings.get(total)} if total and self.readings.get(total) is not None else None
