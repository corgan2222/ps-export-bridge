// Screenshots of PS Export Bridge's web page in demo mode for the README, through headless Chrome and the DevTools protocol.
// node tools/readme-shots.mjs http://<console-ip>:9161 docs/screenshots   (CHROME=<path to chrome> if it is elsewhere)
import { spawn } from "node:child_process";
import { mkdirSync, writeFileSync, rmSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { tmpdir } from "node:os";

// A third argument "narrow" takes the stacked layout (below 1100 px): the header with Now playing, and Live, after a
// minute of history in the curves.
const [base, outDir, mode] = process.argv.slice(2);
// "games" takes the Now playing box of every installed game (api/games), without the demo badge, to choose from.
const NARROW = mode === "narrow" || mode === "games";
mkdirSync(outDir, { recursive: true });
const profile = join(tmpdir(), "ps5ha-shots-" + process.pid);
const chrome = spawn(process.env.CHROME || "C:/Program Files/Google/Chrome/Application/chrome.exe", [
  // Port 0: Chrome picks a free one and writes it to DevToolsActivePort in the profile.
  "--headless=new", "--remote-debugging-port=0", `--user-data-dir=${profile}`, "--hide-scrollbars",
  "--force-color-profile=srgb", "about:blank",
], { stdio: "ignore" });
let exited = false;
chrome.on("exit", () => { exited = true; });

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
    try {
      const port = readFileSync(join(profile, "DevToolsActivePort"), "utf8").split(/\r?\n/)[0].trim();
      target = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find((t) => t.type === "page");
    } catch {}
  }
  if (!target) throw new Error("Chrome did not open a debugging page");
  ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((r) => (ws.onopen = r));
  // A closed socket answers nothing any more: fail what waits instead of hanging.
  ws.onclose = () => { for (const p of pending.values()) p.reject(new Error("the DevTools socket closed")); pending.clear(); };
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
  if (mode === "page") {
    // The whole page top to bottom, and the boxes about Home Assistant: the choice of the way in both positions,
    // what Home Assistant gets, and the trophy box. Demo mode, so no address of the real network shows.
    await send("Page.navigate", { url: `${base}/?demo=gta6` });
    await sleep(1500);
    await evaluate(`localStorage.setItem("ps5ha.lang", "en"); Object.keys(localStorage).filter(k => k.startsWith("ps5ha.fold")).forEach(k => localStorage.removeItem(k)); location.reload(); true`);
    await sleep(12000);
    await evaluate(`document.querySelectorAll("img").forEach(i => i.loading = "eager"); document.querySelectorAll(".card.fold.closed").forEach(c => c.classList.remove("closed")); true`);
    await sleep(60000); // the Live curves and the frame rate chart fill up
    // The page's own refresh would put the saved way back and shows the console's real address: after a click the
    // way is frozen, and the address is the demo's.
    const way = async (name) => {
      await evaluate(`(() => { const c = Object.assign({}, state.config, { link: "${name}" }); if (!window.realShowWay) window.realShowWay = showWay;
        window.realShowWay(c); showWay = function () {}; document.getElementById("wayHost").textContent = "192.168.1.50"; return true; })()`);
      await sleep(500);
    };
    await way("mqtt");
    await shot("connect-mqtt", `document.getElementById("connectCard")`);
    await way("integration");
    await evaluate(`document.getElementById("pairOpen").click(); true`);
    await sleep(400);
    await shot("connect-integration", `document.getElementById("connectCard")`);
    await shot("what-home-assistant-gets", `document.getElementById("sendCard")`);
    await shot("trophies-psn", `document.getElementById("psnCard")`);
    // Full page at scale 1: at scale 2 the picture would be some 3200 px wide and tens of megabytes.
    await send("Emulation.setDeviceMetricsOverride", { width: 1600, height: 1000, deviceScaleFactor: 1, mobile: false });
    await sleep(1500);
    const size = await evaluate(`(() => { scrollTo(0, 0); return { w: document.documentElement.clientWidth, h: document.documentElement.scrollHeight }; })()`);
    await sleep(800);
    const img = await send("Page.captureScreenshot", { format: "png", captureBeyondViewport: true,
      clip: { x: 0, y: 0, width: size.w, height: size.h, scale: 1 } });
    writeFileSync(join(outDir, "page-full.png"), Buffer.from(img.data, "base64"));
    console.log("saved page-full", size.w, "x", size.h);
    // The same without the two long lists at the end (processes, all values): down to the end of the trophies.
    const end = await evaluate(`(() => { const r = document.getElementById("tgames").closest(".card").getBoundingClientRect(); return r.bottom + scrollY + 24; })()`);
    const top = await send("Page.captureScreenshot", { format: "png", captureBeyondViewport: true,
      clip: { x: 0, y: 0, width: size.w, height: end, scale: 1 } });
    writeFileSync(join(outDir, "page-overview.png"), Buffer.from(top.data, "base64"));
    console.log("saved page-overview", size.w, "x", Math.round(end));
  }
  // GAMES=<id>,<id> takes other games than the two of the README.
  for (const game of mode === "games" || mode === "page" ? [] : (process.env.GAMES || "gta6,yotei").split(",")) {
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
      await shot("trophies", `document.getElementById("tgames").closest(".card")`);
      await shot("temperatures-cpu", `document.getElementById("temps").closest(".grid")`);
    }
  }
} finally {
  // Ask Chrome to quit itself first; kill it only when it does not.
  try { if (ws && ws.readyState === 1) await Promise.race([send("Browser.close"), sleep(2000)]); } catch {}
  for (let i = 0; i < 20 && !exited; i++) await sleep(200);
  if (!exited) chrome.kill();
  await sleep(500);
  try { rmSync(profile, { recursive: true, force: true }); } catch {}
}
