"""Set up a console: Home Assistant finds it by itself (zeroconf, ps5-ha announces _ha-ps5._tcp), or the user types
its address; either way the six-digit code from ps5-ha's web page pairs it, and ps5-ha hands over the token."""

from __future__ import annotations

from typing import Any

import aiohttp
import voluptuous as vol

from homeassistant.config_entries import ConfigEntry, ConfigFlow, ConfigFlowResult, OptionsFlow
from homeassistant.const import CONF_HOST, CONF_PORT
from homeassistant.core import callback
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo

from .const import CONF_CONSOLE_ID, CONF_CREDENTIAL, CONF_DIRECT, CONF_NPSSO, CONF_TOKEN, DOMAIN, WEB_PORT
from .psn import PsnClient, PsnError, npsso_valid
from .account import borrowed_npsso
from .remoteplay import RegisterError, register
from .titles import wake_credential

CONF_PIN = "pin"

CONF_CODE = "code"


class PairError(Exception):
    """The code was refused, or the console did not answer."""

    def __init__(self, reason: str) -> None:
        super().__init__(reason)
        self.reason = reason


async def pair(hass, host: str, code: str) -> dict[str, Any]:
    """Trades the code for {"token", "port", "console_id"} (ps5-ha's /api/pair)."""
    session = async_get_clientsession(hass)
    try:
        async with session.post(f"http://{host}:{WEB_PORT}/api/pair", json={"code": code.strip()},
                                timeout=aiohttp.ClientTimeout(total=10)) as answer:
            data = await answer.json(content_type=None)
            if answer.status == 404:
                raise PairError("too_old")
            if answer.status != 200 or not data.get("token"):
                raise PairError("invalid_code")
            return data
    except (aiohttp.ClientError, TimeoutError, ValueError) as err:
        raise PairError("cannot_connect") from err


class Ps5ConfigFlow(ConfigFlow, domain=DOMAIN):
    """Find or type the console, then pair with the code."""

    VERSION = 2

    def __init__(self) -> None:
        self._host: str | None = None
        self._model = "PS5"

    @staticmethod
    @callback
    def async_get_options_flow(entry: ConfigEntry) -> Ps5OptionsFlow:
        """The settings that can change later."""
        return Ps5OptionsFlow()

    async def async_step_zeroconf(self, info: ZeroconfServiceInfo) -> ConfigFlowResult:
        """ps5-ha announced itself; the console's ID keeps it one entry, its address follows it."""
        console_id = (info.properties or {}).get("id")
        if not console_id:
            return self.async_abort(reason="not_ps5_ha")
        await self.async_set_unique_id(console_id)
        self._abort_if_unique_id_configured(updates={CONF_HOST: str(info.ip_address)})
        self._host = str(info.ip_address)
        self._model = (info.properties or {}).get("model") or "PS5"
        self.context["title_placeholders"] = {"name": f"{self._model} ({self._host})"}
        return await self.async_step_code()

    async def async_step_code(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """The code from ps5-ha's web page."""
        errors: dict[str, str] = {}
        if user_input is not None:
            try:
                return await self._create(self._host, user_input[CONF_CODE])
            except PairError as err:
                errors["base" if err.reason == "cannot_connect" else CONF_CODE] = err.reason
        return self.async_show_form(step_id="code", data_schema=vol.Schema({vol.Required(CONF_CODE): str}),
                                    errors=errors, description_placeholders={"host": self._host or "", "model": self._model})

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """By hand: the address and the code."""
        errors: dict[str, str] = {}
        if user_input is not None:
            try:
                return await self._create(user_input[CONF_HOST].strip(), user_input[CONF_CODE])
            except PairError as err:
                errors["base" if err.reason == "cannot_connect" else CONF_CODE] = err.reason
        schema = vol.Schema({vol.Required(CONF_HOST, default=(user_input or {}).get(CONF_HOST, "")): str,
                             vol.Required(CONF_CODE): str})
        return self.async_show_form(step_id="user", data_schema=schema, errors=errors)

    async def _create(self, host: str | None, code: str) -> ConfigFlowResult:
        data = await pair(self.hass, host or "", code)
        console_id = data.get("console_id") or host
        await self.async_set_unique_id(console_id)
        self._abort_if_unique_id_configured(updates={CONF_HOST: host})
        return self.async_create_entry(
            title=f"PS5 {host}",
            data={CONF_HOST: host, CONF_PORT: int(data.get("port") or 9162), CONF_TOKEN: data["token"],
                  CONF_CONSOLE_ID: console_id, CONF_DIRECT: True},
        )


class Ps5OptionsFlow(OptionsFlow):
    """The direct way on or off, the NPSSO (taken from Home Assistant's PlayStation Network integration when it runs),
    and waking: either the PIN from the PS5's Link Device screen, which pairs and keeps the credential, or the
    credential itself."""

    async def async_step_init(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """The one step: the NPSSO is checked by signing in, the PIN by pairing, before anything is kept."""
        errors: dict[str, str] = {}
        placeholders = {"error": ""}
        options = self.config_entry.options
        if user_input is not None:
            npsso = (user_input.get(CONF_NPSSO) or "").strip()
            client = None
            if npsso and not npsso_valid(npsso):
                errors[CONF_NPSSO] = "npsso_format"
            elif npsso:
                client = PsnClient(self.hass, npsso)
                if npsso != options.get(CONF_NPSSO):
                    try:
                        await client.sign_in()
                    except PsnError as err:
                        errors[CONF_NPSSO] = "npsso_refused"
                        placeholders["error"] = str(err)
            credential = (user_input.get(CONF_CREDENTIAL) or "").strip()
            if credential and not wake_credential(credential):
                errors[CONF_CREDENTIAL] = "credential_format"
            pin = (user_input.get(CONF_PIN) or "").replace(" ", "")
            if pin and not errors:
                try:
                    credential = await self._pair(pin, client)
                except (RegisterError, PsnError) as err:
                    errors[CONF_PIN] = "pin_failed"
                    placeholders["error"] = str(err)
            if not errors:
                return self.async_create_entry(data={CONF_DIRECT: user_input.get(CONF_DIRECT, True), CONF_NPSSO: npsso,
                                                     CONF_CREDENTIAL: credential})
        direct = options.get(CONF_DIRECT, self.config_entry.data.get(CONF_DIRECT, True))
        npsso_default = options.get(CONF_NPSSO) or borrowed_npsso(self.hass) or ""
        schema = vol.Schema(
            {
                vol.Optional(CONF_DIRECT, default=direct): bool,
                vol.Optional(CONF_NPSSO, default=npsso_default): str,
                vol.Optional(CONF_PIN, default=""): str,
                vol.Optional(CONF_CREDENTIAL, default=options.get(CONF_CREDENTIAL, "")): str,
            }
        )
        return self.async_show_form(step_id="init", data_schema=schema, errors=errors, description_placeholders=placeholders)

    async def _pair(self, pin: str, client: PsnClient | None) -> str:
        """Pairs with the PIN and returns the wake credential. The account's number, which Remote Play wants, comes
        from Sony with the NPSSO."""
        if client is None:
            npsso = borrowed_npsso(self.hass)
            if not npsso:
                raise RegisterError("pairing needs the PlayStation Network account: fill in the NPSSO")
            client = PsnClient(self.hass, npsso)
        summary = await client.get("/trophy/v1/users/me/trophySummary")
        account_id = summary.get("accountId")
        if not account_id:
            raise RegisterError("Sony did not name the account")
        fields = await register(self.config_entry.data[CONF_HOST], account_id, pin)
        key = fields.get("PS5-RegistKey") or ""
        credential = wake_credential(key) if len(key) == 16 else None
        if not credential:
            raise RegisterError("the console answered without a RegistKey")
        return credential
