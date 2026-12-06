"""The PlayStation Network asked by Home Assistant itself: the same requests ps5-ha makes on the console
(src/psn_proto.c), as the PlayStation App makes them. Only the account's tokens go to Sony, nothing about the
console or Home Assistant. Used when neither ps5-ha nor Home Assistant's PlayStation Network integration has the
account's data."""

from __future__ import annotations

import time
from typing import Any
from urllib.parse import parse_qs, urlparse

import aiohttp

from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_get_clientsession

AUTH = "https://ca.account.sony.com/api/authz/v3/oauth"
CLIENT_ID = "09515159-7237-4370-9b40-3806e67c0891"
CLIENT_BASIC = "MDk1MTUxNTktNzIzNy00MzcwLTliNDAtMzgwNmU2N2MwODkxOnVjUGprYTV0bnRCMktxc1A="
REDIRECT = "com.scee.psxandroid.scecompcall%3A%2F%2Fredirect"
SCOPE = "psn%3Amobile.v2.core%20psn%3Aclientapp"
DATA = "https://m.np.playstation.com/api"
TIMEOUT = aiohttp.ClientTimeout(total=20)


class PsnError(Exception):
    """Sony refused, or did not answer."""


def npsso_valid(npsso: str) -> bool:
    """64 letters and digits, as ps5-ha checks it."""
    return len(npsso) == 64 and npsso.isalnum() and npsso.isascii()


class PsnClient:
    """One account: signs in with the NPSSO, keeps the tokens, renews them."""

    def __init__(self, hass: HomeAssistant, npsso: str) -> None:
        self.hass = hass
        self.npsso = npsso
        self._access = ""
        self._access_until = 0.0
        self._refresh = ""
        self._refresh_until = 0.0

    @property
    def _session(self) -> aiohttp.ClientSession:
        return async_get_clientsession(self.hass)

    async def _tokens(self, body: str, what: str) -> None:
        headers = {"Content-Type": "application/x-www-form-urlencoded", "Authorization": f"Basic {CLIENT_BASIC}"}
        try:
            async with self._session.post(f"{AUTH}/token", data=body, headers=headers, timeout=TIMEOUT) as answer:
                data = await answer.json(content_type=None)
        except (aiohttp.ClientError, TimeoutError, ValueError) as err:
            raise PsnError(f"{what}: {err}") from err
        if not isinstance(data, dict) or "access_token" not in data:
            raise PsnError(f"{what}: {data.get('error_description') if isinstance(data, dict) else 'no tokens'}")
        now = time.time()
        self._access = data["access_token"]
        self._access_until = now + int(data.get("expires_in", 0))
        self._refresh = data.get("refresh_token", self._refresh)
        self._refresh_until = now + int(data.get("refresh_token_expires_in", 0))

    async def sign_in(self) -> None:
        """NPSSO to a code, the code to tokens."""
        if not npsso_valid(self.npsso):
            raise PsnError("an NPSSO is 64 letters and digits")
        url = f"{AUTH}/authorize?access_type=offline&client_id={CLIENT_ID}&redirect_uri={REDIRECT}&response_type=code&scope={SCOPE}"
        try:
            async with self._session.get(url, headers={"Cookie": f"npsso={self.npsso}"}, allow_redirects=False, timeout=TIMEOUT) as answer:
                location = answer.headers.get("Location", "")
        except (aiohttp.ClientError, TimeoutError) as err:
            raise PsnError(f"asking for a code: {err}") from err
        code = (parse_qs(urlparse(location).query).get("code") or [""])[0]
        if not code:
            raise PsnError("asking for a code: no code; the NPSSO is wrong or has run out")
        await self._tokens(f"code={code}&redirect_uri={REDIRECT}&grant_type=authorization_code&token_format=jwt", "asking for tokens")

    async def _ready(self) -> None:
        now = time.time()
        if self._access and self._access_until > now + 60:
            return
        if self._refresh and self._refresh_until > now + 60:
            try:
                await self._tokens(f"refresh_token={self._refresh}&grant_type=refresh_token&token_format=jwt&scope={SCOPE}", "renewing")
                return
            except PsnError:
                pass
        await self.sign_in()

    async def get(self, path: str) -> dict[str, Any]:
        """A data request below https://m.np.playstation.com/api."""
        await self._ready()
        headers = {"Authorization": f"Bearer {self._access}", "Accept-Language": "en-US"}
        try:
            async with self._session.get(f"{DATA}{path}", headers=headers, timeout=TIMEOUT) as answer:
                if answer.status != 200:
                    raise PsnError(f"{path}: HTTP {answer.status}")
                return await answer.json(content_type=None)
        except (aiohttp.ClientError, TimeoutError, ValueError) as err:
            raise PsnError(f"{path}: {err}") from err

    async def account(self) -> dict[str, Any]:
        """The same shape as ps5-ha's /api/psn/overview: level, progress, the four counts, sets, played, name,
        picture, PS Plus."""
        summary = await self.get("/trophy/v1/users/me/trophySummary")
        earned = summary.get("earnedTrophies") or {}
        out: dict[str, Any] = {
            "level": int(summary.get("trophyLevel", 0) or 0),
            "progress": int(summary.get("progress", 0) or 0),
            **{g: int(earned.get(g, 0) or 0) for g in ("platinum", "gold", "silver", "bronze")},
        }
        titles = await self.get("/trophy/v1/users/me/trophyTitles?limit=1")
        out["trophy_sets"] = titles.get("totalItemCount")
        played = await self.get("/gamelist/v2/users/me/titles?categories=ps4_game,ps5_native_game&limit=1&offset=0")
        out["played_games"] = played.get("totalItemCount")
        account_id = summary.get("accountId")
        if account_id:
            try:
                profile = await self.get(f"/userProfile/v1/internal/users/{account_id}/profiles")
                out["online_id"] = profile.get("onlineId")
                out["plus"] = bool(profile.get("isPlus"))
                avatars = profile.get("avatars") or []
                if avatars:
                    out["avatar"] = avatars[-1].get("url")
            except PsnError:
                pass  # the profile is an extra: without it the account still reads
        return out

    async def trophy_sets(self) -> list[dict[str, Any]]:
        """Every trophy set of the account, 100 at a time: set, name, platform, icon, progress, earned, total."""
        out: list[dict[str, Any]] = []
        total = 1
        while len(out) < total and len(out) < 2000:
            page = await self.get(f"/trophy/v1/users/me/trophyTitles?limit=100&offset={len(out)}")
            items = page.get("trophyTitles") or []
            total = int(page.get("totalItemCount", 0) or 0)
            if not items:
                break
            for t in items:
                earned, defined = t.get("earnedTrophies") or {}, t.get("definedTrophies") or {}
                out.append({
                    "set": t.get("npCommunicationId"), "name": t.get("trophyTitleName"), "platform": t.get("trophyTitlePlatform"),
                    "icon": t.get("trophyTitleIconUrl"), "progress": t.get("progress"), "updated": t.get("lastUpdatedDateTime"),
                    "earned": sum(int(v or 0) for v in earned.values()), "trophies": sum(int(v or 0) for v in defined.values()),
                })
        return out

    async def post(self, path: str, body: dict[str, Any]) -> dict[str, Any]:
        """A data request with a JSON body below https://m.np.playstation.com/api; an empty answer is {}."""
        await self._ready()
        headers = {"Authorization": f"Bearer {self._access}", "Accept-Language": "en-US"}
        try:
            async with self._session.post(f"{DATA}{path}", json=body, headers=headers, timeout=TIMEOUT) as answer:
                if answer.status not in (200, 201, 202, 204):
                    raise PsnError(f"{path}: HTTP {answer.status}: {(await answer.text())[:200]}")
                text = await answer.text()
                return await answer.json(content_type=None) if text.strip() else {}
        except (aiohttp.ClientError, TimeoutError, ValueError) as err:
            raise PsnError(f"{path}: {err}") from err

    async def consoles(self) -> list[dict[str, Any]]:
        """The account's PS5 consoles as the PlayStation App knows them: [{"duid", "device": {...}}]."""
        data = await self.get("/cloudAssistedNavigation/v2/users/me/clients?platform=PS5&includeFields=device,systemData")
        return [c for c in data.get("clients") or [] if c.get("duid")]

    async def command(self, duid: str, command: str, parameters: dict[str, Any] | None = None) -> None:
        """A command the PlayStation App sends through Sony's cloud: enterWorkingMode (wake), enterRestMode,
        launchTitle. Works without pairing and from anywhere, as long as the console is online in rest mode."""
        detail: dict[str, Any] = {"platform": "PS5", "duid": duid, "commandType": command}
        if parameters:
            detail["parameters"] = parameters
        await self.post("/cloudAssistedNavigation/v2/users/me/commands", {"commandDetail": detail})
