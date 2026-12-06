"""The direct way: asks ps5-ha's web API on the console every few seconds, instead of MQTT."""

from __future__ import annotations

import logging
from datetime import timedelta
from typing import Any

import aiohttp

from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.update_coordinator import DataUpdateCoordinator, UpdateFailed

from .const import DOMAIN, WEB_PORT

_LOGGER = logging.getLogger(__name__)

SCAN = timedelta(seconds=10)


class Ps5Coordinator(DataUpdateCoordinator[dict[str, Any]]):
    """/api/state of one console: {"version", "console": {...}, "readings": {...}, "trophies": {...}}."""

    def __init__(self, hass: HomeAssistant, host: str) -> None:
        """Ask the console at host."""
        super().__init__(hass, _LOGGER, name=f"{DOMAIN} {host}", update_interval=SCAN)
        self.host = host

    async def _async_update_data(self) -> dict[str, Any]:
        session = async_get_clientsession(self.hass)
        try:
            async with session.get(f"http://{self.host}:{WEB_PORT}/api/state", timeout=aiohttp.ClientTimeout(total=8)) as answer:
                if answer.status != 200:
                    raise UpdateFailed(f"the console answered {answer.status}")
                return await answer.json()
        except (aiohttp.ClientError, TimeoutError) as err:
            # The console is off or asleep: the entities go unavailable, as over MQTT.
            raise UpdateFailed(f"the console does not answer: {err}") from err
