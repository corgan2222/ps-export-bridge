// A static copy of PS Export Bridge's web page that runs without a console, for GitHub Pages: the page itself, what a console
// answered once, and a small script that serves those answers and walks through a few games.
// node tools/make-demo.mjs http://<console-ip>:9161 docs/demo ["Name of a game" ...]   (needs ffmpeg)
// Addresses, the console's ID and the broker's login are replaced before anything is written; the run fails if one
// of them is still found afterwards, or any private address or MAC besides the placeholders. The copy is built next to
// the target and moved over it only when the check passes; a failed run leaves the old copy as it was.
import { mkdirSync, writeFileSync, readFileSync, readdirSync, statSync, rmSync, renameSync } from "node:fs";
import { execFileSync } from "node:child_process";
import { join, dirname, basename, resolve } from "node:path";

const [base, outDir, ...wanted] = process.argv.slice(2);
const ROTATE = wanted.length ? wanted : ["Grand Theft Auto VI", "Hogwarts Legacy", "God of War Ragnarök", "Hollow Knight: Silksong", "Saros"];
if (!outDir || basename(resolve(outDir)) !== "demo") throw new Error("the target folder must be called demo: " + outDir);
const work = resolve(outDir) + ".tmp-" + process.pid;
rmSync(work, { recursive: true, force: true });
process.on("exit", () => rmSync(work, { recursive: true, force: true })); // gone after a failure; after the move there is nothing left

const text = async (path) => { const r = await fetch(`${base}/${path}`); if (!r.ok) throw new Error(`${path}: ${r.status}`); return r.text(); };
const state = JSON.parse(await text("api/state"));
// What must not leave the house, and what stands in its place.
const secrets = [
  [new URL(base).hostname, "192.168.1.50"], [state.readings.ip_address, "192.168.1.50"], [state.console.id, "0a1b2c3d4e5f"],
  [state.config.host, "192.168.1.10"],
].filter(([a]) => a);
const clean = (s) => secrets.reduce((t, [a, b]) => t.split(a).join(b), s).replace(/([0-9a-f]{2}:){5}[0-9a-f]{2}/gi, "00:00:5e:00:53:01");
const put = (path, data) => { const f = join(work, path); mkdirSync(dirname(f), { recursive: true }); writeFileSync(f, data); };
const json = async (path) => { const t = clean(await text(path)); put(path + ".json", t); return JSON.parse(t); };
const image = async (path) => {
  try { const r = await fetch(`${base}/${path}`); if (r.ok) put(path, Buffer.from(await r.arrayBuffer())); } catch {}
};

state.config.username = "ps5"; state.config.device_name = "PS5";
put("api/state.json", clean(JSON.stringify(state)));
put("metrics.txt", clean(await text("metrics")));
const games = await json("api/games"), playtime = await json("api/playtime"), trophies = await json("api/trophy-games");

const rotate = ROTATE.map((n) => (games.games.find((g) => g.name === n) || {}).id).filter(Boolean);
if (!rotate.length) throw new Error("none of the games to show is installed");
// The art is a 4K picture on the console; ffmpeg makes a 1600 pixel wide JPEG of it.
for (const id of rotate) {
  await image(`api/game-art/${id}`);
  const f = join(work, "api/game-art", id);
  execFileSync("ffmpeg", ["-loglevel", "error", "-y", "-i", f, "-vf", "scale=1600:-2", "-q:v", "4", "-f", "mjpeg", f + ".jpg"]);
  renameSync(f + ".jpg", f);
}

const icons = new Set(), last = new Set();
for (const g of games.games) icons.add(g.id);
for (const g of playtime.games) icons.add(g.id);
for (const g of trophies.games) { icons.add(g.title_id || g.set); if (g.last_id != null) last.add(`${g.set}/${g.last_id}`); }
for (const k of icons) if (k) await image(`api/game-icon/${encodeURIComponent(k)}`);
for (const k of last) await image(`api/trophy-icon/${k}`);
// The trophy lists a click on a game opens, for the games the console knows.
for (const g of trophies.games) {
  try { await json(`api/trophies/${g.set}`); } catch {}
  process.stdout.write(".");
}

put("demo.js", `/* Serves the saved answers instead of a console, and lets the measurements move. Nothing is sent anywhere. */
(function () {
  if (!/[?&]demo=/.test(location.search)) history.replaceState(null, "", "?demo=auto&rotate=${rotate.join(",")}");
  var real = window.fetch, drift = {};
  var MOVE = { temperature: 2, temp_cpu: 2, temp_soc_max: 2, temp_soc_avg: 1, power: 18, gpu_power: 10, fan: 4, cpu_load: 12, gpu_clock: 60 };
  function reply(body, status) { return Promise.resolve(new Response(JSON.stringify(body), { status: status || 200, headers: { "Content-Type": "application/json" } })); }
  window.fetch = function (url, opt) {
    if (opt && opt.method && opt.method !== "GET") return reply({ error: "This is a demo: nothing is saved." }, 403);
    url = String(url);
    if (url === "metrics") return real("metrics.txt");
    if (url !== "api/state") return real(url + ".json");
    return real("api/state.json").then(function (r) { return r.json(); }).then(function (s) {
      for (var k in MOVE) {
        drift[k] = Math.max(-1, Math.min(1, (drift[k] || 0) + (Math.random() - 0.5) * 0.6));
        if (typeof s.readings[k] === "number") s.readings[k] = Math.round((s.readings[k] + drift[k] * MOVE[k]) * 10) / 10;
      }
      return reply(s);
    });
  };
  document.addEventListener("error", function (e) { if (e.target && e.target.tagName === "IMG") e.target.style.visibility = "hidden"; }, true);
})();
`);
const page = readFileSync(new URL("../web/index.html", import.meta.url), "utf8");
if (!page.includes("<head>")) throw new Error("no <head> in web/index.html");
put("index.html", page.replace("<head>", '<head>\n<script src="demo.js"></script>'));
put(".nojekyll", "");

// Nothing of the real network may be left in what was written: not what was replaced, no private address and no MAC
// besides the placeholders.
const PLACEHOLDER_IP = new Set(["192.168.1.10", "192.168.1.50"]), PLACEHOLDER_MAC = new Set(["00:00:5e:00:53:01", "00:11:22:33:44:55"]);
const PRIVATE_IP = /(?<![\d.])(?:10\.\d+\.\d+\.\d+|172\.(?:1[6-9]|2\d|3[01])\.\d+\.\d+|192\.168\.\d+\.\d+)(?!\d)/g;
const MAC = /(?<![0-9a-f:])(?:[0-9a-f]{2}:){5}[0-9a-f]{2}(?![0-9a-f:])/gi;
let files = 0, bytes = 0;
const walk = (dir) => { for (const n of readdirSync(dir)) { const f = join(dir, n); if (statSync(f).isDirectory()) walk(f); else {
  files++; bytes += statSync(f).size;
  if (/\.(json|txt|js|html)$/.test(n)) {
    const t = readFileSync(f, "utf8");
    for (const [a] of secrets) if (t.includes(a)) throw new Error(`${f} still holds ${a}`);
    for (const a of t.match(PRIVATE_IP) || []) if (!PLACEHOLDER_IP.has(a)) throw new Error(`${f} holds the private address ${a}`);
    for (const a of t.match(MAC) || []) if (!PLACEHOLDER_MAC.has(a.toLowerCase())) throw new Error(`${f} holds the MAC ${a}`);
  }
} } };
walk(work);
rmSync(outDir, { recursive: true, force: true });
renameSync(work, outDir);
console.log(`\n${files} files, ${(bytes / 1048576).toFixed(1)} MB, games: ${rotate.join(" ")}`);
