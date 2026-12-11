# Local API

`http://127.0.0.1:9160`, on the PS5 only (the development build also on the network). Bodies and answers are
JSON.

| Request | Body | Answer |
| --- | --- | --- |
| `GET /status` | | `{"service":"ps-export-bridge","version":"0.10.0","state":"connected","error":"","events":""}` |
| `GET /config` | | `{"host":"...","device_name":"PS5","port":1883,"username":"ps5","password_set":true,"interval":10,"interval_idle":60,"power_actions":false}` |
| `PUT /config` | any of `host`, `device_name`, `port`, `username`, `password`, `interval`, `interval_idle`, `power_actions` | the config as `GET /config` shows it, or `400` with `{"error":"..."}` |
| `POST /quit` | | stops the payload |

`state` is one of `not configured`, `connecting`, `connected`, `disconnected`. `error` says why a connection
failed, for example `the broker refused the username or password`. `events` is empty while the live events work;
otherwise it says why the notification database is not read, or what was skipped (for example an unknown trophy
grade).

## Config rules

| Field | Rule |
| --- | --- |
| `host` | a name or IPv4 address: letters, digits, dots and hyphens, up to 253 |
| `port` | 1-65535 (default 1883) |
| `username` | up to 64 bytes, no quotes or backslashes |
| `password` | up to 128 bytes, no quotes or backslashes; left out, the stored one stays |
| `device_name` | the device's name in Home Assistant, 1-64 bytes without quotes or backslashes (default `PS5`) |
| `interval` | 5-300 seconds between state messages while a game runs (default 10) |
| `interval_idle` | 5-600 seconds between state messages while none runs (default 60); a game starting or stopping is sent within 5 seconds |
| `power_actions` | `true` or `false` (default `false`): the Rest mode and Power off buttons in Home Assistant |

A `PUT` is saved to `/data/ps-export-bridge/config.json` (0600) and the payload connects again with it.

## GTA VI completion (web port 9161)

With the measurement `gta6` on (`"measure":"...,gta6"` in the config, off by default), `GET /api/state` carries
these members in `readings`, and MQTT sends them on `ps5/<id>/state`. Without the measurement they are left out.

| Member | Value |
| --- | --- |
| `gta6_state` | `ok` (read in the last minute), `saved` (the last values, GTA VI does not run), `loading` (the game's table is not there yet), `unsupported_version`; `null` while nothing was ever read |
| `gta6_overall`, `gta6_story`, `gta6_robberies`, `gta6_activities`, `gta6_discovery` | percent, two decimals |
| `gta6_optional_tasks`, `gta6_gang_operations`, `gta6_vehicles`, `gta6_weapons`, `gta6_animals` | counts, capped at 100, 39, 200, 50 and 100 |
| `gta6_play_time` | hours, one decimal; `null` while the game's own count reads 0 |
| `gta6_money_earned` | dollars |

The values are the last ones read: they stay while GTA VI is closed, and the payload keeps them in
`gta6_last.bin` in its config folder, so a restart does not lose them. Every value is `null` until the first read. `/metrics` has the same as `ps5_gta6_state{state}`,
`ps5_gta6_completion_percent{part}`, `ps5_gta6_done{part,total}`, `ps5_gta6_play_time_hours` and
`ps5_gta6_money_earned_dollars`. The values come from one read of the game's stat table a minute, while GTA VI
`PPSA38500` 01.002.001 runs.

`gta6_installed` (`true` or `false`, `ps5_gta6_installed` in `/metrics`) is always there, whatever is switched on:
whether GTA VI has its folder under `/system_data/priv/appmeta`, looked at when the payload starts and every five
minutes. The web page shows the GTA VI box and its switches only while it is `true`.

### Line by line

Five more measurements, each off by default and only with `gta6` on, add a group of the checklist line by line:
`gta6_lines_story`, `gta6_lines_tasks`, `gta6_lines_exploration`, `gta6_lines_activities`, `gta6_lines_discovery`.
The story and discovery lines are basic members already, so those two switches only show the group on the web page.
The other three add these members, each a sensor `sensor.ps5_gta6_<line>` in Home Assistant, removed again with the
switch. A count or a sum of dollars is capped at the line's total; a member is `null` until the group was read once.

| Switch | Member | Value |
| --- | --- | --- |
| `gta6_lines_tasks` | `gta6_bank_jobs` | count of 22 |
| | `gta6_payday_loans` | count of 7 |
| | `gta6_smash_n_grabs` | count of 34 |
| | `gta6_stick_ups` | count of 50 |
| | `gta6_narcotics_fenced` | dollars of 100000 |
| | `gta6_jewelry_fenced` | dollars of 100000 |
| | `gta6_marked_bills_fenced` | dollars of 250000 |
| | `gta6_vaults` | count of 8 |
| | `gta6_vehicles_fenced` | dollars of 200000 |
| `gta6_lines_exploration` | `gta6_kenton_sets` | count of 5 |
| | `gta6_card_sets` | count of 15 |
| | `gta6_waink` | count of 100 |
| | `gta6_underwater` | count of 33 |
| | `gta6_magazines` | count of 30 |
| | `gta6_meditation` | count of 15 |
| | `gta6_flamingos_or_playlists_1`, `gta6_flamingos_or_playlists_2` | percent, two decimals (the game names both lines "cocaine flamingos destroyed or unique playlists completed") |
| | `gta6_styles` | count of 70 |
| `gta6_lines_activities` | `gta6_races` | count of 30 |
| | `gta6_race_challenges` | count of 10 |
| | `gta6_shooting_ranges` | count of 42 |
| | `gta6_video_games` | count of 4 |
| | `gta6_pool` | count of 5 |
| | `gta6_mini_golf` | count of 2 |
| | `gta6_hoops` | count of 90 |
| | `gta6_drone_trials` | count of 42 |
| | `gta6_stunts` | count of 300 |
| | `gta6_challenges` | count of 70 |
| | `gta6_bret_decks` | count of 15 |

A line's figure is its counter in the stat table where the game keeps one, else its percentage times its total; where
both are, the larger of the two. `/metrics` has the counts and dollars as `ps5_gta6_done{part,total}` and the two
percentages as `ps5_gta6_completion_percent{part}`, with the member's name after `gta6_` as `part`.

## Trophies of a set (web port 9161)

`GET /api/trophies/<set>`, for example `/api/trophies/NPWR21085_00`, answers every trophy of the set, earned or not:

```json
{"set":"NPWR21085_00","title_id":"PPSA38500","platform":"PS5","trophies":[
  {"id":1,"grade":"bronze","earned":true,"earned_at":"2026-12-04T02:42:06Z",
   "name":"…","description":"…","name_en":"…","description_en":"…"}]}
```

`name` and `description` are in German where the set has German texts, `name_en` and `description_en` in English;
either pair is left out when the set lacks it. `404` for a set the PS5 has no trophy data for.
`/api/trophy-games` and `/api/playtime` carry `platform` per game: `PS5`, `PS4`, or empty when unknown.

## The PlayStation Network account (experimental, web port 9161)

| Request | Body | Answer |
| --- | --- | --- |
| `GET /api/psn/status` | | `{"npsso_set":true,"signed_in":true,"access_seconds":3500,"refresh_days":59,"error":""}` |
| `PUT /api/psn/npsso` | `{"npsso":"<64 letters and digits>"}` | the status, or `400` with `{"error":"..."}` |
| `POST /api/psn/signin` | | the status; `error` says why a sign-in failed |
| `GET /api/psn/overview` | | `{"ok":true,"level":205,"progress":76,"platinum":4,"gold":43,"silver":111,"bronze":609,"trophy_sets":56,"played_games":52,"error":""}` or `{"ok":false,"error":"..."}` |
| `POST /api/psn/forget` | | deletes the NPSSO and the tokens; the status |

The three that change something need the header `X-PS-Export-Bridge: 1`, as the page sends it. No answer carries the NPSSO
or a token. Each call asks Sony when it is made and holds the web server until Sony has answered.

## Reaching the PlayStation Network (experimental)

`GET /api/psn/reach` asks Sony's sign-in server and the trophy server (each with the PS5's name lookup and with PS Export Bridge's own, `lookup`) and GitHub once over HTTPS and answers per
request `curl` (curl's result, 0 for none), `error`, the HTTP `status`, the `ip` the name resolved to and the
`seconds` taken. `GET /api/psn/reach/<IPv4>` adds a request to the trophy server at that address. `rule` is the line of nanoDNS'
configuration that catches the name, when one does; `nanodns` and `lookup` at the top say whether that configuration
was found and where PS Export Bridge looks names up itself. A status of 400
or 401 means the server was reached: nothing signs in here. The call holds the web server until the requests are
through, up to about half a minute.
