"""Passes a capture from the console through Home Assistant, piece by piece, with Range in both directions.

The browser only ever talks to Home Assistant: the console's address and token stay inside, and the captures
play from outside the home network too. Nothing is written to disk.
"""

from __future__ import annotations

import asyncio
from collections import OrderedDict

import aiohttp
from aiohttp import web

from homeassistant.components.ffmpeg import get_ffmpeg_manager
from homeassistant.components.http import HomeAssistantView
from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_get_clientsession

from .const import DOMAIN

# What is taken over from the console's answer.
PASSED_HEADERS = ("Content-Type", "Content-Length", "Content-Range", "Accept-Ranges")


class MediaProxyView(HomeAssistantView):
    """/api/ha_ps5/<entry>/<file|thumb>/<path below the captures folder>."""

    url = "/api/ha_ps5/{entry_id}/{kind}/{path:.+}"
    name = "api:ha_ps5:media"
    # The media browser plays a signed path and loads small pictures with the user's login.
    requires_auth = True

    def __init__(self, hass: HomeAssistant) -> None:
        """Keep Home Assistant for finding the console."""
        self.hass = hass
        # A video's small picture is made once by ffmpeg and kept here: the console's own is JPEG XR, which no
        # browser shows. One at a time, so playing a video still gets one of the console's two connections.
        self._pictures: OrderedDict[str, bytes] = OrderedDict()
        self._making = asyncio.Semaphore(1)

    async def _video_picture(self, console, path: str) -> web.Response:
        """A frame from a few seconds into the video, 320 pixels wide, as JPEG."""
        key = f"{console.host}/{path}"
        if (picture := self._pictures.get(key)) is None:
            async with self._making:
                if (picture := self._pictures.get(key)) is None:
                    picture = await self._frame(console, path, 3) or await self._frame(console, path, 0)
                    if not picture:
                        raise web.HTTPNotFound
                    self._pictures[key] = picture
                    while len(self._pictures) > 600:
                        self._pictures.popitem(last=False)
        self._pictures.move_to_end(key)
        return web.Response(body=picture, content_type="image/jpeg", headers={"Cache-Control": "private, max-age=2592000"})

    async def _frame(self, console, path: str, second: int) -> bytes:
        token = console.headers["X-PS5-HA-Token"]
        process = await asyncio.create_subprocess_exec(
            get_ffmpeg_manager(self.hass).binary, "-hide_banner", "-loglevel", "error",
            "-headers", f"X-PS5-HA-Token: {token}\r\n", "-ss", str(second),
            "-i", f"{console.base}/media/file/{path}",
            "-frames:v", "1", "-vf", "scale=320:-2", "-f", "image2", "-c:v", "mjpeg", "-q:v", "5", "pipe:1",
            stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL,
        )
        try:
            out, _ = await asyncio.wait_for(process.communicate(), timeout=30)
        except TimeoutError:
            process.kill()
            return b""
        return out if process.returncode == 0 else b""

    async def get(self, request: web.Request, entry_id: str, kind: str, path: str) -> web.StreamResponse:
        """Fetch the file from the console and pass it on as it comes."""
        entry = self.hass.config_entries.async_get_entry(entry_id)
        if entry is None or entry.domain != DOMAIN or kind not in ("file", "thumb") or ".." in path:
            raise web.HTTPNotFound
        console = entry.runtime_data.console
        if kind == "thumb" and path.startswith("video/"):
            return await self._video_picture(console, path)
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


# Sony's servers ps5-ha talks to (src/psn.c); the relay goes nowhere else.
SONY_HOSTS = ("ca.account.sony.com", "m.np.playstation.com", "psnobj.prod.dl.playstation.net", "image.api.playstation.com")


class RelayView(HomeAssistantView):
    """/api/ha_ps5/relay/<entry>: asks Sony for a console that cannot reach it (ps5-ha's psn.c).

    The console sends Sony's address in X-Relay-URL, the method in X-Relay-Method, each of Sony's headers in an
    X-Relay-Header, the body as the body, and its token. Sony's status, Location and body go back unchanged:
    signing in, reading and joining the lists stay on the console.
    """

    url = "/api/ha_ps5/relay/{entry_id}"
    name = "api:ha_ps5:relay"
    requires_auth = False  # the console has no Home Assistant login; its token stands in

    def __init__(self, hass: HomeAssistant) -> None:
        self.hass = hass

    async def post(self, request: web.Request, entry_id: str) -> web.StreamResponse:
        entry = self.hass.config_entries.async_get_entry(entry_id)
        if entry is None or entry.domain != DOMAIN or request.headers.get("X-PS5-HA-Token") != entry.data.get("token"):
            return web.Response(status=403, text="not this console")
        target = request.headers.get("X-Relay-URL", "")
        host = target.split("/", 3)[2] if target.startswith("https://") and target.count("/") >= 2 else ""
        if host not in SONY_HOSTS:
            return web.Response(status=400, text="only Sony's servers")
        method = "POST" if request.headers.get("X-Relay-Method") == "POST" else "GET"
        forward: dict[str, str] = {}
        for line in request.headers.getall("X-Relay-Header", []):
            name, _, value = line.partition(":")
            if name.strip() and name.strip().lower() not in ("host", "content-length"):
                forward[name.strip()] = value.strip()
        forward.setdefault("User-Agent", "Mozilla/5.0")  # what ps5-ha sends when it reaches Sony itself
        body = await request.read() if method == "POST" else None
        session = async_get_clientsession(self.hass)
        try:
            async with session.request(method, target, headers=forward, data=body, allow_redirects=False,
                                       timeout=aiohttp.ClientTimeout(total=25)) as answer:
                data = await answer.read()
                out = {"Content-Type": answer.headers.get("Content-Type", "application/octet-stream")}
                if "Location" in answer.headers:
                    out["Location"] = answer.headers["Location"]
                return web.Response(status=answer.status, body=data, headers=out)
        except (aiohttp.ClientError, TimeoutError) as err:
            return web.Response(status=502, text=f"Sony did not answer: {err}")
