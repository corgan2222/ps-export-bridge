[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/H5L629ZHNX)

# ps5-ha

A local copy of [ps5-homeassistant](https://github.com/Marice/ps5-homeassistant) by Marice (GPL-3.0) with two
changes:

- **No ps5-exporter needed.** The measurements of [ps5-exporter](https://github.com/Marice/ps5-exporter) (same
  author, GPL-3.0, copied from ba8a3fc into `src/collect/`) run inside this payload. Home Assistant gets the same
  values as before; the "ps5-exporter" health entity is now called "Metrics" and says whether the measurement works.
- **A web interface** on `http://<console-ip>:9161`: every value live (temperatures, CPU cores, power rails,
  storage, network, memory, processes, and a searchable list of all metrics), and an editor for the MQTT broker
  login. The page follows the browser's language (19 languages, a selector at the top). `http://<console-ip>:9161/metrics` serves the Prometheus text; `tools/monitoring/` holds a
  Prometheus and Grafana stack with a PS5 dashboard for it.

Changes from the page need the `X-PS5-HA` header and, when the browser sends one, an `Origin` matching the page;
the stored passwords are never sent back. Without a web page password anyone on your network can open the page and
change the broker settings; with one (`web_password`, set on the page) every request needs it (HTTP Basic, any user
name, sent unencrypted like everything on port 9161).

The config lives in `/data/ps5-ha/config.json`; the first start copies an existing `/data/ps5-homeassistant/`.
Do not run the original payload at the same time: both use the local API port 9160 and the same MQTT client ID.

`make` builds `ps5-ha.elf`; `node tools/preview.mjs` shows the web interface with made-up values, without a console.

---

# ps5-ha

Your jailbroken PS5 as a device in [Home Assistant](https://www.home-assistant.io/), from inside the console.

A payload that measures the console itself (the collectors of
[ps5-exporter](https://github.com/Marice/ps5-exporter)). It publishes the console's values over MQTT, with Home
Assistant's discovery, so a "PS5" device appears by itself. Home Assistant can send a notification to the TV,
start a game or a payload, and, when you switch it on, put the console in rest mode or turn it
off.

Other integrations (such as ps5-mqtt) run on a PC and talk to the console over PSN. They know whether it is on and
what it plays. This one runs on the console: it also reports temperatures, power, the frame rate and the fan, and
it can show a notification on the screen.

## What Home Assistant gets

| Entity | Type | From |
| --- | --- | --- |
| Temperature (hottest sensor), Power (SoC and memory), GPU power, Fan, CPU load, GPU clock, Frame rate | sensor | ps5-exporter 0.3.0 or later |
| Game (its name from ShadowMountPlus, else the title ID), Game title ID, Game running | sensor, binary_sensor | ps5-exporter |
| Uptime, Free space (internal storage) | sensor | ps5-exporter |
| CPU temperature, SoC temperature (hottest), SoC temperature (average), CPU clock | sensor | ps5-exporter |
| Playing for (the running game without a break), Played today (that game today in total); Unknown while no game runs | sensor | a thread that looks every 5 seconds, today's totals in `/data/ps5-ha/playtime.txt` |
| Trophy progress of the running game, in percent (attributes: earned and total per grade, trophy set, last earned) | sensor | the console's `TRPTITLE.DAT`, read only |
| Last trophy (attributes: grade, description, game, progress, trophy set, earned, earned per grade, trophies in the set), Last trophy icon; both keep their value while the console sleeps | sensor, image | the notification database, the trophy set's `TROPHY.UCP` |
| Game art: the running game's background picture, 480 pixels wide; a dark placeholder while no game runs | image | the console |
| One per chosen game, `image.ps5_game_<title id>` (the trophy set for a game no longer installed): its icon, with play time and trophy progress as attributes; Trophy games (the list of them) | image, sensor | the console's trophy and play time data |
| Trophy history 1 to 10: the newest trophies of the chosen games with their icons; they keep their value while the console sleeps | image | the trophy sets' `TROPHY.UCP` |
| Free space (extended storage, `/mnt/ext1`), Free space (USB, `/mnt/usb0`); Unknown when the drive is not there | sensor | ps5-exporter |
| One per payload in the boot chain: whether it runs (diagnostic) | binary_sensor | the console's process table |
| Start <payload> (not for etaHEN, kstuff or ps5-ha itself) | button | the boot chain, the ELF loader |
| Game to start (every title ShadowMountPlus lists), Start game | select, button | ShadowMountPlus, the console |
| IP address (diagnostic; keeps its last value while the console sleeps) | sensor | ps5-exporter 0.3.0 or later |
| Metrics | binary_sensor (diagnostic) | whether the measurement works |
| Notification | notify | the console |
| Rest mode, Power off (only when power actions are on) | button | the console |
| Trophy, Download, Game started or stopped, Storage job | event | the console, ps5-exporter, ShadowMountPlus (see [Live events](#live-events)) |

**Extended values** (`"detail": "extended"` in the config, a switch on the web page; off by default): also a
diagnostic sensor per SoC temperature sensor, CPU core and power rail, plus direct memory used,
swap used and the process count. Switched off again, their entities are removed.

A value the console does not report shows as *Unknown*, never as 0. The console keeps no network byte counters,
so there are no network traffic entities. When the console sleeps (rest mode) or the payload stops, the whole device shows as
unavailable, and it comes back after waking.

## A notification on the TV

A notification shows the title, the message and Home Assistant's icon. Emoji work.

```yaml
action: notify.send_message
target:
  entity_id: notify.ps5_notify
data:
  message: "🔔 Someone is at the door"
```

The title is then "Home Assistant": an MQTT notify entity passes on the message only. For a title of your own,
publish JSON to the command topic:

```yaml
action: mqtt.publish
data:
  topic: ps5/<id>/command/notify
  payload: '{"title": "Front door", "message": "🔔 Someone is at the door"}'
```

`<id>` is the console's id, shown on the web page.

A picture for the icon: `"image": "http://..."` (PNG or JPEG, up to 2 MB, http only). The console shows the icon
square, so ps5-ha makes it square: its middle square, or with `"image_fit": "contain"` the whole picture with a black
border. Messages are limited to 256 bytes, and to one every
2 seconds.

The icon is fetched once from your own Home Assistant (`http://<broker host>:8123/static/icons/favicon-192x192.png`),
so it is not shipped with the payload. When that fails, the notification shows without it.

## Dashboard cards and blueprints

The folder `homeassistant/` holds what you need in Home Assistant itself. Nothing there runs on the console.

**Cards.** `ps5-cards.js` is one file and needs no other card:

| Card | Shows |
| --- | --- |
| `custom:ps5-compact-card` | The running game in one row with four gauges: frame rate, GPU power, CPU load and total power. Small enough to sit among other cards. |
| `custom:ps5-live-card`, `ps5-temperatures-card`, `ps5-cpu-card`, `ps5-storage-card`, `ps5-play-time-card`, `ps5-trophies-card` | One box of the dashboard card each, as a card of its own. |
| `custom:ps5-dashboard-card` | The whole page in one card, laid out like ps5-ha's own web page: header, now playing, live values with curves, temperatures, storage, play time and trophies. For a view of type `panel`. `sections` picks the boxes, `games` the games, `psn_device` adds a PlayStation Network account (Home Assistant's own integration) to the header: avatar, trophy level, trophy totals. |
| `custom:ps5-now-playing-card` | The running game with its art, play time, trophy progress, its latest trophy and the frame rate of the last 30 minutes. While no game runs or the console sleeps: the game played last. |
| `custom:ps5-trophy-history-card` | The latest trophies with their icons and games, also while the console sleeps. `count`: 1 to 10. |
| `custom:ps5-games-card` | Every game entity with icon, trophy progress and play time. `sort`: `recent`, `progress` or `played`; `count`: how many. |

Each card has a visual editor. `device` picks the console from the ps5-ha devices; without it `prefix` (default
`ps5`), the start of the entity IDs, applies. The cards show English or German, as Home Assistant's language is set.
The curves come from Home Assistant's recorder. The dashboard card shows what Home Assistant has entities for: the CPU
cores, the power rails and the single SoC sensors appear once **Extended values** is on. Dates follow the date format of your Home Assistant profile. On a narrow
screen the tables turn into stacked rows.

To install, copy `ps5-cards.js` to `/config/www/`, then add it under Settings, Dashboards, Resources as
`/local/ps5-cards.js?v=0.4.0`, type JavaScript module. Raise the `v` after you copy a newer file, or the browser
keeps the old one.

**Dashboard.** `dashboard.json` is a dashboard with two views: the dashboard card, and the
same data with built-in cards only (picture, tile and markdown cards), for those who want no extra file. Create a
dashboard, open its raw configuration editor and paste the file. The editor reads JSON as YAML.

**Blueprints.** Copy `blueprints/automation/ps5-ha/` to `/config/blueprints/automation/ps5-ha/` and reload
automations; they appear under Settings, Automations, Blueprints.

| Blueprint | Does |
| --- | --- |
| PS5 - notification on the TV | Shows a notification on the TV, with a camera picture if you like, when an entity changes to a state: a doorbell, a person sensor, the washing machine. |
| PS5 - light up in the trophy's colour | Turns lights the trophy's colour for a few seconds and puts each back as it was, lights that were off included. Tested with Philips Hue. |
| PS5 - daily play time limit | Says on the TV when a game was played longer than the limit today; optionally rest mode after a grace period. |
| PS5 - start payloads when ps5-ha comes up | Presses the chosen "Start <payload>" buttons once the console reports in. |

`node homeassistant/test-cards.mjs` checks the cards' time formatting without a browser.

### PSN test page

`tools/psn-demo/` is a test page that puts what the PlayStation Network knows about your account next to what ps5-ha
reads on the console. It uses [psn-api](https://github.com/achievements-app/psn-api). Both sides name a game by its
trophy set (`NPWR…_00`), so the rows join without a list of your own. From the network come the trophy list with
rarity and the day earned, the play time of the whole account and games that are no longer on the console.

```sh
cd tools/psn-demo
npm install
cp config.example.json config.json   # the console's address, and your NPSSO
npm start                            # http://127.0.0.1:9170
```

The NPSSO works like a password for the account. It stays in `config.json`, which git ignores, and the server
listens on your own computer only. `node test.mjs` checks how the two sides are joined.

## Rest mode and power off

Off by default. Switch them on with `"power_actions": true` in the config (the web page, or the local API).
Two buttons then appear on the device:

- **Rest mode** puts the console in rest mode, as its power menu does. The payloads keep running; Home Assistant
  shows the device as unavailable until the console wakes.
- **Power off** turns the console off. **This ends the jailbreak:** nothing of the homebrew runs until you start the
  exploit again.

The console shows a notification first ("Rest mode", "Turning off"). One power action per 10 seconds. Both use the
system's own services (`sceSystemStateMgrEnterStandby`, `sceSystemStateMgrTurnOff`), not a raw reboot call.

## Live events

Four event entities fire when something happens on the console. Use them as automation triggers.

| Entity | `event_type` | Other attributes | From |
| --- | --- | --- | --- |
| Trophy | `bronze`, `silver`, `gold`, `platinum` | `trophy`, `trophy_id`, `trophy_set`, and `title_id` and `game` of the game that runs | the system's notifications, ps5-exporter |
| Download | `installed`, `ready`, `addon_ready`, `update_added`, `other` | `title_id`, `message` | the system's notifications |
| Game started or stopped | `started`, `stopped` | `title_id`, `game` | ps5-exporter, every reading interval |
| Storage job | `completed`, `failed`, `cancelled` | `operation`, `title_id`, `destination`, `error` | ShadowMountPlus' copy, move, unpack and delete jobs |

How they work:

- Trophies and downloads come from the console's own notification list
  (`/system_data/priv/mms/notification2.db`). The payload never opens that file in place: when it changed, it reads
  a copy into memory and looks for new rows. It checks every 2 seconds. Notifications from homebrew (this payload's
  own included) are not events.
- Nothing fires for what happened before the payload started. After the connection to the broker was lost, an
  event older than 10 minutes is not sent.
- Nothing fires while the console sleeps.
- The trophy fields are based on one trophy notification seen on a PS5 Pro (13.60). The other grades are expected in
  the same form.

An automation that flashes the lights for a gold or platinum trophy and shows it on the TV:

```yaml
automation:
  - alias: PS5 trophy
    triggers:
      - trigger: state
        entity_id: event.ps5_trophy
    conditions:
      - condition: template
        value_template: "{{ trigger.to_state.attributes.event_type in ['gold', 'platinum'] }}"
    actions:
      - action: light.turn_on
        target:
          entity_id: light.living_room
        data:
          flash: short
      - action: notify.send_message
        target:
          entity_id: notify.ps5_notify
        data:
          message: "{{ trigger.to_state.attributes.trophy }}"
```

Home Assistant names the entities after the device and its area, so `event.ps5_trophy` can be
`event.living_room_ps5_trophy` on your system. Check the entity ID in Settings > Devices.

## Payloads and starting a game

**Payloads.** ps5-ha reads the boot chain of ps5-autoloader (`autoload.txt` on a USB drive's
`ps5_autoloader` folder, else `/data/ps5_autoloader`) and shows for each payload whether it runs. It reads the
console's process table itself, so this also works when ps5-exporter is the payload that stopped. File and process
names differ (`shadowmountplus_1.7beta5.elf` runs as `shadowmountplus.elf`), so the file name is cut at the first `_`
or at a `-` before a version number and compared with the start of the process names. When it cannot tell, the sensor
shows Unknown, not off.

**Start <payload>** sends the payload's ELF to the ELF loader on port 9021, only when it does not run (it does not stop
and restart a running one), at most once per 10 seconds. etaHEN and kstuff work on the kernel; sending them again can
hang the console, so they get no button. A notification on the TV says what happened.

**Starting a game.** Choose a title in **Game to start** and press **Start game**. When a game runs, nothing starts
and the TV says so: close the game first, so no unsaved progress is lost. The list is ShadowMountPlus' titles,
homebrew included, read every 5 minutes and after a copy, move or delete. Starting uses the system's
`sceSystemServiceLaunchApp`, in the order websrv (ps5-payload-dev) uses it. Tested with Minecraft on a PS5 Pro
(13.60); a homebrew title may not start.

## Waking the console

Not possible from Home Assistant on a jailbroken console. The payload sleeps in rest mode too, and Sony's network
wake needs a Remote Play pairing, which needs the console online with a PSN account. Tested on 13.60: a wake message
without a pairing did not wake the console, also with Remote Play switched on in the registry. Wake it with the
controller, or with your TV over HDMI-CEC.

## Installing

1. In Home Assistant, install the **Mosquitto broker** add-on (Settings, Add-ons), and create a user for the console
   (Settings, People, Users), for example `ps5`.
2. Load `ps5-ha.elf` with your ELF loader or Payload Manager, or put it in your autoloader's list.
3. Set the broker on the web page (`http://<console-ip>:9161`), or from a program on the console:

   ```sh
   curl -X PUT http://127.0.0.1:9160/config \
     -d '{"host":"192.168.1.10","username":"ps5","password":"..."}'
   ```

The device appears in Home Assistant under Settings, Devices and services, MQTT, as "PS5".

## Security

- **No TLS.** MQTT to the broker is plain, as is usual inside a home network. Keep the broker off the internet.
- **The password** is stored in `/data/ps5-ha/config.json`, readable by its owner only (0600). The API
  never returns it.
- **The local API** (`127.0.0.1:9160`) answers on the console only.
- **Commands** come from anyone who may publish on the broker: give the console's user its own password. Messages
  are checked (length, UTF-8), and notifications are limited to one every 2 seconds.
- **Power actions** are off unless you switch them on, take only `PRESS`, and run at most once per 10 seconds.
- **Live events** send the names of trophies and installed games to your broker. The notification database is only
  read, from a copy; the payload never writes or locks it.

## Topics

For a console with id `<id>` (its MAC address without colons):

| Topic | |
| --- | --- |
| `ps5/<id>/availability` | `online` / `offline`, retained; `offline` is also the last will |
| `ps5/<id>/state` | one JSON object with every value: every 10 seconds in a game (5-300, `interval`), every 60 seconds without one (5-600, `interval_idle`); a game starting or stopping is sent within 5 seconds |
| `ps5/<id>/command/notify` | `{"title": ..., "message": ...}` or plain text |
| `ps5/<id>/command/rest`, `/power_off` | `PRESS`; only while power actions are on |
| `ps5/<id>/event/trophy`, `/download`, `/game`, `/storage` | `{"event_type": ..., ...}`, not retained |
| `ps5/<id>/details` | the extended values, `{"temp_soc0": ..., "cpu_core_0": ..., ...}`, retained; only with `"detail": "extended"` |
| `ps5/<id>/trophy_games` | `{"games": [{"name", "title_id", "entity", "progress", "earned", "trophies", "platinum_earned", "last_earned", "last_trophy", "set"}, ...]}`: the chosen trophy games (changed in the last six months, or ticked on the web page), newest first; the sensor "Trophy games" |
| `ps5/<id>/game/<key>`, `.../icon` | a game's details and its icon (JPEG), retained: `image.ps5_game_<key>`, the key being the title ID in lower case (`ppsa38500`), else the trophy set (`npwr22459_00`) for a game that is not installed. Every chosen trophy game and every played game ticked on the web page has one, named "Game <game>"; homebrew never. Attributes: `name`, `title_id`, play time (`played_hours`, `sessions`, `last_played`) and trophies (`progress`, `earned`, `trophies`, per grade, `last_trophy`, `last_earned`, `set`, `changed`) |
| `ps5/<id>/trophy_history/<n>`, `.../icon` | the n-th newest earned trophy (1-10) of the chosen games and its icon, retained: `image.ps5_trophy_history_<n>` |
| `ps5/<id>/game_trophies` | the running game's trophy progress, `{"progress": 12, "earned": ..., "trophies": ..., ...}`, retained; `{"progress": null}` without a game |
| `ps5/<id>/last_trophy` | the newest trophy, `{"trophy": ..., "grade": ..., "description": ..., "game": ..., "progress": ..., "earned": ...}`, retained |
| `ps5/<id>/trophy_icon` | its icon as a JPEG, retained |
| `ps5/<id>/game_art` | the running game's art as a JPEG (at most 60 KB), retained, sent at every change; a dark placeholder while no game runs |
| `ps5/<id>/payloads` | `{"payload_<name>": true/false/null, ...}`, retained, every reading |
| `ps5/<id>/command/start/payload_<name>`, `/start_game` | `PRESS` |
| `ps5/<id>/command/game_select` | an option of the select, `Name (TITLEID)` |
| `homeassistant/<component>/ps5_<id>/<object>/config` | discovery, retained; sent again when Home Assistant restarts |

[docs/API.md](docs/API.md) describes the local API.

## Tested

On one console: PS5 Pro (CFI-7121), firmware 13.60, with Home Assistant's Mosquitto add-on. Other firmware: likely,
not verified. Rest mode (with the device back online after waking) and power off were tested on that console.

## Building

```sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
make           # ps5-ha.elf
make dev       # ps5-ha-dev.elf: the API also on the network, for testing from a PC; never release it
make test      # host tests with AddressSanitizer and UBSan (gcc, no SDK)
```

## Thanks

- The rich notification follows the payload SDK's `notify` sample by LightningMods, and
  [phantomptr/ps5upload](https://github.com/phantomptr/ps5upload) for showing it in use.
- The values come from [ps5-exporter](https://github.com/Marice/ps5-exporter).
- MQTT 3.1.1 is written from the OASIS specification.

## Licence

GPL-3.0-or-later. See `LICENSE`.
