## 0.50.1

- GTA VI: the values stay when the game closes. Home Assistant and the web page keep the last values read, with
  `gta6_state` `saved`, instead of going empty; while the game loads they stay as well. The payload keeps them on the
  PS5 (`gta6_last.bin`), so a restart of the payload or the PS5 does not lose them either.

## 0.50.0

- GTA VI line by line: five new measurements, `gta6_lines_story`, `gta6_lines_tasks`, `gta6_lines_exploration`,
  `gta6_lines_activities` and `gta6_lines_discovery`, each off by default and only with `gta6` on. Each shows its group
  of the checklist in the GTA VI box on the web page: every line with its figure, a bar and the points it gives to
  the overall figure. Tasks, exploration and activities also send their 29 lines to Home Assistant as sensors
  `sensor.ps5_gta6_<line>` and as `gta6_<line>` in `/api/state` and on MQTT; switched off, the sensors are removed.
- The GTA VI box and each of its groups fold; the page remembers it in the browser.
- Without GTA VI on the PS5 the web page shows neither the GTA VI box nor its switches. `/api/state` and MQTT carry
  `gta6_installed`.
- The GTA VI sensors are named "GTA VI - <Name>", for example "GTA VI - Completion" and "GTA VI - Vehicles (of 200)".
  The twelve sensors of 0.49.0 change their names; their entity ids stay as they are.

## 0.49.0

- GTA VI completion: a new measurement `gta6`, off by default. While GTA VI (`PPSA38500` 01.002.001) runs, the payload
  reads the game's own 100 % checklist from its stat table once a minute, only reading, and sends the completion,
  story, robberies and fencing, activities and collecting, discovery, optional tasks, gang operations, vehicles,
  weapons, animals, play time and money earned. Home Assistant gets twelve sensors (`sensor.ps5_gta6_*`), the web
  page a box of its own, `/api/state` the `gta6_*` members and `/metrics` the `ps5_gta6_*` series. Another version of
  the game gives no values and says so.

## 0.48.2

- A copy of the payload loaded while an older one runs stops the older one first. Two copies shared one MQTT client and pushed each other off the broker.

## 0.48.1

- Texts on the web page, in the READMEs, in notifications and in error messages say PS5 instead of console.

## 0.48.0

- ps5-ha is now called PS Export Bridge. The payload file is `ps5-export-bridge.elf`: replace `ps5-ha.elf` with it in
  your loader or autoload list.
- The settings live in `/data/ps-export-bridge`. On the first start the payload copies them once from `/data/ps5-ha`,
  or from `/data/ps5-homeassistant` when that is all there is; the old folder stays as it is.
- The Home Assistant integration is now `ps_export_bridge` (repository `ha-ps-export-bridge`): remove `ha_ps5` and add
  PS Export Bridge. MQTT topics and the MQTT entities keep their names.
- The PS5 announces itself as `_ps-bridge._tcp` (mDNS), and the web API's headers are `X-PS-Export-Bridge` and
  `X-PS-Export-Bridge-Token`.
- The Grafana dashboard's uid is `ps-export-bridge`, the monitoring stack's compose project `ps-export-bridge-monitoring`.
- The process shows as `ps5-export-bridge.e` in the process list and in `/metrics` (process names keep 19 characters).
- Web page: the web page password has its own Save button and works with the ha_ps5 way chosen; before, it could only be saved with the MQTT form.
- Web page: the settings and the measurements follow the PS5's state until you change them; before, they showed the state of the first load.
- Web page: a hidden tab stops asking the PS5, and a slow answer is no longer followed by more requests; the PS5 serves the page on one thread.
- Web page: the language choice no longer blanks the page when the browser blocks local storage.
- Web page: the Home Assistant, PlayStation Network and trophy texts are translated into all 19 languages; before, about 150 of them stayed English. `make test` checks that every language has the same keys.
- Web page: a second click on a game while its trophies load no longer opens the row again; Connect no longer reads the PlayStation account twice; the progress bar keeps one timer.
- Web page, demo mode: the pairing step shows the placeholder address, the last error and events are blank, and a chosen way to Home Assistant stays.
- Monitoring stack: Prometheus and Grafana listen on 127.0.0.1 only; the Grafana admin password comes from `GRAFANA_ADMIN_PASSWORD`.
- `tools/make-demo.mjs` builds into a temporary folder and replaces `docs/demo` only after the check for private addresses and MACs passes.
- Grafana dashboard: the data source is a choice at the top, so the file imports into any Grafana.
- README: a guide to `/metrics`, Prometheus and the Grafana dashboard, with pictures.
- Web page, demo mode: `?demo=auto` walks through the installed games, one every 20 seconds, without a reload;
  `&rotate=<id>,<id>` names the games. The choice of game switches without a reload in that mode.
- `tools/make-demo.mjs` builds a static copy of the page with saved answers under `docs/demo`, for GitHub Pages.
- ps5-ha 0.47.4: a browser that reaches the web page under a public host name is refused (protection against DNS rebinding).
- ps5-ha: a new broker address without a password no longer sends the stored MQTT password to the new broker.
- ps5-ha: a request with a negative or malformed `Content-Length` is refused instead of overrunning the buffer.
- ps5-ha: commands from MQTT and from the web API run one after the other; shared state is guarded between the threads.
- ps5-ha: the MQTT connection is dropped and opened again when the broker stops answering pings.
- ps5-ha: mDNS no longer spins at full CPU when rest mode closes its socket; it opens a new one.
- ps5-ha: `/api/state` stays valid JSON with long game lists in the config.
- ps5-ha: game names with control characters no longer break `/api/games` and `/api/playtime`.
- ps5-ha: idle connections can no longer hold the media server's two slots for long.
- ps5-ha: today's play time is written to disk before it replaces the old file.
- ps5-ha: the CPU load of a core is no longer computed from an unset value when its idle thread is found late.
- PSN: presence and online friends are read again for accounts with more than ten friends.
- PSN: after a failed sign-in ps5-ha waits an hour before it tries again by itself, and the error stays on the page.
- PSN: a friend list that answered only in part no longer reports every friend as "came online" next time.
- PSN: an https relay is checked against the bundled certificate roots.

## cards 0.9.1 · integration ha_ps5 0.6.1

- ha_ps5: the running game's art, the trophy pictures and the game icons change when their address does; before,
  Home Assistant kept showing the first picture it had fetched.
- Compact cards: the game's name stays on one line; compact plus says "Extended" for the extended storage.

## cards 0.9.0

- Games table: a designed layout for narrow cards (one tile per game: icon and platform, trophy bar, grades next to
  the play time, latest trophy, sessions and last played). The trophy bar no longer sits indented.
- New card `ps5-compact-plus-card`: the compact row, and below it the three temperatures and the three drives as
  slim bars; `blocks` chooses between them.
- New card `ps5-header-card`: the page's header alone, the console and the account.
- Now playing: every part can be switched off (`parts` with `parts_mode`: title ID, the three play times, trophy
  progress, latest trophy, frame rate, its curve).
- In the "add card" dialog the tall cards are cut to a preview height.
- The dashboard's header shows ps5-ha's own mark.

## ps5-ha 0.47.3

- CPU load: the sampling thread no longer gives up for good when its symbol or memory is missing at the start; it
  tries again every 30 seconds. `/metrics` says why there is no figure (`# ps5-ha cpu_usage: …`).

## ps5-ha 0.47.2

- Web page: the folding boxes come back open or closed as left on the last visit (kept in the browser).

## ps5-ha 0.47.1

- Web page: "Connect to Home Assistant" and "What Home Assistant gets" fold like the trophy box; the comparison
  lists waking from rest mode as a point of ha_ps5.

## integration ha_ps5 0.6.0

- Pairing for waking in ha_ps5's options: type the PIN from the PS5's Link Device screen, ha_ps5 registers as a
  Remote Play device and keeps the wake credential. The registration is a small port of pyremoteplay's
  (GPL-3.0, as ps5-ha) to `cryptography`, checked byte for byte against it (`tests/test_remoteplay.py`).
- The NPSSO field is pre-filled from Home Assistant's PlayStation Network integration when it runs.
- The media player tells rest mode from off (`power_state`: `on`, `rest_mode`, `off`); it asks the console's DDP
  while ps5-ha does not answer.

## ps5-ha 0.47.0 · integration ha_ps5 0.5.1

- The account's presence, every five minutes while signed in: online or not, on which platform, the game Sony
  sees, friends, friends online and playing, chats with something unread. They are attributes of the account
  sensor in both ways (`online`, `online_platform`, `online_title_id`, `online_game`, `friends`, `friends_online`,
  `friends_playing`, `new_messages`, `presence_at`), next to `plus`.
- Event `psn` in both ways (`event.ps5_psn`, `event.ha_ps5_psn`): `friend_online` with the friend's online ID and
  game, `message` with the chat's name.
- ha_ps5: `media_player.ha_ps5_console` with the running game, its picture and the titles as sources. Off sends the
  console to rest mode; rest mode and off are told apart by the console's own DDP answer.
- ha_ps5: action `ha_ps5.start_game` with a name, a part of it or a title ID; through ps5-ha, or through Sony's
  cloud when ps5-ha does not answer.
- ha_ps5: waking. With a Remote Play credential in the options (decimal, or the 16-character RegistKey) over the
  LAN (DDP), else through Sony's cloud, which knows only consoles signed in to the PlayStation Network.

## ps5-ha 0.46.2 · integration ha_ps5 0.4.2

- A test switch for the relay: `POST /api/psn/block` with `{"seconds": n}` (at most 3600, 0 ends it) makes Sony
  count as out of reach, so every PlayStation Network request goes through Home Assistant. `/api/psn/status` counts
  the relayed requests (`relay_calls`, `relay_failed`) and shows the time left (`sony_blocked_s`).
- ha_ps5 offers its relay again every two minutes as intended; before, the timer's task did not start.

## ps5-ha 0.46.1 · integration ha_ps5 0.4.1

- The integration is called `ha_ps5` now (folder `custom_components/ha_ps5`, domain `ha_ps5`); an entry of the old
  `ps5_ha` is removed and added again. Its entities keep their names (`sensor.ha_ps5_…`).
- Home Assistant finds the console by itself: ps5-ha announces `_ha-ps5._tcp` over mDNS, and the PS5 shows up as
  discovered once ha_ps5 is installed.
- Pairing with a code instead of copying the token: ps5-ha's web page shows a six-digit code (five minutes, once,
  closed after three wrong guesses), Home Assistant trades it for the token (`POST /api/pair`). The token also
  serves as login when the web page has a password.
- When the console cannot reach Sony, ha_ps5 relays its PlayStation Network requests (`/api/ha_ps5/relay/…`, Sony's
  servers only, the console's token required). Signing in, reading and combining the trophies stay in ps5-ha, so
  MQTT and ha_ps5 get the same result.
- Download and storage events reach ha_ps5 as well (`event.ha_ps5_download`, `event.ha_ps5_storage`): ps5-ha keeps
  the last 32 events whether or not a broker is connected (`/api/ha/events`).
- ha_ps5 brings the dashboard cards along and loads them on every page; no resource to add by hand.
- The web page: "Connect to Home Assistant" with a choice between MQTT and ha_ps5 (config `link`: `mqtt`,
  `integration` or `both`; with `integration` ps5-ha leaves the broker alone and keeps its settings), the setup
  steps with the HACS and "Add integration" buttons and the pairing code, "What Home Assistant gets" with the
  measurements in three columns, and the trophy box saying which side asks Sony. The box with the token is gone.
- Power actions are on by default.

## ps5-ha 0.45.2 · integration 0.3.2 · cards 0.8.0

- Cards: every list in a card's editor (boxes, columns, games, platforms) has a mode, "show only the ticked ones" or
  "show all except the ticked ones" (`<list>_mode: only | except`). The editor offers the integration's device
  and games as well as MQTT's.
- The integration takes the sign-in of Home Assistant's PlayStation Network integration while that runs: it hands
  the NPSSO to ps5-ha, signs it in and turns on "Use the account", so ps5-ha combines console and account trophies
  for MQTT and the direct way alike. Only when ps5-ha has no NPSSO of its own. Should ps5-ha not take it, the
  integration signs in with it itself.
- The integration's game to start offers the same titles as MQTT's, homebrew included (`/api/ha/extras` now
  carries them, read even without a broker), and choosing one works: it sent `select_game` where ps5-ha expects
  `game_select`.
- The integration's icon and logo are the mark of ps5-ha's web page.

## ps5-ha 0.45.1 · integration 0.2.0

- The integration makes its own device "PS5" and names every entity with the prefix `ha_ps5` (`sensor.ha_ps5_temperature`
  where MQTT has `sensor.ps5_temperature`), so the direct way runs side by side with MQTT. With "direct" on it makes
  everything MQTT makes except the download and storage events: live values, game running, games with their trophy
  lists, game art, newest trophy and its icon, trophy progress (the last game while none runs), trophy history,
  trophy games, the account, the newest screenshot, buttons for rest mode, power off and start game, the game to
  start, notifications, and the game and trophy events. Names in attributes follow the prefix.
- A sensor `ha_ps5_captures` counts screenshots and videos, in both ways.
- Videos in the media browser get a picture of their own, taken from a few seconds into the video by Home
  Assistant's ffmpeg and kept in memory.
- The integration has its own icon (`brand/`).
- ps5-ha: `POST /api/command/<action>` carries the MQTT commands (notify, rest, power_off, game_select, start_game),
  `/api/ha/extras` the newest trophy, the running or last game's trophies, the trophy history and the chosen game.

## ps5-ha 0.44.1 · integration 0.1.0

- A Home Assistant integration, `homeassistant/custom_components/ps5_ha` (copy it to `custom_components`, restart,
  add "PS5 (ps5-ha)" with the console's address, port 9162 and the token from ps5-ha's web page):
  - The console's screenshots and videos in Home Assistant's media browser: console, screenshots or videos, game,
    files, newest first. Home Assistant passes each file through from the console, with seeking; nothing is copied.
  - Optional "direct": the integration asks ps5-ha itself instead of MQTT and makes the live values, "game
    running", the games with their trophy lists and the account, with the entity IDs MQTT uses.
  - The PlayStation Network account from ps5-ha, else from Home Assistant's PlayStation Network integration, else
    from an NPSSO entered in the integration's options, signed in with the same requests ps5-ha makes.
- ps5-ha serves the captures on port 9162 (list, files with Range, small pictures), only with its token, and
  `/api/ha/games` gives the games with the attributes MQTT sends.
- Two builds with 23 MB of static memory took the console down; the largest buffers are now made on the heap
  (12 MB in all), and the build stops above 21 MB.
- The account's sensor is no longer removed for a minute at every start of ps5-ha.

## ps5-ha 0.42.0

- The newest screenshot goes to Home Assistant as `image.ps5_screenshot`, shrunk to 1280 pixels wide, with the
  file's name, the game it is from (`title_id`, `game_entity`) and when it was taken. The picture stays there
  while the console is off. ps5-ha looks for a newer one once a minute, and not while a game runs: shrinking a
  picture needs memory for a moment, so a screenshot shows up after the game is closed.
- `/api/captures` lists what the console keeps below its captures folder: names, sizes and times.

## cards 0.7.2

- The filter for the trophies still to earn is an icon, a dashed trophy, with its meaning as the tooltip.

## cards 0.7.1

- The games table has one more filter at the end of its row, "Only trophies still to earn": a game opened then
  lists only the trophies that are missing, and says so when none is.

## cards 0.7.0

- Every card has "While the PS5 is off" in its editor (`off`). `keep`, the default, shows the last values and
  curves from before the console went off, with a note in the header saying from when. `hide` takes away what
  needs a running console. `shrink`, for the whole page and its boxes, puts one line in their place.
  Now playing, games and the trophy history stay in every case: they do not need the console.
- The editor names the columns of the games table correctly ("Latest trophy").

## ps5-ha 0.41.3 · cards 0.6.1

- A restart of ps5-ha no longer thins out the games in Home Assistant: with the account in use a game is sent
  only once the account's lists and the game's trophies are read again, at the latest after ten minutes. Before,
  every game went out at once without them and came back whole minutes later.
- Cards: play time reads in weeks and days ("6w 3d", "3d 18h"), the grade chips are narrower, and the trophy
  count stands inside its bar.

## cards 0.6.0

- The games table has filters: by platform, and by how far a game is (100%, started, not started, played).
- Its columns can be chosen in the editor (`columns`), and the platform column has a heading that sorts.
- The trophies by grade show as coloured chips, full ones lit; play time has a bar next to the number.
- "PSPC" never shows as a platform, and a `platforms` filter also finds a game that is for several.

## ps5-ha 0.41.2 · cards 0.5.0

- Cards: one table "Games" in place of "Play time" and "Trophies": platform badges, columns that sort on a
  click, the latest trophy with its icon also for games only the account has, and a click on a game opens all
  its trophies. A config that names `playtime` or `trophies` shows the new table.
- Cards: the account in the header comes from ps5-ha's own sensor (`account: mqtt`, the default) or from Home
  Assistant's PlayStation Network integration (`account: integration` with `psn_device`), or not at all.
- A game only the account has gets a square picture with the whole icon in it, and `account_last_played`.

## ps5-ha 0.41.1

- The account's games stay in Home Assistant across a restart: nothing is removed while the account's lists are
  not read yet.

## ps5-ha 0.41.0

- Play time survives a power cut: the totals are written to the disk before the file takes its name, and at
  every start the console's log gives back titles and time the totals lack. A power cut had left the file empty.
- A game only the account has gets its picture from Sony's picture servers, loaded once, instead of a black
  placeholder. Its platform is the account's (PS4, PS3) instead of "PS5".
- The bar "Sending to Home Assistant" shows after a save and follows the games going out. Before, it asked once,
  too early, and never showed.
- The network's side of up to 80 sets is kept, read one set every five seconds.

## ps5-ha 0.40.2

- The bar with "Save and send to Home Assistant" always shows above the account's table. Without open ticks its
  button reads "Send to Home Assistant now" and sends the ticked games again.

## ps5-ha 0.40.1

- Ticks in the account's table wait for "Save and send to Home Assistant": a bar shows how many changed, saves
  them at once and sends the ticked games right away, or discards them. Before, every single tick was saved and
  made ps5-ha connect to the broker again.

## ps5-ha 0.40.0

- One entity per game again: with the account in use, every trophy of a game rides along as the attribute
  `trophy_list` of its game entity (`earned`, `total`, `set`, `icon_base`, `trophies`). The separate sensors of
  0.38 are removed from Home Assistant. A game only the account has gets the list from the network alone.
- The account is a sensor, `sensor.ps5_psn_account`: the trophy level as its state; the name, picture, PS Plus,
  trophy counts and the number of sets and played games as attributes.
- A set's trophies are read from the network once, again when the account earned a trophy in it, and else once
  a day for the rarity, instead of every hour. Home Assistant gets a game again only when something changed.
- The web page shows how far the games are on their way to Home Assistant (`/api/psn/progress`).

## ps5-ha 0.39.0

- The account box is called "Combine trophies from jailbreak and PSN", is open by default and starts with what
  goes to Sony and what does not. A switch, "Use the account" (`psn` in the config), puts it in use: its table
  then decides which games go to Home Assistant, also games only the account has, and the Trophies table goes.
  With the switch off, or without "Trophies" in the MQTT settings, everything is as before.
- The table sorts by its columns, shows the platform and the last trophy, and ticks games one by one or in
  groups: the last 20 played, all PS5, all PS4, over 50%, none. The account's name, picture and counts stand
  next to the sign-in.
- The Play time box is gone: a game's play time stands in the tables and goes to Home Assistant with the game.
- Games and trophies are asked for in English, whatever the account's language is. Game titles from the account
  lose their trade mark signs like the console's.

## ps5-ha 0.38.0

- Experimental: each game sent to Home Assistant gets a second entity, `sensor.ps5_game_<id>_trophies`. Its state
  is the number of earned trophies; its attributes carry every trophy of the set: id, grade, name, description,
  whether and when it was earned, and, once the account's side is read, how many players have it (`rate`) and its
  icon (`icon_base` plus `icon`, an address Home Assistant can load). A trophy counts as earned when the console
  or the account has it.
- The sensors are off at every start. `POST /api/psn/trophy-lists/on` (from the page itself) switches them on
  until ps5-ha ends, `.../off` switches them off. The network's side of up to 32 sets is read in the background,
  one set every twenty seconds, each once an hour.

## ps5-ha 0.37.0

- The PlayStation Network box has one table for every game: one column for the trophies and one for the play
  time, where the console and the account differ the one that is ahead counts. Played games without a trophy set
  are rows of the same table. The marks for trophies that are not synced are gone.
- A played game joins its row by name only while Sony has not said which trophy set its title has.

## ps5-ha 0.36.0

- The PlayStation Network box shows every game of the console and the account: a bar for each side, which one is
  ahead, the play time here and on the account, filters by state and platform. A click on a game opens all its
  trophies from both sides, with the day each was earned where, how many players have it, and a mark on trophies
  that are not synced yet. Played games without a trophy set follow in a list of their own.
- A played game finds its trophy set through Sony, which names the set of a title, instead of through the name:
  a game the console no longer has, or one Sony names in another language, joins its row all the same.
- `/api/psn/trophies/<set>` answers a set's trophies as the network has them.

## ps5-ha 0.35.0

- Home Assistant gets the account's side of each game: the game entities carry `psn_progress`, `psn_earned` and
  `psn_trophies` (the trophy set on the account, add-on groups included) and `account_played_hours` and
  `account_sessions` (the play time on every console). A game the account does not know has none of them.
- While an NPSSO is kept, ps5-ha reads the account's two lists once an hour by itself, the first time half a
  minute after it starts. "Forget" ends that. The box on the web page says so next to the addresses.

## ps5-ha 0.34.0

- The PlayStation Network box lists the console's games and the account's side by side, one row per trophy set:
  what each side has earned, which one is ahead, and the play time here and on the account. A game that is gone
  from the console still has its row, and played games without a trophy set follow. "PS5 only" limits the list.
- `/api/psn/games` (and `/api/psn/games/PS5`) answers the same as JSON. ps5-ha joins the two sides by the trophy
  set, and play time by the title ID, one of the same game's other title IDs, or the name. Sony's lists are read
  when the page asks, at most every ten minutes. Nothing goes to Home Assistant yet.

## ps5-ha 0.33.1

- "Connect" no longer reports "could not save" although the NPSSO was saved: the check after saving failed on the
  console while the file was there. ps5-ha now goes by the result of the write itself.

## ps5-ha 0.33.0

- ps5-ha reads nanoDNS' configuration (`/data/nanodns/nanodns.ini`), read only. The reachability test names the
  rule that blocks a server's name, and ps5-ha's own name lookup uses the first of nanoDNS' upstream servers that
  answers DNS over HTTPS (1.1.1.1 when there is none). nanoDNS' block stays as it is for the console.

## ps5-ha 0.32.1

- The PlayStation Network box has two steps instead of four: the reachability test, and one button that keeps the
  NPSSO, signs in and reads the account, saying which of the three failed. The address for the NPSSO is a link.
- The box shows every address ps5-ha asks: the full addresses in the test, and a list of what a connection calls.

## ps5-ha 0.32.0

- Experimental: the PlayStation Network account from the console. A box on the web page leads through four steps:
  test whether Sony's servers are reachable, enter the NPSSO, sign in, read the account (trophy level, counts,
  number of trophy sets and played games). Nothing goes to Home Assistant yet.
- ps5-ha resolves Sony's names itself (DNS over HTTPS), because consoles often block them; certificates are checked.
- The requests are built from the account's tokens alone (`src/psn_proto.c`); a test keeps the console's model,
  firmware, id and addresses and the payload's name out of them. The NPSSO is kept in `/data/ps5-ha/psn.json`
  (mode 0600) and is never sent back to the page.

## ps5-ha 0.31.0

- Experimental: `GET /api/psn/reach` on the web port asks three HTTPS addresses once (Sony's sign-in server, the
  trophy server, GitHub as a control) and says how far each request got. `/api/psn/reach/<IPv4>` asks the trophy
  server at that address as well, past the console's own name lookup. No sign-in, no account data.
- The payload carries curl with mbedTLS and Mozilla's CA roots for this (`third_party/cacert`); the ELF grows from
  1.5 to 3.1 MB.

## ps5-ha 0.30.0

- `GET /api/trophies/<set>` on the web port: every trophy of a set with grade, state, the time earned and its names.
- Games carry `platform` (`PS5` or `PS4`) in Home Assistant and in the page's API: by the title ID; a game with a
  trophy set and no title ID counts as PS5.

## homeassistant/ 0.4.0

- `platforms` in the editors of the cards that show games: only PS5, only PS4, or both.

## tools/psn-demo, second round

- A set's trophies come from both sides, joined by the trophy's id: each says whether it is earned on the console,
  on the network, or on both. A set the account never synced shows the console's list alone.
- `platform` is a field of every game; the page filters by it, and `"platforms": ["PS5"]` in `config.json` limits
  what is taken over.
- The network's title IDs end in `_00`; play time also joins by the game's name.

## tools/psn-demo

- A test page that joins PlayStation Network data (psn-api) and the console's data by trophy set: trophy progress on
  both sides, what is not synced yet, play time on the console and on the account, a set's trophies with rarity.

## homeassistant/ 0.3.0

- `custom:ps5-compact-card`: the running game in one row with gauges for frame rate, GPU power, CPU load and power.
- Every box of the dashboard card is a card of its own as well: live, temperatures, CPU, storage, play time, trophies.
- Storage shows how full a drive is, from the attribute `total` of ps5-ha 0.29.0.
- Dates follow the date format of the Home Assistant profile.
- Narrow screens: nothing runs over; tables become stacked rows.

## ps5-ha 0.29.0

- The three free space sensors carry the drive's size in GB as the attribute `total` (`size_space`, `size_ext`,
  `size_usb` in the state message); null while the drive is not there.

## homeassistant/ 0.2.0

- `custom:ps5-dashboard-card`: the whole page in one card, laid out like the web page, for a panel view. Optional
  PlayStation Network account in the header.
- With extended values on, the dashboard card adds the CPU cores, the power rails and the SoC sensors.
- Every card has a visual editor with a device choice; `prefix` stays as the fallback.
- Now playing: `idle: hide` hides the card while no game runs, `fps_minutes` sets the length of the curve.
- Trophy lights blueprint: no `flash` (Philips Hue dropped the colour with it), one second by default.

## homeassistant/ 0.1.0

The payload is unchanged; these files are for Home Assistant.

- `ps5-cards.js`: three dashboard cards without other dependencies. Now playing (art, play time, trophy progress, latest
  trophy, frame rate curve; the last game while none runs), trophy history and games.
- `dashboard.json`: a dashboard with these cards and a second view with built-in cards only.
- Four automation blueprints: notification on the TV with a camera picture, lights in the trophy's colour, a
  daily play time limit, starting payloads when ps5-ha comes up.
- The README lists the game and trophy history entities in the entity table.

## ps5-ha 0.28.0

- Demo mode for any game: `?demo=<title ID or trophy set>` (`gta6` and `yotei` stay as short names); in demo mode a
  choice next to the language switches between the installed games (`/api/games`). The demo shows only the chosen
  game's trophies, none when it has no trophy data.
- PS4 titles find their trophy set in the app's own `npbind.dat` as well.
- `node tools/readme-shots.mjs <page> <folder> games` takes the Now playing box of every installed game, without the
  demo badge.

## ps5-ha 0.27.2

- Demo mode also with Ghost of Yōtei (`?demo=yotei`); a game that is not installed shows its trophy set's icon as
  art. The play time list shows the cleaned game names.
- `docs/screenshots/`: screenshots of the web page in demo mode, wide and narrow; `node tools/readme-shots.mjs
  http://<console-ip>:9161 docs/screenshots [narrow]` takes them again.

## ps5-ha 0.27.1

- The measurement choice moved into the MQTT broker box, below the connection settings: settings in one box, data in
  the others. It folds with the box.

## ps5-ha 0.27.0

- Game icons in the "Play time" and "Trophies" tables (`/api/game-icon/<title ID or trophy set>`), an icon for the
  "Play time" box, and the newest trophy's icon next to its name.
- Trophy names follow the page's language: German on a German page, English otherwise.
- The trophy table is sorted by progress at first, the play time table by time played.

## ps5-ha 0.26.1

- The measurement groups are called "More values" and "Hardware controller and drivers"; all of them have run on
  a console, so the warnings and the question before switching the driver readings on are gone.

## ps5-ha 0.26.0

- Every game can be unticked on the web page, the preselected ones too (trophy games of the last six months and
  played games sent with their trophies). Unticked preselected games are kept in `games_off`; ticking one again
  works from either table.
- Words in capitals of up to three letters stay as they are (EA Sports UFC 6), as abbreviations; short words that
  are none (CUT, THE, OF, ...) are listed and change (Director's Cut).

## ps5-ha 0.25.1

- Game entities are named "Game <game>" (Home Assistant shows "PS5 Game <game>"). Game names lose the trade mark,
  registered and copyright signs and a trophy set's own suffix, and a word in capitals gets one capital (DAYS GONE
  -> Days Gone); words in small or mixed letters (God of War) and roman numerals (VI) stay.
- The device in Home Assistant links to the web page ("Visit", `configuration_url`).

## ps5-ha 0.24.0

- Homebrew is left out of the play time (web page, `/metrics`, Home Assistant): a title counts as a game when it
  has a trophy set or PSN binding on the console.
- Played games get their Home Assistant entity when ticked in the "Play time" table, as trophy games do in the
  "Trophies" table; games sent with their trophies show a fixed tick there.
- A game's name from its app metadata is German or English, no longer the first language listed.

## ps5-ha 0.23.0

- Play time per game, all time: ps5-ha counts it while a game runs, and its first start takes the sessions the
  console still keeps in its own log (about two months). On the web page (a "Play time" table and "In total" in
  Now playing), in `/api/playtime`, in `/metrics` (`ps5_play_total_seconds`, `ps5_play_sessions_total`,
  `ps5_play_last_timestamp_seconds`) and as the sensor "Played in total" for the running game.
- Home Assistant gets a game entity per game, `image.ps5_game_<title id>`, with its icon and both its trophies and
  its play time as attributes. It replaces the trophy images `image.ps5_trophies_<set>`, which are removed.
- The Now playing box is wider.

## ps5-ha 0.22.0

- The web page in 19 languages: English, German, Spanish, French, Italian, Portuguese, Dutch, Polish, Romanian,
  Hungarian, Russian, Ukrainian, Turkish, Japanese, Korean, Chinese (simplified and traditional), Thai, Arabic and
  Persian, right to left for the last two. The browser's language picks one; the selector keeps a choice.
- `tools/monitoring/`: Prometheus and Grafana in Docker with a dashboard for `/metrics` (console values and every
  game's trophies).

## ps5-ha 0.21.0

- `/metrics` carries the trophies of every game (`ps5_trophy_progress_ratio`, `ps5_trophies`, `ps5_trophies_earned`,
  `ps5_trophy_set_changed_timestamp_seconds`), every earned trophy as history
  (`ps5_trophy_earned_timestamp_seconds{game, trophy, grade}`) and the play time (`ps5_play_today_seconds`,
  `ps5_play_run_seconds`).

## ps5-ha 0.20.0

- The web page in German and English: the device's language by default, a selector at the top (kept in the
  browser).
- An optional password for the web page (`web_password`): set, every request on port 9161 needs it (HTTP Basic,
  any user name), `/metrics` too. Empty leaves the page open, as before.

## ps5-ha 0.19.0

- A switch "Trophies" (`"trophies"`, on by default): off, ps5-ha sends no trophy data and removes the trophy
  entities from Home Assistant (progress, last trophy and its icon, trophy games, history); the trophy event stays.
- Demo mode (`?demo=gta6`) shows made-up console, network and broker details, for screenshots, and saves nothing.

## ps5-ha 0.18.0

- Now playing on the web page: play time (this run, today), trophy progress with a ring and the count per grade,
  and the running game's latest trophy with its icon. `?demo=gta6` shows it with GTA VI's real trophy data and
  made-up play time.
- Trophy progress keeps its last value when the game ends or the console is off (`running`: false), and carries
  the game's name and its latest trophy (`last_trophy`, `last_description`, `last_grade`).
- `GET /api/trophy-icon/<set>/<id>` serves a trophy's icon.

## ps5-ha 0.17.2

- The notification picture fills the icon by default (its middle square); `"image_fit": "contain"` keeps the
  whole picture with a border.

## ps5-ha 0.17.1

- The notification picture is made square (the console shows the icon square and stretched otherwise): the whole
  picture with a black border, or with `"image_fit": "cover"` its middle square.

## ps5-ha 0.17.0

- A picture in a notification: `"image": "http://..."` in the JSON on `ps5/<id>/command/notify`. ps5-ha fetches
  it (PNG or JPEG, up to 2 MB, http only), stores it as a PNG of at most 512 pixels and shows it as the
  notification's icon; when that fails, Home Assistant's icon.

## ps5-ha 0.16.2

- Notifications from Home Assistant work again: the notify entity sent a template with `title`, which an MQTT
  notify entity does not have, so every message failed. The message goes as plain text now; a title comes with
  JSON through `mqtt.publish` (README).

## ps5-ha 0.16.1

- Trophies box: the tick column comes first.

## ps5-ha 0.16.0

- Trophy games in Home Assistant, independent of the console being on: an image per chosen game
  (`image.ps5_trophies_<set>`, its icon from the trophy set, progress and last trophy as attributes) and ten
  history slots (`image.ps5_trophy_history_1` ... `_10`, the newest earned trophies with their icons). All retained,
  without availability. The sensor "Trophy games" lists the chosen games with their entities.
- Chosen are the games changed in the last six months and those ticked in the Trophies box (`trophy_games`).
- The game art no longer carries the trophy list.
- Web page: icons on the boxes, sortable columns in Trophies and Processes, the MQTT box folds once connected.

## ps5-ha 0.15.3

- Trophies box: progress and counts do not wrap in a narrow window.

## ps5-ha 0.15.2

- Trophies come from the user in front of the console, not from whichever user changed a set last.
- The trophy list says `platinum_earned`; `platinum` alone was also the platinum count.

## ps5-ha 0.15.1

- Trophies earned in older progress files (flag 0x01 instead of 0x11) count as earned.

## ps5-ha 0.15.0

- Web page: the running game's trophy progress under Now playing, and a Trophies box with every game that has
  trophy progress on the console (name, progress, earned per grade, last trophy).
- The games whose progress changed in the last six months go to Home Assistant as the attribute `games` of the
  game art image (`ps5/<id>/trophy_games`). `GET /api/trophy-games` lists them all.

## ps5-ha 0.14.0

- Trophy progress of the running game: percent by trophy points, earned and total per grade, the newest earned,
  read from the console's TRPTITLE.DAT (read only; layout after github.com/kauansilvalopes/trophy).
  `GET /api/game-trophies/<TITLE ID>` on port 9161 shows any game's.

## ps5-ha 0.13.0

- "Playing for" starts when the game's process did, also when ps5-ha started later; today's total is at least that.
- Last trophy: earned trophies of the set by grade (`earned_bronze` ... `earned_total`) and how many it has
  (`trophies`, counted in `TROPHY.UCP`).

## ps5-ha 0.12.1

- Play time in minutes: Home Assistant showed the seconds as they were.

## ps5-ha 0.12.0

- Play time: "Playing for" (the running game without a break) and "Played today" (that game today in total), on
  the web page and as sensors. Counted every 5 seconds whether or not the broker is connected; today's totals
  survive a restart in `playtime.txt`.

## ps5-ha 0.11.0

- Last trophy: a sensor with the newest trophy (grade, description, game, progress, when) and an image with its
  icon, read from the trophy set's `TROPHY.UCP`. `GET /api/last-trophy` and `/api/last-trophy/icon` on port 9161
  show both.
- The trophy event also carries `description`, `trophy_set_name` and `progress`.

## ps5-ha 0.10.0

- The config folder is `/data/ps5-ha`; the first start copies the files of `/data/ps5-homeassistant` there and
  leaves the old folder as it is.
- The web page shows the version at the top.
- `POST /api/simulate/trophy` on port 9161 (header `X-PS5-HA: 1`) sends a made-up gold trophy event, to try
  automations.

## ps5-ha 0.9.0

- Discovery names ps5-ha as its origin, with a link to github.com/corgan2222/ps5-ha.
- The local API answers with the service name "ps5-ha"; the version marker in the ELF is gone.

## ps5-ha 0.8.1

- The console's notifications say "ps5-ha" instead of "ps5-homeassistant".

## ps5-ha 0.8.0

- Device name in Home Assistant as a field on the web page (`device_name`, default `PS5`). Entity IDs stay as they
  are; Home Assistant shows the new name in front of the entity names.

## ps5-ha 0.7.0

- Dynamic publish rate: every 10 seconds while a game runs (`interval`), every 60 seconds without one
  (`interval_idle`, 5-600), two sliders on the web page. A game starting or stopping is sent within 5 seconds.
- Web page: own footer; the ps5-exporter warning above the measurements is gone.

## ps5-ha 0.6.0

- No beep before notifications and power actions, no Beep and Blink buttons, no Light colour select. Home
  Assistant gets empty configs for them, so they disappear there too.
- No network traffic entities: the console keeps no byte counters per interface. The two basic sensors and the
  per-interface extended ones are removed the same way.
- Game art: every change is sent. Without a game, or for a game without art, a dark placeholder replaces the last
  picture; the image entity no longer turns unavailable.
- `GET /api/game-art-mqtt/<TITLE ID>` on port 9161 serves the picture as MQTT sends it.
- A broker that does not answer gives up after 5 seconds instead of about 75.

## ps5-ha 0.5.0

- MQTT detail: basic (default) or extended, as a switch on the web page (`"detail"` in the config). Basic adds the
  CPU temperature, the hottest and average SoC temperature and the CPU clock; extended also sends every SoC
  sensor, CPU core and power rail, direct memory, swap and the process count.
- Game art as an MQTT image: the running game's picture, shrunk to 480 pixels wide (stb_image, public domain).
- Discovery sets `default_entity_id`; Home Assistant ignores `object_id` since 2026.4.
- The web page asks the Dark Reader extension to leave it alone (`darkreader-lock`).

## ps5-ha 0.4.0

- The ps5-exporter collectors run inside the payload (`src/collect/`, `src/collect.c`); ps5-exporter is no longer needed.
- Web interface on port 9161: live values, all metrics, MQTT broker editor; `/metrics` in Prometheus format.
- The "ps5-exporter" health entity is named "Metrics".

# Changelog

All notable changes to this project are documented here. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.0.0/), and this project adheres to
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [v0.3.0] - 2026-10-23

### Added
- Live events: four event entities for automations. Trophy (`bronze`, `silver`, `gold`, `platinum`) and Download
  (`installed`, `ready`, `addon_ready`, `update_added`, `other`) come from the console's notification list, read from
  a copy every 2 seconds and never locked or written. Game started or stopped comes from ps5-exporter. Storage job
  (`completed`, `failed`, `cancelled`) comes from ShadowMountPlus' copy, move, unpack and delete jobs. Nothing fires
  for what happened before the payload started, or for events older than 10 minutes after a lost connection.
- A trophy event also names the game that runs (`title_id`, `game`), from ps5-exporter's last reading.
- Free space of the extended storage (`/mnt/ext1`) and the first USB drive (`/mnt/usb0`).
- A diagnostic sensor per payload in ps5-autoloader's boot chain, and a Start button for each payload that is not
  running (not for etaHEN, kstuff or ps5-homeassistant itself).
- Start a game from Home Assistant: a select with every title ShadowMountPlus lists, and a Start game button. It
  refuses while a game runs.
- `GET /status` on the local API has an `events` field: empty, or why the live events are not read.

### Changed
- The payload bundles SQLite 3.46.1 (public domain) to read the notification list. The ELF grows from 168 KB to
  about 1.07 MB.

## [v0.2.1] - 2026-10-19

### Changed
- The process is named `ps5-hass.elf` (a process name has at most 19 characters). Started through an ELF loader's
  port it showed as `payload.elf` in process lists such as pldmgr's and PayLoader's.

## [v0.2.0] - 2026-10-19

### Added
- Rest mode and Power off buttons, off by default: switched on with `power_actions` in the config. Each shows a
  notification first, marks the device offline, and uses the system's own services.
  Only `PRESS` counts, at most one per 10 seconds.
- IP address sensor (diagnostic) that keeps its last value while the console sleeps.

### Fixed
- After waking from rest mode the device could stay unavailable in Home Assistant: a late `offline` (the broker's last
  will for the broken connection) now gets undone, because the payload publishes `online` with every state.

## [v0.1.0] - 2026-10-18

### Added
- MQTT 3.1.1 client (QoS 0, last will, keepalive), reconnecting with backoff and after rest mode.
- Home Assistant discovery: a "PS5" device with temperature, power, GPU power, fan, CPU load, GPU clock, frame rate,
  game, uptime and free space from ps5-exporter, and whether ps5-exporter answers.
- A notification on the TV from Home Assistant: a beep, then the title, the message and Home Assistant's icon.
- Local API on 127.0.0.1:9160 for the broker settings.
- A version marker in the ELF file (`PS5HA_VER:0.1.0`).
