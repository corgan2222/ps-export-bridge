// Screenshots of ps5-ha's web page in demo mode for the README, through headless Chrome and the DevTools protocol.
// node tools/readme-shots.mjs http://<console-ip>:9161 docs/screenshots   (CHROME=<path to chrome> if it is elsewhere)
import { spawn } from "node:child_process";
import { mkdirSync, writeFileSync, rmSync } from "node:fs";
import { join } from "node:path";
import { tmpdir } from "node:os";

// A third argument "narrow" takes the stacked layout (below 1100 px): the header with Now playing, and Live, after a
// minute of history in the curves.
const [base, outDir, mode] = process.argv.slice(2);
// "games" takes the Now playing box of every installed game (api/games), without the demo badge, to choose from.
const NARROW = mode === "narrow" || mode === "games";
mkdirSync(outDir, { recursive: true });
const PORT = 29231;
const profile = join(tmpdir(), "ps5ha-shots-" + process.pid);
const chrome = spawn(process.env.CHROME || "C:/Program Files/Google/Chrome/Application/chrome.exe", [
  "--headless=new", `--remote-debugging-port=${PORT}`, `--user-data-dir=${profile}`, "--hide-scrollbars",
  "--force-color-profile=srgb", "about:blank",
], { stdio: "ignore" });

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let ws, id = 0;
const pending = new Map();
function send(method, params = {}) {
  const n = ++id;
  ws.send(JSON.stringify({ id: n, method, params }));
  return new Promise((resolve, reject) => pending.set(n, { resolve, reject }));
}
async function evaluate(expr) {
  const r = await send("Runtime.evaluate", { expression: expr, awaitPromise: true, returnByValue: true });
  return r.result && r.result.value;
}

try {
  let target;
  for (let i = 0; i < 50 && !target; i++) {
    await sleep(200);
    try { target = (await (await fetch(`http://127.0.0.1:${PORT}/json`)).json()).find((t) => t.type === "page"); } catch {}
  }
  ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((r) => (ws.onopen = r));
  ws.onmessage = (e) => {
    const m = JSON.parse(e.data);
    if (m.id && pending.has(m.id)) { m.error ? pending.get(m.id).reject(new Error(m.error.message)) : pending.get(m.id).resolve(m.result); pending.delete(m.id); }
  };
  await send("Page.enable");
  await send("Runtime.enable");
  await send("Emulation.setDeviceMetricsOverride", { width: NARROW ? 1040 : 1600, height: 1000, deviceScaleFactor: 2, mobile: false });

  async function shot(name, selector, pad = 12) {
    const rect = await evaluate(`(() => { const e = ${selector}; e.scrollIntoView({block: "start"}); const r = e.getBoundingClientRect();
      return { x: r.left + scrollX, y: r.top + scrollY, w: r.width, h: r.height }; })()`);
    await sleep(600);
    const img = await send("Page.captureScreenshot", { format: "png", captureBeyondViewport: true,
      clip: { x: rect.x - pad, y: rect.y - pad, width: rect.w + 2 * pad, height: rect.h + 2 * pad, scale: 1 } });
    writeFileSync(join(outDir, name + ".png"), Buffer.from(img.data, "base64"));
    console.log("saved", name, Math.round(rect.w), "x", Math.round(rect.h));
  }

  if (mode === "games") {
    const games = (await (await fetch(`${base}/api/games`)).json()).games;
    await send("Page.navigate", { url: `${base}/?demo=gta6` });
    await sleep(1500);
    await evaluate(`localStorage.setItem("ps5ha.lang", "en"); true`);
    for (const g of games) {
      await send("Page.navigate", { url: `${base}/?demo=${g.id}` });
      await sleep(9000);
      await evaluate(`document.head.insertAdjacentHTML("beforeend", "<style>.demo-tag{display:none!important}</style>"); true`);
      await sleep(800);
      const file = g.name.replace(/[^A-Za-z0-9]+/g, "-").replace(/^-|-$/g, "").toLowerCase();
      await shot(`now-playing-${file}`, `document.querySelector(".card.game")`);
    }
  }
  for (const game of mode === "games" ? [] : ["gta6", "yotei"]) {
    await send("Page.navigate", { url: `${base}/?demo=${game}` });
    await sleep(1500);
    await evaluate(`localStorage.setItem("ps5ha.lang", "en"); location.reload(); true`);
    await sleep(9000); // state, trophies, play time and the art arrive in their own rounds
    await evaluate(`document.querySelectorAll("img").forEach(i => i.loading = "eager"); true`);
    await sleep(2500);
    if (NARROW) {
      await sleep(60000); // the Live curves and the frame rate chart fill up
      // From the top of the page to the end of Now playing, header included.
      const top = await evaluate(`(() => { scrollTo(0, 0); const r = document.querySelector(".card.game").getBoundingClientRect();
        return { w: document.documentElement.clientWidth, h: r.bottom + scrollY + 16 }; })()`);
      await sleep(600);
      const img = await send("Page.captureScreenshot", { format: "png", captureBeyondViewport: true,
        clip: { x: 0, y: 0, width: top.w, height: top.h, scale: 1 } });
      writeFileSync(join(outDir, `${game}-narrow-now-playing.png`), Buffer.from(img.data, "base64"));
      console.log("saved", `${game}-narrow-now-playing`, top.w, "x", Math.round(top.h));
      await shot(`${game}-narrow-live`, `document.getElementById("tiles").closest(".card")`);
      continue;
    }
    await shot(`${game}-overview`, `document.querySelector(".hero")`);
    await shot(`${game}-now-playing`, `document.querySelector(".card.game")`);
    if (game === "gta6") {
      await shot("play-time", `document.getElementById("ptime").closest(".card")`);
      await shot("trophies", `document.getElementById("tgames").closest(".card")`);
      await shot("temperatures-cpu", `document.getElementById("temps").closest(".grid")`);
    }
  }
} finally {
  try { ws && ws.close(); } catch {}
  chrome.kill();
  await sleep(500);
  try { rmSync(profile, { recursive: true, force: true }); } catch {}
}
