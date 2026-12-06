# Prometheus and Grafana for PS Export Bridge

A local stack that scrapes PS Export Bridge's `/metrics` and shows it on a Grafana dashboard.

1. Copy `prometheus/targets.example.json` to `prometheus/targets.json` and put the console's address in it. `targets.json` is git-ignored.
2. With a web page password set on PS Export Bridge, uncomment `basic_auth` in `prometheus/prometheus.yml` and enter it.
3. Set the Grafana admin password before the first start: `export GRAFANA_ADMIN_PASSWORD=<a password of your own>` (PowerShell: `$env:GRAFANA_ADMIN_PASSWORD = "..."`). Unset, it is `admin`, fine for a first look only. Grafana reads it when it creates its data the first time; change it later in Grafana under the user profile.
4. `docker compose up -d`
5. Open http://localhost:3000. The dashboard "PS5" is the home page; anonymous visitors can view it, `admin` edits it.

Both ports are bound to `127.0.0.1`: only this computer reaches them. Prometheus keeps 90 days (http://localhost:9090).

The dashboard has two rows:

- Console: temperatures, power, fan, CPU per core, clocks, frame rate, free space, memory, top processes, PS Export Bridge's own CPU use and play time.
- Trophies: earned totals, progress per game, grades, last played games and every earned trophy with its date. These come from the trophy files of the user signed in on the console, so they are there even when no game runs.

The data source is a choice at the top, so the same file imports into a Grafana of your own.

`grafana/dashboards/ps5.json` is provisioned read-only. To change it, edit it in Grafana, export the JSON and replace the file.
