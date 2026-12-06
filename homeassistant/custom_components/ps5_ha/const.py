"""Constants of the PS5 (ps5-ha) integration."""

DOMAIN = "ps5_ha"

CONF_TOKEN = "token"
DEFAULT_PORT = 9162
WEB_PORT = 9161
CONF_DIRECT = "direct"
CONF_NPSSO = "npsso"
TOKEN_HEADER = "X-PS5-HA-Token"

# How long a list of the console's captures is reused before the console is asked again.
LIST_FRESH_S = 60
