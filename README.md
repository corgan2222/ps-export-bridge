<p align="center">
  <img src="./docs/logo.png" width="120" alt="PS Export Bridge" />
</p>
<h1 align="center">PS Export Bridge</h1>

<p align="center"><b>Your jailbroken PS5 as a device in Home Assistant, measured from inside the console.</b><br>
Temperatures, power, frame rate, games, trophies, play time, screenshots and videos.<br>
One payload, a web page of its own, and two ways into Home Assistant.</p>

<p align="center">
  <img src="https://img.shields.io/badge/PS5-payload-0070d1?logo=playstation&logoColor=white" alt="PS5 payload" />
  <img src="https://img.shields.io/badge/Home%20Assistant-MQTT%20or%20integration-18bcf2?logo=homeassistant&logoColor=white" alt="Home Assistant" />
  <img src="https://img.shields.io/badge/license-GPL--3.0-8b5cf6" alt="GPL-3.0" />
</p>

<p align="center">
  <img src="./docs/screenshots/gta6-overview.png" width="900" alt="PS Export Bridge's web page with a running game" />
</p>

## ✨ What it is

PS Export Bridge is a payload (`ps5-export-bridge.elf`) that runs on the console. It reads what only the console itself knows and hands it
to [Home Assistant](https://www.home-assistant.io/):

- 🌡️ **Live values**: temperatures, power, fan, CPU load, GPU clock and the frame rate of the running game.
- 🎮 **Games**: what runs, for how long, play time per game, and a button to start a game.
- 🏆 **Trophies**: progress per game, the latest trophy with its icon, a history, and your PlayStation Network
  account combined with what is on the console.
- 📸 **Screenshots and videos** of the console in Home Assistant's media browser.
- 🔔 **Notifications on the TV**, rest mode, power off, starting payloads.
- 📈 **Prometheus metrics** on `/metrics`, with a Grafana dashboard to go with them.
- 🖥️ **A web page** on `http://<console-ip>:9161` with every value live, and all settings.

Integrations that run on a PC and ask the PlayStation Network know whether the console is on and what it plays.
PS Export Bridge runs on the console, so it also knows how hot it is, how many frames it draws and what trophy you earned ten
seconds ago, with or without an internet connection.

## 🧭 Two ways into Home Assistant

Pick one. Both make the same entities; the integration can do a few things more.

```mermaid
flowchart LR
  PS5["🎮 PS5<br/>PS Export Bridge payload"]
  MQTT["📡 MQTT broker"]
  HA["🏠 Home Assistant"]
  INT["🧩 PS Export Bridge integration"]
  PS5 -- "Way 1: publishes" --> MQTT --> HA
  PS5 <-- "Way 2: asked directly" --> INT --> HA
```

| | 📡 Way 1: MQTT | 🧩 Way 2: PS Export Bridge integration |
|---|:---:|:---:|
| Live values, temperatures, storage | ✅ | ✅ |
| Games, play time, trophies | ✅ | ✅ |
| Rest mode, power off, start a game, notifications | ✅ | ✅ |
| Live events (trophy, download, game, storage job) | ✅ | ✅ |
| Screenshots and videos in the media browser | ➖ | ✅ |
| Media player entity with the running game | ➖ | ✅ |
| Wake the PS5 from rest mode | ➖ | ✅ |
| PlayStation Network data when the PS5 cannot reach Sony | ➖ | ✅ |
| Dashboard cards brought along | ➖ | ✅ |
| Works without an MQTT broker | ➖ | ✅ |
| Works without installing anything in Home Assistant | ✅ | ➖ |
| Entity names start with | `ps5_` | `ps_export_bridge_` |

You choose the way on PS Export Bridge's web page, in the box **Connect to Home Assistant**. "Both at once" is possible and
makes every entity twice.

### 📡 Way 1: PS5 payload → MQTT → Home Assistant

The classic way. PS Export Bridge publishes everything to your MQTT broker with Home Assistant's discovery, and a "PS5" device
appears by itself.

1. In Home Assistant, install the **Mosquitto broker** add-on and create a user for the console, for example `ps5`.
2. Load `ps5-export-bridge.elf` on the console (see [Installing](#-installing)).
3. Open `http://<console-ip>:9161`, choose **MQTT** and enter the broker's address, user and password.
4. The device shows up under *Settings → Devices & services → MQTT* as "PS5".

<p align="center"><img src="./docs/screenshots/connect-mqtt.png" width="800" alt="The MQTT way on PS Export Bridge's web page" /></p>

### 🧩 Way 2: PS5 payload → PS Export Bridge integration → Home Assistant

No broker. The [PS Export Bridge integration](https://github.com/corgan2222/ha-ps-export-bridge) asks PS Export Bridge itself.

1. Load `ps5-export-bridge.elf` on the console (see [Installing](#-installing)).
2. Install the **PS Export Bridge** integration in Home Assistant, from HACS or by copying its folder, and restart Home Assistant.
3. Home Assistant finds the PS5 by itself (*Settings → Devices & services*, "Discovered"). Click **Add**.
4. Open `http://<console-ip>:9161`, choose **PS Export Bridge integration**, press **Show a code** and type the six digits into Home
   Assistant. The code works once and for five minutes; no token to copy.

<p align="center"><img src="./docs/screenshots/connect-integration.png" width="800" alt="The integration way on PS Export Bridge's web page, with the pairing code" /></p>

## 📟 In Home Assistant

Either way the PS5 becomes one device with its sensors, buttons and events:

<table>
  <tr>
    <td><img src="./docs/screenshots/device.jpg" alt="The PS5 device in Home Assistant" /></td>
    <td><img src="./docs/screenshots/device-sensors.jpg" alt="The device's sensors and activity" /></td>
  </tr>
</table>

With the PS Export Bridge integration the console's screenshots and videos sit in the media browser, sorted by game:

<table>
  <tr>
    <td><img src="./docs/screenshots/media-screenshots.jpg" alt="Screenshots by game in the media browser" /></td>
    <td><img src="./docs/screenshots/media-videos.jpg" alt="Videos by game in the media browser" /></td>
  </tr>
</table>

## 🏆 Trophies from the PS5 and from PlayStation Network

The console knows the trophies earned on it, also those not yet synced. Your PlayStation Network account knows every
console you own, how rare each trophy is and the play time everywhere. PS Export Bridge puts both together, one row per game,
and Home Assistant gets the result, whichever way you chose.

<p align="center"><img src="./docs/screenshots/trophies-psn.png" width="800" alt="Trophies from the console and the account" /></p>

- **Safe to use.** PS Export Bridge only reads, the way the PlayStation App does. Nothing about the console goes to Sony, and
  the console's own block of the PlayStation Network stays as it is.
- **Signing in** takes an NPSSO, the sign-in cookie of your account. With the PS Export Bridge integration and Home Assistant's
  own PlayStation Network integration, the sign-in is taken over by itself.
- **A console that cannot reach Sony** (normal with PlayStation Network blocked) lets Home Assistant ask: the PS Export Bridge
  integration relays the payload's requests. The combining stays on the console.
- You tick the games that go to Home Assistant on the web page. That one list holds for both ways.

## 🖥️ The web page

`http://<console-ip>:9161` shows everything live and holds every setting: the way to Home Assistant, what is sent,
which measurements run, the trophy account and the games. It follows the browser's language (19 languages).

**[▶ Try the live demo](https://corgan2222.github.io/ps-export-bridge/demo/)**: the real page with saved values, running in
your browser. It walks through a few games by itself; nothing is sent anywhere.

The top of the page takes the running game's art:

<table>
  <tr>
    <td><img src="./docs/screenshots/hogwarts-legacy-overview.png" alt="Hogwarts Legacy running" /></td>
    <td><img src="./docs/screenshots/god-of-war-ragnarok-overview.png" alt="God of War Ragnarök running" /></td>
  </tr>
  <tr>
    <td><img src="./docs/screenshots/saros-overview.png" alt="Saros running" /></td>
    <td><img src="./docs/screenshots/yotei-overview.png" alt="Ghost of Yōtei running" /></td>
  </tr>
</table>

Below it, the temperatures with every sensor and the CPU with its cores and power rails:

<p align="center"><img src="./docs/screenshots/temperatures-cpu.png" width="900" alt="Temperatures and CPU" /></p>

The trophies of every game the console knows:

<p align="center"><img src="./docs/screenshots/trophies.png" width="900" alt="Trophies per game" /></p>

The settings sit on the same page: what Home Assistant gets, and which measurements run.

<p align="center"><img src="./docs/screenshots/what-home-assistant-gets.png" width="800" alt="What Home Assistant gets, and the measurements" /></p>

<details>
<summary><b>📜 The whole page, top to bottom</b></summary>
<p align="center"><img src="./docs/screenshots/page-overview.png" width="900" alt="The whole page" /></p>
</details>

`node tools/preview.mjs` shows the page with made-up values, without a
console; `node tools/make-demo.mjs` builds the demo under `docs/demo`.

## 📈 Prometheus and Grafana

Home Assistant is one way to use the measurements. The other needs no Home Assistant at all: PS Export Bridge serves
everything it measures at `http://<console-ip>:9161/metrics`, in the text format Prometheus reads.

```
ps5_temperature_celsius{sensor="cpu"} 63
ps5_power_watts 167.6
ps5_cpu_usage_ratio{core="0"} 0.31
ps5_filesystem_free_bytes{mountpoint="/user",fstype="bfs"} 326214287360
ps5_play_total_seconds{title_id="PPSA38500",game="Grand Theft Auto VI"} 65051
ps5_trophies_earned{set="NPWR51746_00",game="Ghost of Yōtei",grade="gold"} 2
```

That is some sixty metrics: temperatures per sensor, power per rail, load and clock per core, fan, frame rate, file
systems, memory, every process, play time per game, and the trophies with the date each was earned.

### A ready dashboard

`tools/monitoring/` holds Prometheus and Grafana for Docker, with a PS5 dashboard set up.

1. Copy `tools/monitoring/prometheus/targets.example.json` to `targets.json` next to it and put the console's
   address in it.
2. With a password set for the web page, uncomment `basic_auth` in `prometheus/prometheus.yml` and enter it.
3. In `tools/monitoring` run `docker compose up -d`.
4. Open `http://localhost:3000`. The dashboard "PS5" is the home page.

Prometheus scrapes the console and keeps 90 days. A console that is off shows as a gap.

<p align="center"><img src="./docs/screenshots/grafana-console.png" width="900" alt="Grafana: the console's measurements" /></p>

Play time per game, with sessions and the last day played:

<p align="center"><img src="./docs/screenshots/grafana-play-time.png" width="900" alt="Grafana: play time" /></p>

Trophies: progress per game, the grades and every earned trophy with its date:

<p align="center"><img src="./docs/screenshots/grafana-trophies.png" width="900" alt="Grafana: trophies" /></p>

**Your own Grafana:** add the console to your Prometheus as a target (`<console-ip>:9161`, path `/metrics`) and
import `tools/monitoring/grafana/dashboards/ps5.json` under *Dashboards → New → Import*. The dashboard has a choice of
the data source at the top.

## 📦 What Home Assistant gets

| Entity | Type |
|---|---|
| Temperature, CPU and SoC temperatures, Power, GPU power, Fan, CPU load, CPU and GPU clock, Frame rate | sensor |
| Game, Game title ID, Game running | sensor, binary_sensor |
| Playing for, Played today, Played in total | sensor |
| Trophy progress of the running game, Last trophy with its icon, Trophy history 1 to 10 | sensor, image |
| One per chosen game (`image.<prefix>_game_<title id>`): icon, play time, trophy progress, the trophy list | image |
| PlayStation Network account: level, trophies, PS Plus, online, friends online, unread chats | sensor |
| Game art of the running game, Latest screenshot | image |
| Free space on the internal, extended and USB storage, Uptime, IP address | sensor |
| Game to start, Start game, Start <payload>, Rest mode, Power off | select, button |
| Notification on the TV | notify |
| Trophy, Download, Game started or stopped, Storage job, PlayStation Network | event |

With **Extended values** on: also a sensor per SoC temperature sensor, CPU core and power rail. A value the console
does not report shows as *Unknown*, never as 0. While the console rests, the device is unavailable and comes back
after waking.

<details>
<summary><b>🔔 A notification on the TV</b></summary>

```yaml
action: notify.send_message
target:
  entity_id: notify.ps5_notify
data:
  message: "🔔 Someone is at the door"
```

For a title or a picture of your own over MQTT, publish JSON to `ps5/<id>/command/notify`:
`{"title": "Front door", "message": "…", "image": "http://…"}`. The picture is made square (its middle, or with
`"image_fit": "contain"` the whole picture). Messages are limited to 256 bytes and one every 2 seconds.
</details>

<details>
<summary><b>⚡ Live events</b></summary>

| Entity | `event_type` | Other attributes |
|---|---|---|
| Trophy | `bronze`, `silver`, `gold`, `platinum` | `trophy`, `trophy_id`, `trophy_set`, `title_id`, `game` |
| Download | `installed`, `ready`, `addon_ready`, `update_added`, `other` | `title_id`, `message` |
| Game started or stopped | `started`, `stopped` | `title_id`, `game` |
| Storage job | `completed`, `failed`, `cancelled` | `operation`, `title_id`, `destination`, `error` |
| PlayStation Network | `friend_online`, `message` | `online_id`, `game`, or `chat` |

Trophies and downloads come from the console's own notification list, read from a copy every 2 seconds; the payload
never writes or locks it. Nothing fires for what happened before the payload started, or while the console rests.
</details>

<details>
<summary><b>🌙 Rest mode, power off and waking</b></summary>

- **Rest mode** puts the console in rest mode, as its power menu does.
- **Power off** turns the console off. **This ends the jailbreak** until you start the exploit again.
- Both show a notification first and run at most once per 10 seconds. Switch them off on the web page if you do not
  want them in Home Assistant.
- **Waking** needs the PS Export Bridge integration: it pairs with the console as a Remote Play device (a PIN from the
  console's settings) and wakes it over the network. PS Export Bridge itself sleeps in rest mode, like every payload.
</details>

<details>
<summary><b>🚀 Payloads and starting a game</b></summary>

PS Export Bridge reads the boot chain of ps5-autoloader and shows for each payload whether it runs. **Start &lt;payload&gt;**
sends its ELF to the ELF loader on port 9021, only when it does not run. etaHEN and kstuff get no button: sending
them again can hang the console.

**Starting a game**: choose a title in **Game to start** and press **Start game**. The list is ShadowMountPlus'
titles, homebrew included. While a game runs nothing starts, so no unsaved progress is lost.
</details>

## 📥 Installing

1. Load `ps5-export-bridge.elf` with your ELF loader or [Payload Manager NG](https://github.com/corgan2222/ps5-payload-manager),
   or put it in your autoloader's list.
2. Open `http://<console-ip>:9161` and choose your way into Home Assistant.

The settings live in `/data/ps-export-bridge/` on the console. PS Export Bridge uses port 9161 (web page), 9162 (screenshots and videos,
with a token) and 9160 (a local API, on the console only).

## 🔒 Security

- **Your home network only.** Nothing is encrypted on ports 9161 and 9162, as is usual inside a home network. Keep
  them and the broker off the internet.
- **A web page password** is optional (set on the page). Without one, anyone on your network can open the page and
  change its settings.
- **Pairing** hands the integration a token with a six-digit code that works once, for five minutes, and closes after
  three wrong guesses. Screenshots and videos are served with that token only.
- **Passwords and the NPSSO** stay on the console (`/data/ps-export-bridge/`, readable by its owner only). No request returns
  them.
- **Commands** are checked (length, UTF-8), take only what a button sends, and are rate limited.

## 🧰 For developers

<details>
<summary><b>MQTT topics</b></summary>

For a console with id `<id>` (its MAC address without colons):

| Topic | |
|---|---|
| `ps5/<id>/availability` | `online` / `offline`, retained; `offline` is also the last will |
| `ps5/<id>/state` | one JSON object with every value: every 10 s in a game (`interval`), every 60 s without one (`interval_idle`) |
| `ps5/<id>/details` | the extended values, retained |
| `ps5/<id>/command/notify` | `{"title": ..., "message": ...}` or plain text |
| `ps5/<id>/command/rest`, `/power_off`, `/start_game`, `/start/payload_<name>` | `PRESS` |
| `ps5/<id>/command/game_select` | an option of the select, `Name (TITLEID)` |
| `ps5/<id>/event/trophy`, `/download`, `/game`, `/storage`, `/psn` | `{"event_type": ..., ...}`, not retained |
| `ps5/<id>/game/<key>`, `.../icon` | a game's details and its icon, retained |
| `ps5/<id>/trophy_games`, `/trophy_history/<n>`, `/game_trophies`, `/last_trophy`, `/trophy_icon` | the trophy data, retained |
| `ps5/<id>/game_art`, `/screenshot` | pictures as JPEG, retained |
| `ps5/<id>/payloads` | `{"payload_<name>": true/false/null, ...}`, retained |
| `homeassistant/<component>/ps5_<id>/<object>/config` | discovery, retained |
</details>

[docs/API.md](docs/API.md) describes the local API. Building:

```sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
make           # ps5-export-bridge.elf
make test      # host tests with AddressSanitizer and UBSan (no SDK needed)
```

Linters, as CI runs them:

```sh
cppcheck --enable=warning,portability,performance --inline-suppr --error-exitcode=1 --std=c11 \
  -D_DEFAULT_SOURCE -I src --suppressions-list=.cppcheck-suppressions -q src
ruff check tools/
node .github/scripts/check-web-script.mjs web/index.html   # node --check on the page's inline script
actionlint                                                 # the workflows under .github/workflows
```

CI runs on every push and pull request: the host tests (`make test HOST_CC=clang`), cppcheck on `src/`, ruff on
`tools/`, the script check and actionlint. The PS5 build itself is not in CI: it needs the PS5 payload SDK, which no
public image carries. Build the `.elf` locally; releases are drafted from the merged pull requests and the `.elf` is
attached by hand.

`node tools/readme-shots.mjs http://<console-ip>:9161 docs/screenshots page` takes the screenshots of this page in
demo mode. `tools/psn-demo/` is a test page that puts the PlayStation Network's data next to the console's.

## 🧪 Tested

On a PS5 (CFI-1216A, firmware 12.20) and a PS5 Pro (CFI-7121, firmware 13.60), with Home Assistant's Mosquitto
add-on and with the PS Export Bridge integration. Other firmware: likely, not verified.

## 🧩 The family

| Project | What it is |
|---|---|
| **PS Export Bridge** (this one) | The payload on the console, with its web page |
| [ha-ps-export-bridge](https://github.com/corgan2222/ha-ps-export-bridge) | The Home Assistant integration: no broker, media browser, media player, waking |
| [lovelace-ps-export-bridge-card](https://github.com/corgan2222/lovelace-ps-export-bridge-card) | The dashboard cards for both ways |

## 🙏 Thanks

- PS Export Bridge grew out of [ps5-homeassistant](https://github.com/Marice/ps5-homeassistant) by Marice, and its measurements
  are the collectors of [ps5-exporter](https://github.com/Marice/ps5-exporter) by the same author (both GPL-3.0).
- The rich notification follows the payload SDK's `notify` sample by LightningMods, and
  [phantomptr/ps5upload](https://github.com/phantomptr/ps5upload) for showing it in use.
- MQTT 3.1.1 is written from the OASIS specification.

## 📄 Licence

GPL-3.0-or-later. See [LICENSE](LICENSE).
