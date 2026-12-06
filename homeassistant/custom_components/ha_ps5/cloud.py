"""What Home Assistant does for the console when ps5-ha cannot: wake it through Sony's cloud, start a game that way,
and ask the console itself whether it is on or resting (DDP).

The cloud commands are the PlayStation App's (POST .../cloudAssistedNavigation/v2/users/me/commands); they need the
account's sign-in, taken from Home Assistant's PlayStation Network integration or this integration's options, and
no Remote Play pairing. DDP's search answers without pairing: "200 Ok" when the console is on, "620 Server Standby"
in rest mode.
"""

from __future__ import annotations

import asyncio

import aiohttp

from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError

from .account import borrowed_npsso
from .console import ConsoleError
from .const import CONF_CREDENTIAL, CONF_NPSSO
from .coordinator import post
from .psn import PsnClient, PsnError
from .titles import find_title, wake_credential, wake_packet

DDP_PORT = 9302  # the PS5's; the PS4 answers on 987
DDP_SEARCH = b"SRCH * HTTP/1.1\ndevice-discovery-protocol-version:00030010\n"


class Cloud:
    """One console's cloud commands, with the client and the console's cloud ID kept."""

    def __init__(self, hass: HomeAssistant, entry) -> None:
        self.hass = hass
        self.entry = entry
        self._client: PsnClient | None = None
        self._duid: str | None = None

    def _npsso(self) -> str | None:
        return borrowed_npsso(self.hass) or self.entry.options.get(CONF_NPSSO) or None

    async def _ready(self) -> tuple[PsnClient, str]:
        npsso = self._npsso()
        if not npsso:
            raise HomeAssistantError("Waking needs the PlayStation Network sign-in: set up Home Assistant's "
                                     "PlayStation Network integration, or enter an NPSSO in ha_ps5's options.")
        if self._client is None or self._client.npsso != npsso:
            self._client, self._duid = PsnClient(self.hass, npsso), None
        if not self._duid:
            consoles = await self._client.consoles()
            if not consoles:
                raise HomeAssistantError("Sony knows no PS5 of this account that can be woken.")
            # ponytail: the first PS5 of the account; an account with several consoles would need a choice.
            self._duid = consoles[0]["duid"]
        return self._client, self._duid

    async def command(self, command: str, parameters: dict | None = None) -> None:
        """enterWorkingMode, enterRestMode or launchTitle; a refusal becomes an error the user sees."""
        try:
            client, duid = await self._ready()
            await client.command(duid, command, parameters)
        except PsnError as err:
            self._duid = None
            raise HomeAssistantError(f"Sony did not take the command: {err}") from err


async def ddp_wake(host: str, credential: str) -> None:
    """Sends the DDP wake-up three times, 0.2 s apart; the console answers nothing, it just wakes."""
    loop = asyncio.get_running_loop()
    transport, _ = await loop.create_datagram_endpoint(asyncio.DatagramProtocol, remote_addr=(host, DDP_PORT))
    try:
        for _ in range(3):
            transport.sendto(wake_packet(credential))
            await asyncio.sleep(0.2)
    finally:
        transport.close()


async def wake(hass: HomeAssistant, entry) -> None:
    """Over the LAN with the Remote Play credential when there is one, else through Sony's cloud."""
    credential = wake_credential(entry.options.get(CONF_CREDENTIAL) or "")
    if credential:
        await ddp_wake(entry.data["host"], credential)
        return
    try:
        await entry.runtime_data.cloud.command("enterWorkingMode")
    except HomeAssistantError as err:
        raise HomeAssistantError(f"{err} Waking over the LAN needs the console's Remote Play credential in ha_ps5's "
                                 "options.") from err


async def ddp_state(host: str, timeout: float = 2.0) -> str | None:
    """"on", "standby" or None (no answer: off, or not on the network)."""
    loop = asyncio.get_running_loop()
    answer: asyncio.Future[bytes] = loop.create_future()

    class Listen(asyncio.DatagramProtocol):
        def datagram_received(self, data: bytes, addr) -> None:
            if not answer.done():
                answer.set_result(data)

    # Not connected to the console's address and port: the answer may come from another port, and a connected
    # socket would drop it.
    transport, _ = await loop.create_datagram_endpoint(Listen, local_addr=("0.0.0.0", 0))
    try:
        transport.sendto(DDP_SEARCH, (host, DDP_PORT))
        data = await asyncio.wait_for(answer, timeout)
    except (TimeoutError, OSError):
        return None
    finally:
        transport.close()
    first = data.split(b"\n", 1)[0]
    return "on" if b" 200 " in first else "standby" if b" 620 " in first else None


async def start_title(hass: HomeAssistant, entry, wanted: str) -> str:
    """Starts a game or app by name or title ID: through ps5-ha when it answers (the same commands as MQTT's select
    and button), else through Sony's cloud. Returns the title ID started."""
    data = entry.runtime_data
    titles = ((data.extras.data or {}).get("titles") if data.extras else None) or []
    title = find_title(titles, wanted)
    title_id = title["id"] if title else wanted.strip().upper()
    if title:
        try:
            await post(hass, entry.data["host"], "/api/command/game_select", f"{title.get('name') or title_id} ({title_id})")
            await post(hass, entry.data["host"], "/api/command/start_game", "PRESS")
            return title_id
        except (ConsoleError, aiohttp.ClientError, TimeoutError):
            pass  # ps5-ha does not answer: the console rests or is busy; Sony's cloud can still start it
    if not (len(title_id) == 9 and title_id[:4].isalpha() and title_id[4:].isdigit()):
        raise HomeAssistantError(f"No game or app called {wanted!r} on the console.")
    await data.cloud.command("launchTitle", {"titleIds": [title_id]})
    return title_id
