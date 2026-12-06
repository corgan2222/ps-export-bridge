"""Set up a console: its address, the media server's port and the token from ps5-ha's web page."""

from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant.config_entries import ConfigEntry, ConfigFlow, ConfigFlowResult, OptionsFlow
from homeassistant.core import callback
from homeassistant.const import CONF_HOST, CONF_PORT

from .console import Console, ConsoleAuthError, ConsoleError
from .const import CONF_DIRECT, CONF_NPSSO, CONF_TOKEN, DEFAULT_PORT, DOMAIN
from .psn import PsnClient, PsnError, npsso_valid


class Ps5ConfigFlow(ConfigFlow, domain=DOMAIN):
    """Ask for the console and check it answers."""

    VERSION = 1

    @staticmethod
    @callback
    def async_get_options_flow(entry: ConfigEntry) -> Ps5OptionsFlow:
        """The settings that can change later."""
        return Ps5OptionsFlow()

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
                    data={CONF_HOST: host, CONF_PORT: user_input[CONF_PORT], CONF_TOKEN: user_input[CONF_TOKEN].strip(),
                          CONF_DIRECT: user_input.get(CONF_DIRECT, False)},
                    description_placeholders={"count": str(len(items))},
                )
        schema = vol.Schema(
            {
                vol.Required(CONF_HOST, default=(user_input or {}).get(CONF_HOST, "")): str,
                vol.Required(CONF_PORT, default=DEFAULT_PORT): int,
                vol.Required(CONF_TOKEN): str,
                vol.Optional(CONF_DIRECT, default=False): bool,
            }
        )
        return self.async_show_form(step_id="user", data_schema=schema, errors=errors)


class Ps5OptionsFlow(OptionsFlow):
    """The direct way on or off, and an NPSSO for the PlayStation Network when neither ps5-ha nor Home Assistant's
    PlayStation Network integration has the account: the same steps as ps5-ha's web page, signed in here."""

    async def async_step_init(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """The one step: the NPSSO is checked by signing in before it is kept."""
        errors: dict[str, str] = {}
        placeholders = {"error": ""}
        options = self.config_entry.options
        if user_input is not None:
            npsso = (user_input.get(CONF_NPSSO) or "").strip()
            if npsso and not npsso_valid(npsso):
                errors[CONF_NPSSO] = "npsso_format"
            elif npsso and npsso != options.get(CONF_NPSSO):
                try:
                    await PsnClient(self.hass, npsso).sign_in()
                except PsnError as err:
                    errors[CONF_NPSSO] = "npsso_refused"
                    placeholders["error"] = str(err)
            if not errors:
                return self.async_create_entry(data={CONF_DIRECT: user_input.get(CONF_DIRECT, False), CONF_NPSSO: npsso})
        direct = options.get(CONF_DIRECT, self.config_entry.data.get(CONF_DIRECT, False))
        schema = vol.Schema(
            {
                vol.Optional(CONF_DIRECT, default=direct): bool,
                vol.Optional(CONF_NPSSO, default=options.get(CONF_NPSSO, "")): str,
            }
        )
        return self.async_show_form(step_id="init", data_schema=schema, errors=errors, description_placeholders=placeholders)
