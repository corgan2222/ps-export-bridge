"""The PlayStation Network account, from the first source that has it:

1. ps5-ha on the console, when its account box is connected (/api/psn/status, /api/psn/overview),
2. Home Assistant's PlayStation Network integration, while it runs: its NPSSO is handed to ps5-ha once, so ps5-ha
   joins console and account itself; when ps5-ha cannot take it, this integration signs in with it (psn.py), and
   the integration's entities are the last resort,
3. this integration's own sign-in, when an NPSSO is entered in its options (psn.py).

Asked every 30 minutes: Sony's numbers change only with a new trophy.
"""

from __future__ import annotations

import logging
from datetime import timedelta
from typing import Any

import aiohttp

from homeassistant.config_entries import ConfigEntryState
from homeassistant.core import HomeAssistant
from homeassistant.helpers import entity_registry as er
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.update_coordinator import DataUpdateCoordinator, UpdateFailed

from .const import DOMAIN, WEB_PORT
from .coordinator import headers
from .psn import PsnClient, PsnError, npsso_valid

_LOGGER = logging.getLogger(__name__)

# The PlayStation Network integration's entities by their translation key, and the key ps5-ha uses for each.
INTEGRATION_KEYS = {
    "trophy_level": "level",
    "trophy_level_progress": "progress",
    "earned_trophies_platinum": "platinum",
    "earned_trophies_gold": "gold",
    "earned_trophies_silver": "silver",
    "earned_trophies_bronze": "bronze",
    "online_id": "online_id",
}


def borrowed_npsso(hass: HomeAssistant) -> str | None:
    """The NPSSO of Home Assistant's PlayStation Network integration, while that integration runs."""
    for entry in hass.config_entries.async_entries("playstation_network"):
        if entry.state is ConfigEntryState.LOADED and npsso_valid(npsso := entry.data.get("npsso") or ""):
            return npsso
    return None


async def hand_to_console(hass: HomeAssistant, host: str, npsso: str) -> bool:
    """Gives ps5-ha the NPSSO, signs it in and turns on "Use the account", so ps5-ha joins console and account
    trophies as its web page would, for MQTT and the direct way alike. Only when ps5-ha has no NPSSO of its own:
    an account set up there is never replaced."""
    session = async_get_clientsession(hass)
    base, sent = f"http://{host}:{WEB_PORT}/api", headers(host)
    try:
        async with session.get(f"{base}/psn/status", headers=sent, timeout=aiohttp.ClientTimeout(total=8)) as answer:
            if (await answer.json(content_type=None)).get("npsso_set"):
                return False
        async with session.put(f"{base}/psn/npsso", json={"npsso": npsso}, headers=sent,
                               timeout=aiohttp.ClientTimeout(total=8)) as answer:
            if answer.status != 200:
                return False
        async with session.post(f"{base}/psn/signin", headers=sent, timeout=aiohttp.ClientTimeout(total=40)) as answer:
            if not (await answer.json(content_type=None)).get("signed_in"):
                return False
        async with session.put(f"{base}/config", json={"psn": True}, headers=sent,
                               timeout=aiohttp.ClientTimeout(total=8)) as answer:
            if answer.status == 200:
                _LOGGER.info("ps5-ha at %s signed in with the PlayStation Network integration's account", host)
            return answer.status == 200
    except (aiohttp.ClientError, TimeoutError, ValueError):
        return False


class AccountCoordinator(DataUpdateCoordinator[dict[str, Any]]):
    """{"source", "level", "progress", "platinum", ..., "online_id", "avatar", "plus", "trophy_sets", "played_games",
    and with the own sign-in "sets": [...]}."""

    def __init__(self, hass: HomeAssistant, host: str, npsso: str | None) -> None:
        super().__init__(hass, _LOGGER, name=f"{DOMAIN} account {host}", update_interval=timedelta(minutes=30))
        self.host = host
        self.client = PsnClient(hass, npsso) if npsso else None
        self._npsso = npsso
        self._handed = False

    async def _from_console(self) -> dict[str, Any] | None:
        session = async_get_clientsession(self.hass)
        base = f"http://{self.host}:{WEB_PORT}/api/psn"
        try:
            async with session.get(f"{base}/status", headers=headers(self.host), timeout=aiohttp.ClientTimeout(total=8)) as answer:
                status = await answer.json(content_type=None)
            if not status.get("signed_in"):
                return None
            async with session.get(f"{base}/overview", headers=headers(self.host), timeout=aiohttp.ClientTimeout(total=40)) as answer:
                data = await answer.json(content_type=None)
        except (aiohttp.ClientError, TimeoutError, ValueError):
            return None
        return data if data.get("ok") else None

    def _from_integration(self) -> dict[str, Any] | None:
        registry = er.async_get(self.hass)
        out: dict[str, Any] = {}
        for entry in registry.entities.values():
            if entry.platform != "playstation_network" or entry.translation_key not in INTEGRATION_KEYS:
                continue
            state = self.hass.states.get(entry.entity_id)
            if state is None or state.state in ("unavailable", "unknown"):
                continue
            key = INTEGRATION_KEYS[entry.translation_key]
            out[key] = state.state if key == "online_id" else _number(state.state)
        for entry in registry.entities.values():
            if entry.platform != "playstation_network":
                continue
            state = self.hass.states.get(entry.entity_id)
            if state is None:
                continue
            if entry.domain == "image" and entry.translation_key == "avatar":
                out["avatar"] = state.attributes.get("entity_picture")
            elif entry.translation_key == "ps_plus_status" and state.state in ("on", "off"):
                out["plus"] = state.state == "on"
        return out if "level" in out else None

    async def _async_update_data(self) -> dict[str, Any]:
        if (data := await self._from_console()) is not None:
            return {**data, "source": "ps5-ha"}
        borrowed = borrowed_npsso(self.hass) or self._npsso
        if borrowed and not self._handed and await hand_to_console(self.hass, self.host, borrowed) and (data := await self._from_console()) is not None:
            return {**data, "source": "ps5-ha"}
        # Once per start, as soon as the PlayStation Network integration runs: a refusal is not repeated every 30 min.
        self._handed = self._handed or bool(borrowed)
        if self.client is None and borrowed:
            # ps5-ha does not answer or refused it: sign in here with the same NPSSO.
            self.client = PsnClient(self.hass, borrowed)
        if self.client is None and (data := self._from_integration()) is not None:
            return {**data, "source": "playstation_network"}
        if self.client is not None:
            try:
                data = await self.client.account()
                data["sets"] = await self.client.trophy_sets()
            except PsnError as err:
                if (data := self._from_integration()) is not None:
                    return {**data, "source": "playstation_network"}
                raise UpdateFailed(f"PlayStation Network: {err}") from err
            return {**data, "source": "home_assistant"}
        raise UpdateFailed("no source has the account: connect it on ps5-ha's web page, set up the PlayStation Network integration, or enter an NPSSO in this integration's options")


def _number(text: str) -> float | int | None:
    try:
        value = float(text)
    except ValueError:
        return None
    return int(value) if value.is_integer() else value
