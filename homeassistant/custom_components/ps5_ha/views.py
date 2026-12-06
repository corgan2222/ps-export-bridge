"""Passes a capture from the console through Home Assistant, piece by piece, with Range in both directions.

The browser only ever talks to Home Assistant: the console's address and token stay inside, and the captures
play from outside the home network too. Nothing is written to disk.
"""

from __future__ import annotations

import aiohttp
from aiohttp import web

from homeassistant.components.http import HomeAssistantView
from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_get_clientsession

from .const import DOMAIN

# What is taken over from the console's answer.
PASSED_HEADERS = ("Content-Type", "Content-Length", "Content-Range", "Accept-Ranges")


class MediaProxyView(HomeAssistantView):
    """/api/ps5_ha/<entry>/<file|thumb>/<path below the captures folder>."""

    url = "/api/ps5_ha/{entry_id}/{kind}/{path:.+}"
    name = "api:ps5_ha:media"
    # The media browser plays a signed path and loads small pictures with the user's login.
    requires_auth = True

    def __init__(self, hass: HomeAssistant) -> None:
        """Keep Home Assistant for finding the console."""
        self.hass = hass

    async def get(self, request: web.Request, entry_id: str, kind: str, path: str) -> web.StreamResponse:
        """Fetch the file from the console and pass it on as it comes."""
        entry = self.hass.config_entries.async_get_entry(entry_id)
        if entry is None or entry.domain != DOMAIN or kind not in ("file", "thumb") or ".." in path:
            raise web.HTTPNotFound
        console = entry.runtime_data.console
        headers = dict(console.headers)
        if kind == "file" and (wanted := request.headers.get("Range")):
            headers["Range"] = wanted
        session = async_get_clientsession(self.hass)
        try:
            upstream = await session.get(
                f"{console.base}/media/{kind}/{path}",
                headers=headers,
                timeout=aiohttp.ClientTimeout(total=None, sock_connect=5, sock_read=30),
            )
        except (aiohttp.ClientError, TimeoutError) as err:
            raise web.HTTPBadGateway(text=f"the console does not answer: {err}") from err
        try:
            if upstream.status not in (200, 206):
                raise web.HTTPNotFound if upstream.status == 404 else web.HTTPBadGateway(text=f"the console answered {upstream.status}")
            response = web.StreamResponse(status=upstream.status)
            for name in PASSED_HEADERS:
                if name in upstream.headers:
                    response.headers[name] = upstream.headers[name]
            response.headers["Cache-Control"] = "private, max-age=86400"
            await response.prepare(request)
            async for chunk in upstream.content.iter_chunked(64 * 1024):
                await response.write(chunk)
            await response.write_eof()
            return response
        finally:
            upstream.release()
