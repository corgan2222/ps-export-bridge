"""The media server ps5-ha runs on the console: its list of captures, kept for a minute."""

from __future__ import annotations

import time
from dataclasses import dataclass, field
from typing import Any

import aiohttp

from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_get_clientsession

from .const import LIST_FRESH_S, TOKEN_HEADER, WEB_PORT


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
    _names: dict[str, tuple[str, str | None]] = field(default_factory=dict)
    _names_at: float = 0.0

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

    async def names(self) -> dict[str, tuple[str, str | None]]:
        """Every game's name and picture by its title ID, from ps5-ha's joined list of the console and the account
        (/api/psn/games); empty when ps5-ha does not use the account. Kept for ten minutes."""
        if self._names_at and time.monotonic() - self._names_at < 600:
            return self._names
        session = async_get_clientsession(self.hass)
        names: dict[str, tuple[str, str | None]] = {}
        try:
            async with session.get(f"http://{self.host}:{WEB_PORT}/api/psn/games", timeout=aiohttp.ClientTimeout(total=20)) as answer:
                data = await answer.json() if answer.status == 200 else {}
        except (aiohttp.ClientError, TimeoutError, ValueError):
            data = {}
        lists = data.get("lists") or {}
        for game in (lists.get("games") or []) + (lists.get("played_without_trophies") or []):
            if game.get("title_id") and game.get("name"):
                names.setdefault(game["title_id"], (game["name"], game.get("icon") or None))
        self._names = names
        self._names_at = time.monotonic()
        return names
