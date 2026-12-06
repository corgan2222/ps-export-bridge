"""The media server ps5-ha runs on the console: its list of captures, kept for a minute."""

from __future__ import annotations

import time
from dataclasses import dataclass, field
from typing import Any

import aiohttp

from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_get_clientsession

from .const import LIST_FRESH_S, TOKEN_HEADER


class ConsoleError(Exception):
    """The console did not answer, or refused."""


class ConsoleAuthError(ConsoleError):
    """The console refused the token."""


@dataclass
class Console:
    """One console's media server."""

    hass: HomeAssistant
    host: str
    port: int
    token: str
    _items: list[dict[str, Any]] = field(default_factory=list)
    _read_at: float = 0.0

    @property
    def base(self) -> str:
        """The server's address."""
        return f"http://{self.host}:{self.port}"

    @property
    def headers(self) -> dict[str, str]:
        """What every request carries."""
        return {TOKEN_HEADER: self.token}

    async def items(self, fresh: bool = False) -> list[dict[str, Any]]:
        """Every screenshot and video, newest first: type, title_id, path, size, time."""
        if not fresh and self._read_at and time.monotonic() - self._read_at < LIST_FRESH_S:
            return self._items
        session = async_get_clientsession(self.hass)
        try:
            async with session.get(
                f"{self.base}/media/list", headers=self.headers, timeout=aiohttp.ClientTimeout(total=20)
            ) as answer:
                if answer.status == 401:
                    raise ConsoleAuthError("the console refused the token")
                if answer.status != 200:
                    raise ConsoleError(f"the console answered {answer.status}")
                data = await answer.json()
        except (aiohttp.ClientError, TimeoutError) as err:
            raise ConsoleError(f"the console does not answer: {err}") from err
        self._items = list(data.get("items", []))
        self._read_at = time.monotonic()
        return self._items
