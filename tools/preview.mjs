// Preview of the web interface without a console: serves web/index.html and made-up values
// in the shape the payload sends (/api/state, /metrics, PUT /api/config). node tools/preview.mjs [port]
import http from 'node:http'
import { readFileSync } from 'node:fs'

const port = Number(process.argv[2] || 9161)
const config = { host: '192.0.2.30', port: 1883, username: 'ps5', password_set: true, interval: 10, power_actions: false, measure: 'info,temperatures,cpu_frequency,uptime,direct_memory,memory,filesystems,network,shadowmount' }
let rx = 8.2e9, tx = 1.1e9, t0 = Date.now()
const wobble = (base, spread) => base + (Math.random() - 0.5) * spread

function metrics() {
  const up = 7260 + (Date.now() - t0) / 1000
  rx += wobble(2.5e6, 1e6); tx += wobble(3e5, 2e5)
  const L = []
  const g = (name, help, rows) => { L.push(`# HELP ${name} ${help}`, `# TYPE ${name} gauge`); rows.forEach(([l, v]) => L.push(`${name}${l ? '{' + l + '}' : ''} ${v}`)) }
  g('ps5_info', 'Console model, kernel firmware version and the version the system reports.', [['model="CFI-1216A",firmware="12.20",system_version="12.20.00.03"', 1]])
  g('ps5_uptime_seconds', 'Seconds since boot.', [['', up.toFixed(0)]])
  const temps = { cpu: 71, soc: 66, gpu: 68, apu_hotspot: 74, memory: 58, ssd: 47, ambient: 33, psu: 51, vrm: 62 }
  g('ps5_temperature_celsius', 'Temperature reported by the console.', Object.entries(temps).map(([s, v]) => [`sensor="${s}"`, wobble(v, 3).toFixed(1)]))
  g('ps5_fan_duty_ratio', 'Fan duty cycle, 0 to 1 (kernel reports 0..1024).', [['', wobble(0.46, 0.04).toFixed(3)]])
  g('ps5_cpu_frequency_hertz', 'CPU frequency.', [['', 3500000000]])
  g('ps5_cpu_usage_ratio', 'CPU usage per logical CPU (16), 0 to 1, from the idle threads.', Array.from({ length: 16 }, (_, i) => [`core="${i}"`, Math.min(1, Math.max(0, wobble(i < 14 ? 0.62 : 0.2, 0.35))).toFixed(3)]))
  const rails = ['gpu_core', 'cpu_core', 'soc', 'memory', 'io']
  g('ps5_power_rail_watts', 'Power per rail.', rails.map((n, i) => [`rail="${i}",name="${n}"`, wobble([118, 34, 22, 14, 6][i], 6).toFixed(2)]))
  g('ps5_power_watts', 'Sum of the power rails (SoC and memory).', [['', wobble(194, 8).toFixed(2)]])
  g('ps5_soc_clock_hertz', 'SoC clock domains.', [['domain="20",name="gpu"', 2180000000], ['domain="23",name="memory"', 1750000000], ['domain="24",name="fabric"', 1600000000]])
  g('ps5_fps', 'Frames per second the display shows.', [['', wobble(59.4, 2).toFixed(1)]])
  g('ps5_game_running', 'Whether a game runs (eboot.bin).', [['', 1]])
  g('ps5_game_info', 'The running game\'s title ID.', [['title_id="PPSA38500"', 1]])
  g('ps5_shadowmount_game_info', 'Game metadata.', [['title_id="PPSA38500",name="Grand Theft Auto VI"', 1], ['title_id="PPSA12544",name="Hollow Knight: Silksong"', 1]])
  const fs = [['/user', 'bfs', 825e9, 299e9], ['/mnt/ext1', 'bfs', 1000e9, 357e9], ['/mnt/usb0', 'exfatfs', 500e9, 74e9]]
  g('ps5_filesystem_size_bytes', 'Filesystem size.', fs.map(([m, t, s]) => [`mountpoint="${m}",fstype="${t}"`, s]))
  g('ps5_filesystem_avail_bytes', 'Filesystem space available to unprivileged users.', fs.map(([m, t, s, a]) => [`mountpoint="${m}",fstype="${t}"`, a]))
  g('ps5_network_info', 'Network interfaces with an IPv4 address.', [['device="eth0",address="192.0.2.165",mac="00:00:5e:00:53:01",mtu="1500"', 1]])
  g('ps5_network_receive_bytes_total', 'Bytes received per interface.', [['device="eth0"', rx.toFixed(0)]])
  g('ps5_network_transmit_bytes_total', 'Bytes sent per interface.', [['device="eth0"', tx.toFixed(0)]])
  g('ps5_direct_memory_bytes', 'Size of the direct memory pool (games, GPU).', [['', 13.5e9]])
  g('ps5_direct_memory_largest_free_bytes', 'Largest free block of direct memory.', [['', 1.2e9]])
  g('ps5_processes', 'Number of processes.', [['', 148]])
  const procs = [['eboot.bin', 1, 9.8e9, 4210], ['SceShellUI', 1, 620e6, 980], ['SceShellCore', 1, 410e6, 1520], ['shadowmountplus.elf', 1, 38e6, 44], ['pldmgr.elf', 1, 22e6, 31], ['ps5-export-bridge.e', 1, 9e6, 7], ['kstuff.elf', 1, 4e6, 12], ['nanodns.elf', 1, 3e6, 2]]
  g('ps5_process_instances', 'Number of processes with this name.', procs.map(p => [`name="${p[0]}"`, p[1]]))
  g('ps5_process_resident_bytes', 'Resident memory of all processes with this name.', procs.map(p => [`name="${p[0]}"`, p[2]]))
  g('ps5_process_cpu_seconds_total', 'CPU time of all processes with this name.', procs.map(p => [`name="${p[0]}"`, p[3]]))
  g('ps5_power_cycles_total', 'Number of power-on/off cycles since new.', [['', 812]])
  g('ps5_power_operating_seconds_total', 'Time the console has been powered on since new.', [['', 4.1e6]])
  g('ps5_exporter_scrape_seconds', 'Time this measurement took.', [['', 0.084]])
  return L.join('\n') + '\n'
}

function state() {
  const m = metrics()
  const v = (re) => { const x = new RegExp('^' + re.source, 'm').exec(m); return x ? Number(x[1]) : null }
  return {
    service: 'ps-export-bridge', version: '0.4.0', state: 'connected', error: '', events: '', config,
    console: { model: 'CFI-1216A', firmware: '12.20', id: '5f3a9c21' },
    readings: { temperature: v(/ps5_temperature_celsius\{sensor="apu_hotspot"\} (\S+)/), power: v(/ps5_power_watts (\S+)/), gpu_power: v(/ps5_power_rail_watts\{rail="0",name="gpu_core"\} (\S+)/), fan: v(/ps5_fan_duty_ratio (\S+)/) * 100,
      cpu_load: wobble(55, 10), gpu_clock: 2180, fps: v(/ps5_fps (\S+)/), uptime: v(/ps5_uptime_seconds (\S+)/), free_space: 299, free_ext: 357, free_usb: 74,
      game: 'Hollow Knight: Silksong', game_id: 'PPSA12544', ip_address: '192.0.2.165', game_running: true, exporter: true,
      // GTA VI's box shows once "gta6" is ticked under Measurements, each group of lines once its gta6_lines_* is too.
      // GTA6=absent node tools/preview.mjs: GTA VI is not installed, so neither the box nor its switches show.
      gta6_installed: process.env.GTA6 !== 'absent',
      gta6_state: 'ok', gta6_overall: 12.12, gta6_story: 15.84, gta6_optional_tasks: 25, gta6_gang_operations: 1, gta6_robberies: 0.07,
      gta6_activities: 10.94, gta6_discovery: 14.5, gta6_vehicles: 17, gta6_weapons: 14, gta6_animals: 7, gta6_play_time: 41.3, gta6_money_earned: 12779,
      gta6_bank_jobs: 0, gta6_payday_loans: 0, gta6_smash_n_grabs: 0, gta6_stick_ups: 0, gta6_narcotics_fenced: 600, gta6_jewelry_fenced: 0,
      gta6_marked_bills_fenced: 0, gta6_vaults: 0, gta6_vehicles_fenced: 0, gta6_kenton_sets: 5, gta6_card_sets: 0, gta6_waink: 1, gta6_underwater: 6,
      gta6_magazines: 4, gta6_meditation: 1, gta6_flamingos_or_playlists_1: 0, gta6_flamingos_or_playlists_2: 0, gta6_styles: 0, gta6_races: 0,
      gta6_race_challenges: 0, gta6_shooting_ranges: 0, gta6_video_games: 3, gta6_pool: 0, gta6_mini_golf: 0, gta6_hoops: 1, gta6_drone_trials: 0,
      gta6_stunts: 2, gta6_challenges: 2, gta6_bret_decks: 0 }
  }
}

http.createServer((req, res) => {
  const path = req.url.split('?')[0]
  const send = (code, type, body) => { res.writeHead(code, { 'Content-Type': type, 'Cache-Control': 'no-store' }); res.end(body) }
  if (path === '/' || path === '/index.html') return send(200, 'text/html; charset=utf-8', readFileSync(new URL('../web/index.html', import.meta.url)))
  if (path === '/api/state') return send(200, 'application/json', JSON.stringify(state()))
  if (path === '/metrics') return send(200, 'text/plain', metrics())
  // game art: from a console when PS5 is set (PS5=192.0.2.165 node tools/preview.mjs), else none
  if (path.startsWith('/api/game-art/')) {
    if (!process.env.PS5) return send(404, 'application/json', '{"error":"no art"}')
    return fetch(`http://${process.env.PS5}:9161${path}`).then(async (r) => send(r.status, r.headers.get('content-type') || 'image/png', Buffer.from(await r.arrayBuffer()))).catch(() => send(404, 'application/json', '{}'))
  }
  if (path === '/api/config' && req.method === 'PUT') {
    if (req.headers['x-ps-export-bridge'] !== '1') return send(403, 'application/json', '{"error":"changes are only accepted from the page itself"}')
    let b = ''; req.on('data', (c) => (b += c)); req.on('end', () => {
      let j; try { j = JSON.parse(b || '{}') } catch { return send(400, 'application/json', '{"error":"not JSON"}') }
      if (j.host !== undefined && !/^[A-Za-z0-9.-]{1,253}$/.test(j.host)) return send(400, 'application/json', '{"error":"host: a name or IPv4 address"}')
      Object.assign(config, j); if (j.password !== undefined) { config.password_set = j.password !== ''; delete config.password }
      send(200, 'application/json', JSON.stringify(config))
    }); return
  }
  send(404, 'application/json', '{"error":"not found"}')
}).listen(port, '127.0.0.1', () => console.log('preview on http://127.0.0.1:' + port))
