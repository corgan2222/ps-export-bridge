"""Constants of the ha_ps5 integration."""

DOMAIN = "ha_ps5"
# The start of every entity ID the integration makes: sensor.ha_ps5_temperature where MQTT has sensor.ps5_temperature.
PREFIX = "ha_ps5"

CONF_TOKEN = "token"
DEFAULT_PORT = 9162
WEB_PORT = 9161
CONF_DIRECT = "direct"
CONF_NPSSO = "npsso"
CONF_CONSOLE_ID = "console_id"
CONF_CREDENTIAL = "credential"  # Remote Play user-credential for waking over DDP
TOKEN_HEADER = "X-PS5-HA-Token"

# How long a list of the console's captures is reused before the console is asked again.
LIST_FRESH_S = 60
