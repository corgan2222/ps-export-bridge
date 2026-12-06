"""The console's screenshots and videos in the media browser: console, then screenshots or videos, then game,
then the files, newest first. Every level asks the console's list (kept for a minute); nothing is copied."""

from __future__ import annotations

from datetime import datetime
from urllib.parse import quote

from homeassistant.components.media_player import BrowseError, MediaClass, MediaType
from homeassistant.components.media_source import (
    BrowseMediaSource,
    MediaSource,
    MediaSourceItem,
    PlayMedia,
    Unresolvable,
)
from homeassistant.core import HomeAssistant
from homeassistant.util import dt as dt_util

from .console import ConsoleAuthError, ConsoleError
from .const import DOMAIN

KINDS = {"photo": ("Screenshots", MediaClass.IMAGE), "video": ("Videos", MediaClass.VIDEO)}


async def async_get_media_source(hass: HomeAssistant) -> Ps5MediaSource:
    """Set up the media source."""
    return Ps5MediaSource(hass)


def _url(entry_id: str, kind: str, path: str) -> str:
    return f"/api/ps5_ha/{entry_id}/{kind}/{quote(path)}"


class Ps5MediaSource(MediaSource):
    """Identifiers: "<entry>", "<entry>|photo", "<entry>|photo|<title id>", "<entry>|f|<path>"."""

    name = "PS5"

    def __init__(self, hass: HomeAssistant) -> None:
        """Keep Home Assistant."""
        super().__init__(DOMAIN)
        self.hass = hass

    def _entries(self):
        return [e for e in self.hass.config_entries.async_entries(DOMAIN) if getattr(e, "runtime_data", None)]

    def _entry(self, entry_id: str):
        entry = self.hass.config_entries.async_get_entry(entry_id)
        if entry is None or entry.domain != DOMAIN or not getattr(entry, "runtime_data", None):
            raise BrowseError("unknown console")
        return entry

    def _game(self, title_id: str, names: dict | None = None) -> tuple[str, str | None]:
        """A game's name and picture from its entity image.<prefix>_game_<title id>, sent by ps5-ha over MQTT."""
        # A game's entity is named after its title ID or, when ps5-ha knows it by its trophy set only, after the
        # set; its attribute title_id says which title it is either way.
        wanted = f"_game_{title_id.lower()}"
        for state in self.hass.states.async_all("image"):
            if state.entity_id.endswith(wanted) or (title_id and state.attributes.get("title_id") == title_id):
                return state.attributes.get("name") or title_id, state.attributes.get("entity_picture")
        # Not sent to Home Assistant: ps5-ha's list of the account's games still knows its name.
        if names and title_id in names:
            return names[title_id]
        return title_id or "Other", None

    async def async_resolve_media(self, item: MediaSourceItem) -> PlayMedia:
        """A file's address on Home Assistant, which passes it through from the console."""
        parts = (item.identifier or "").split("|", 2)
        if len(parts) != 3 or parts[1] != "f":
            raise Unresolvable("not a file")
        entry_id, _, path = parts
        if self.hass.config_entries.async_get_entry(entry_id) is None:
            raise Unresolvable("unknown console")
        mime = "image/jpeg" if path.lower().endswith((".jpg", ".jpeg")) else "video/webm" if path.lower().endswith(".webm") else "video/mp4"
        return PlayMedia(_url(entry_id, "file", path), mime)

    async def async_browse_media(self, item: MediaSourceItem) -> BrowseMediaSource:
        """One level of the tree."""
        if not item.identifier:
            entries = self._entries()
            if len(entries) == 1:
                return await self._console(entries[0].entry_id)
            return BrowseMediaSource(
                domain=DOMAIN, identifier=None, media_class=MediaClass.APP, media_content_type="", title="PS5",
                can_play=False, can_expand=True, children_media_class=MediaClass.DIRECTORY,
                children=[self._folder(e.entry_id, e.title, MediaClass.DIRECTORY) for e in entries],
            )
        parts = item.identifier.split("|")
        if len(parts) == 1:
            return await self._console(parts[0])
        if len(parts) == 2 and parts[1] in KINDS:
            return await self._kind(parts[0], parts[1])
        if len(parts) == 3 and parts[1] in KINDS:
            return await self._files(parts[0], parts[1], parts[2])
        raise BrowseError("unknown item")

    def _folder(self, identifier: str, title: str, media_class: MediaClass, thumbnail: str | None = None) -> BrowseMediaSource:
        return BrowseMediaSource(
            domain=DOMAIN, identifier=identifier, media_class=MediaClass.DIRECTORY, media_content_type="",
            title=title, can_play=False, can_expand=True, children_media_class=media_class, thumbnail=thumbnail,
        )

    async def _items(self, entry_id: str) -> list[dict]:
        console = self._entry(entry_id).runtime_data.console
        try:
            return await console.items()
        except ConsoleAuthError as err:
            raise BrowseError("The console refused the token: copy it again from ps5-ha's web page.") from err
        except ConsoleError as err:
            raise BrowseError("The PS5 is off or ps5-ha does not run on it.") from err

    async def _console(self, entry_id: str) -> BrowseMediaSource:
        entry = self._entry(entry_id)
        items = await self._items(entry_id)
        children = []
        for kind, (title, media_class) in KINDS.items():
            count = sum(1 for i in items if i.get("type") == kind)
            children.append(self._folder(f"{entry_id}|{kind}", f"{title} ({count})", media_class))
        return BrowseMediaSource(
            domain=DOMAIN, identifier=entry_id, media_class=MediaClass.DIRECTORY, media_content_type="",
            title=entry.title, can_play=False, can_expand=True, children_media_class=MediaClass.DIRECTORY, children=children,
        )

    async def _kind(self, entry_id: str, kind: str) -> BrowseMediaSource:
        items = [i for i in await self._items(entry_id) if i.get("type") == kind]
        newest: dict[str, int] = {}
        count: dict[str, int] = {}
        for i in items:
            tid = i.get("title_id") or ""
            newest[tid] = max(newest.get(tid, 0), int(i.get("time", 0)))
            count[tid] = count.get(tid, 0) + 1
        names = await self._entry(entry_id).runtime_data.console.names()
        children = []
        for tid in sorted(newest, key=lambda t: newest[t], reverse=True):
            name, picture = self._game(tid, names)
            children.append(self._folder(f"{entry_id}|{kind}|{tid}", f"{name} ({count[tid]})", KINDS[kind][1], picture))
        title, media_class = KINDS[kind]
        return BrowseMediaSource(
            domain=DOMAIN, identifier=f"{entry_id}|{kind}", media_class=MediaClass.DIRECTORY, media_content_type="",
            title=title, can_play=False, can_expand=True, children_media_class=MediaClass.DIRECTORY, children=children,
        )

    async def _files(self, entry_id: str, kind: str, title_id: str) -> BrowseMediaSource:
        items = [i for i in await self._items(entry_id) if i.get("type") == kind and (i.get("title_id") or "") == title_id]
        name, picture = self._game(title_id, await self._entry(entry_id).runtime_data.console.names())
        media_class = KINDS[kind][1]
        children = []
        for i in items:
            path = i["path"]
            when = dt_util.as_local(datetime.fromtimestamp(int(i.get("time", 0)), dt_util.UTC))
            size = int(i.get("size", 0))
            label = when.strftime("%Y-%m-%d %H:%M") + (f" · {size / 1048576:.0f} MB" if kind == "video" else "")
            children.append(
                BrowseMediaSource(
                    domain=DOMAIN, identifier=f"{entry_id}|f|{path}", media_class=media_class,
                    media_content_type=MediaType.IMAGE if kind == "photo" else MediaType.VIDEO, title=label,
                    can_play=True, can_expand=False,
                    # A screenshot has a small picture on the console; a video's is in a format no browser shows.
                    thumbnail=_url(entry_id, "thumb", path) if kind == "photo" else picture,
                )
            )
        return BrowseMediaSource(
            domain=DOMAIN, identifier=f"{entry_id}|{kind}|{title_id}", media_class=MediaClass.DIRECTORY,
            media_content_type="", title=name, can_play=False, can_expand=True, children_media_class=media_class,
            children=children, thumbnail=picture,
        )
