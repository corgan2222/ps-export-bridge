"""Set up a console: its address, the media server's port and the token from ps5-ha's web page."""

from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant.config_entries import ConfigFlow, ConfigFlowResult
from homeassistant.const import CONF_HOST, CONF_PORT

from .console import Console, ConsoleAuthError, ConsoleError
from .const import CONF_TOKEN, DEFAULT_PORT, DOMAIN


class Ps5ConfigFlow(ConfigFlow, domain=DOMAIN):
    """Ask for the console and check it answers."""

    VERSION = 1

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """The one step."""
        errors: dict[str, str] = {}
        if user_input is not None:
            host = user_input[CONF_HOST].strip()
            await self.async_set_unique_id(host)
            self._abort_if_unique_id_configured()
            console = Console(self.hass, host, user_input[CONF_PORT], user_input[CONF_TOKEN].strip())
            try:
                items = await console.items(fresh=True)
            except ConsoleAuthError:
                errors[CONF_TOKEN] = "invalid_token"
            except ConsoleError:
                errors["base"] = "cannot_connect"
            else:
                return self.async_create_entry(
                    title=f"PS5 {host}",
                    data={CONF_HOST: host, CONF_PORT: user_input[CONF_PORT], CONF_TOKEN: user_input[CONF_TOKEN].strip()},
                    description_placeholders={"count": str(len(items))},
                )
        schema = vol.Schema(
            {
                vol.Required(CONF_HOST, default=(user_input or {}).get(CONF_HOST, "")): str,
                vol.Required(CONF_PORT, default=DEFAULT_PORT): int,
                vol.Required(CONF_TOKEN): str,
            }
        )
        return self.async_show_form(step_id="user", data_schema=schema, errors=errors)
