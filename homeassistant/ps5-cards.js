/* ps5-cards.js: Lovelace cards for the entities ps5-ha sends to Home Assistant.
 *
 *   custom:ps5-now-playing-card     the running game (or the last one), play time, trophies, frame rate
 *   custom:ps5-trophy-history-card  the latest trophies, also while the console is off
 *   custom:ps5-games-card           every game Home Assistant has an entity for
 *
 * One file, no build step, no other card needed. Every card takes `prefix` (default "ps5"), the start of the
 * entity IDs, for a renamed device or a second console. A missing entity hides its part of the card.
 */
const PS5_VERSION = "0.1.0";
const GRADE = { platinum: "#a5d8ff", gold: "#f5c542", silver: "#d6dbe6", bronze: "#d08b5b" };
const GRADES = ["platinum", "gold", "silver", "bronze"];
const TEXT = {
  en: {
    now: "Now playing", last: "Last played", ingame: "In game", off: "Console off", idle: "No game",
    run: "Playing for", today: "Today", total: "In total", trophies: "Trophies", latest: "Latest trophy",
    fps: "frames per second", history: "Trophy history", games: "Games", none: "No trophies yet",
    nogames: "No games yet", played: "played", min: "min ago", h: "h ago", yesterday: "yesterday", days: "days ago",
  },
  de: {
    now: "Läuft gerade", last: "Zuletzt gespielt", ingame: "Im Spiel", off: "Konsole aus", idle: "Kein Spiel",
    run: "Am Stück", today: "Heute", total: "Insgesamt", trophies: "Trophäen", latest: "Neueste Trophäe",
    fps: "Bilder pro Sekunde", history: "Trophäen-Verlauf", games: "Spiele", none: "Noch keine Trophäen",
    nogames: "Noch keine Spiele", played: "gespielt", min: "Min.", h: "Std.", yesterday: "gestern", days: "Tagen",
  },
};

function lang(hass) {
  const l = (hass && ((hass.locale && hass.locale.language) || hass.language)) || "en";
  return l.startsWith("de") ? "de" : "en";
}
function esc(s) {
  return String(s == null ? "" : s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
}
function num(v) {
  const n = parseFloat(v);
  return isFinite(n) ? n : null;
}
/* Minutes to "3h 34m", "43m". */
function dur(min) {
  if (min == null) return "–";
  const m = Math.max(0, Math.round(min));
  return m >= 60 ? Math.floor(m / 60) + "h " + (m % 60) + "m" : m + "m";
}
/* An ISO time (UTC) as "12 min ago" or "vor 12 Min.". */
function ago(iso, t, l) {
  /* The console's clock may run a little ahead of the browser's: up to ten minutes count as now. */
  let s = (Date.now() - new Date(iso).getTime()) / 1000;
  if (!iso || !(s > -600)) return "";
  s = Math.max(0, s);
  let v;
  if (s < 3600) v = Math.max(1, Math.round(s / 60)) + " " + t.min;
  else if (s < 86400) v = Math.round(s / 3600) + " " + t.h;
  else if (s < 172800) return t.yesterday;
  else if (s < 30 * 86400) v = Math.round(s / 86400) + " " + t.days;
  else return new Date(iso).toLocaleDateString(l);
  return l === "de" ? "vor " + v : v;
}
const ok = (st) => st && st.state !== "unavailable" && st.state !== "unknown";

const BASE_CSS = `
:host{display:block}
ha-card{position:relative;overflow:hidden;color:#e7ecff;background:#0b1020;border-radius:var(--ha-card-border-radius,16px);
  font:14px/1.45 ui-sans-serif,system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;
  background-image:radial-gradient(120% 90% at 100% 0%,rgba(139,92,246,.30),transparent 55%),radial-gradient(90% 80% at 0% 100%,rgba(56,225,255,.18),transparent 60%)}
.in{position:relative;padding:18px 20px}
.num{font-variant-numeric:tabular-nums}
.head{display:flex;align-items:center;gap:10px;font-size:12px;letter-spacing:.14em;text-transform:uppercase;color:#8e9bc4;font-weight:700}
.head .ico{width:16px;height:16px;color:#38e1ff}
.head .r{margin-left:auto}
.badge{display:inline-flex;align-items:center;gap:7px;padding:5px 11px;border-radius:999px;background:rgba(6,9,20,.55);border:1px solid rgba(148,163,255,.16);font-size:11px;letter-spacing:.12em}
.badge i{width:8px;height:8px;border-radius:50%;background:#5c6890}
.badge.on{color:#34d399}.badge.on i{background:#34d399;box-shadow:0 0 8px #34d399}
.gdot{display:inline-block;width:9px;height:9px;border-radius:50%;margin-right:5px;vertical-align:1px}
.empty{color:#5c6890;padding:10px 0}
`;
const PAD = `<svg class="ico" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><rect x="2" y="6" width="20" height="12" rx="4"/><path d="M6 12h4M8 10v4"/><circle cx="16" cy="11" r="1"/><circle cx="18" cy="13" r="1"/></svg>`;
const CUP = `<svg class="ico" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><path d="M8 4h8v5a4 4 0 0 1-8 0zM8 6H5a3 3 0 0 0 3 4M16 6h3a3 3 0 0 1-3 4M12 13v4M8 20h8"/></svg>`;
const CLOCK = `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/></svg>`;
const CAL = `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><rect x="3" y="5" width="18" height="16" rx="2"/><path d="M3 10h18M8 3v4M16 3v4"/></svg>`;

class Ps5Card extends HTMLElement {
  setConfig(config) {
    this._config = Object.assign({ prefix: "ps5" }, config || {});
    this._sig = null;
    if (this._hass) this.hass = this._hass;
  }
  set hass(hass) {
    this._hass = hass;
    if (!this._config) return;
    /* Draw again only when one of the card's entities changed, so animations and images stay calm. */
    const sig = this._ids().map((id) => { const s = hass.states[id]; return s ? s.last_updated : "-"; }).join("|") + lang(hass);
    if (sig === this._sig) return;
    this._sig = sig;
    if (!this.shadowRoot) this.attachShadow({ mode: "open" });
    this.shadowRoot.innerHTML = "<style>" + BASE_CSS + this._css() + "</style>" + this._html(hass, TEXT[lang(hass)], lang(hass));
    this._after(hass);
  }
  _e(suffix) { return this._config.prefix + "_" + suffix; }
  _st(id) { return this._hass.states[id]; }
  /* Entity IDs of every game entity: image.<prefix>_game_<key>, not the running game's art. */
  _gameIds() {
    const p = "image." + this._e("game_");
    return Object.keys(this._hass.states).filter((id) => id.startsWith(p) && id !== p + "art");
  }
  _after() {}
  _moreInfo(entityId) {
    const ev = new Event("hass-more-info", { bubbles: true, composed: true });
    ev.detail = { entityId };
    this.dispatchEvent(ev);
  }
  getCardSize() { return 4; }
}

/* The running game with its art, or the last one played when nothing runs. */
class Ps5NowPlayingCard extends Ps5Card {
  static getStubConfig() { return { prefix: "ps5" }; }
  getGridOptions() { return { columns: 12, rows: "auto", min_columns: 6 }; }
  getCardSize() { return 6; }
  _ids() {
    const e = (s, d) => d + "." + this._e(s);
    const hist = [];
    for (let i = 1; i <= 10; i++) hist.push(e("trophy_history_" + i, "image"));
    return [e("game", "sensor"), e("game_id", "sensor"), e("game_running", "binary_sensor"), e("game_art", "image"),
      e("play_run", "sensor"), e("play_today", "sensor"), e("play_total", "sensor"), e("fps", "sensor"),
      e("trophy_progress", "sensor"), e("last_trophy", "sensor"), e("trophy_icon", "image"), e("trophy_games", "sensor")]
      .concat(hist, this._gameIds());
  }
  _css() {
    return `
.art{position:absolute;inset:0;background-size:cover;background-position:center;opacity:.55}
.art.icon{filter:blur(18px) saturate(1.3);transform:scale(1.15);opacity:.45}
.art::after{content:"";position:absolute;inset:0;background:linear-gradient(180deg,rgba(6,9,20,.30) 0%,rgba(6,9,20,.55) 45%,rgba(6,9,20,.92) 100%)}
.title{font-size:28px;font-weight:800;letter-spacing:-.02em;line-height:1.1;margin:10px 0 4px;text-shadow:0 2px 18px rgba(0,0,0,.6)}
.sub{color:#8e9bc4;font-family:ui-monospace,Consolas,monospace;font-size:13px}
.row{display:flex;gap:10px;flex-wrap:wrap;margin:14px 0 4px}
.chip,.prog{display:flex;align-items:center;gap:10px;padding:9px 13px;border-radius:14px;background:rgba(6,9,20,.55);border:1px solid rgba(148,163,255,.16)}
.chip svg{width:18px;height:18px;color:#38e1ff;flex-shrink:0}
.chip span,.lbl2{display:block;color:#8e9bc4;font-size:10px;letter-spacing:.08em;text-transform:uppercase}
.chip b{font-size:19px;font-weight:800}
.ring{position:relative;width:54px;height:54px;flex-shrink:0}
.ring svg{width:54px;height:54px;transform:rotate(-90deg)}
.ring .pct{position:absolute;inset:0;display:flex;align-items:center;justify-content:center;font-weight:800;font-size:14px}
.grades{display:flex;gap:9px;margin-top:3px;font-size:12px;flex-wrap:wrap}
.grades s{text-decoration:none;color:#5c6890}
.tro{display:flex;gap:14px;align-items:center;margin:12px 0 4px;padding:11px;border-radius:16px;
  background:linear-gradient(135deg,rgba(245,197,66,.14),rgba(139,92,246,.10) 60%,rgba(6,9,20,.5));border:1px solid rgba(245,197,66,.28)}
.tro img{width:58px;height:58px;border-radius:12px;object-fit:cover;flex-shrink:0;box-shadow:0 6px 20px rgba(0,0,0,.45),0 0 0 1px rgba(255,255,255,.08)}
.tro .l{font-size:10px;letter-spacing:.1em;text-transform:uppercase;color:#f5c542}
.tro .n{font-size:16px;font-weight:800;margin:1px 0}
.tro .d{color:#8e9bc4;font-size:13px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.tro .g{margin-left:auto;align-self:flex-start;font-size:10px;font-weight:800;text-transform:uppercase;letter-spacing:.08em;padding:4px 9px;border-radius:999px;color:#0b1020}
.fps{display:flex;align-items:flex-end;gap:12px;margin-top:10px}
.fps .big{font-size:52px;font-weight:800;line-height:.9;color:#a5f3fc;text-shadow:0 0 24px rgba(56,225,255,.55),0 0 60px rgba(139,92,246,.45)}
.fps span{color:#8e9bc4;padding-bottom:4px}
svg.spark{display:block;width:100%;height:46px;margin-top:8px}
ha-card{cursor:pointer}`;
  }
  /* The game entity (image.<prefix>_game_<key>) for a title ID or a name, for its icon and totals. */
  _gameEntity(titleId, name) {
    const games = (this._st("sensor." + this._e("trophy_games")) || { attributes: {} }).attributes.games || [];
    const g = games.find((x) => (titleId && x.title_id === titleId) || (name && x.name === name));
    if (g && g.entity) return this._st(g.entity);
    if (titleId) return this._st("image." + this._e("game_" + titleId.toLowerCase()));
    return null;
  }
  /* The picture of a trophy among the latest ten, matched by set and ID. */
  _trophyPic(set, id) {
    for (let i = 1; i <= 10; i++) {
      const s = this._st("image." + this._e("trophy_history_" + i));
      if (s && s.attributes.trophy_set === set && String(s.attributes.trophy_id) === String(id)) return s.attributes.entity_picture;
    }
    const last = this._st("sensor." + this._e("last_trophy"));
    const icon = this._st("image." + this._e("trophy_icon"));
    if (last && icon && last.attributes.trophy_set === set && String(last.attributes.trophy_id) === String(id)) return icon.attributes.entity_picture;
    return null;
  }
  _html(hass, t) {
    const L = arguments[2];
    const runSt = this._st("binary_sensor." + this._e("game_running"));
    const consoleOn = ok(runSt);
    const running = consoleOn && runSt.state === "on";
    const tp = this._st("sensor." + this._e("trophy_progress"));
    const ta = (tp && tp.attributes) || {};
    const gameSt = this._st("sensor." + this._e("game"));
    const idSt = this._st("sensor." + this._e("game_id"));
    const titleId = running && ok(idSt) ? idSt.state : null;
    /* Nothing runs: the game entity played last, else the game the progress sensor kept. */
    let gEnt = null;
    if (!running) {
      gEnt = this._gameIds().map((id) => this._st(id)).filter((s) => s && s.attributes.last_played)
        .sort((x, y) => Date.parse(y.attributes.last_played) - Date.parse(x.attributes.last_played))[0] || null;
    }
    const name = running && ok(gameSt) ? gameSt.state : gEnt ? gEnt.attributes.name : ta.game || null;
    if (!gEnt) gEnt = this._gameEntity(titleId, name);
    const art = this._st("image." + this._e("game_art"));
    let bg = "", bgIcon = false;
    if (running && art && art.attributes.entity_picture) bg = art.attributes.entity_picture;
    else if (gEnt && gEnt.attributes.entity_picture) { bg = gEnt.attributes.entity_picture; bgIcon = true; }
    this._clickId = running ? "sensor." + this._e("game") : gEnt ? gEnt.entity_id : "sensor." + this._e("trophy_progress");

    const badge = running ? `<span class="badge on"><i></i>${t.ingame}</span>` : `<span class="badge"><i></i>${consoleOn ? t.idle : t.off}</span>`;
    let h = (bg ? `<div class="art${bgIcon ? " icon" : ""}" style="background-image:url('${esc(bg)}')"></div>` : "") +
      `<div class="in"><div class="head">${PAD}${running ? t.now : t.last}<span class="r">${badge}</span></div>` +
      `<div class="title">${esc(name || "—")}</div>`;
    const sub = titleId || (gEnt && gEnt.attributes.title_id) || "";
    const lastPlayed = !running && gEnt && gEnt.attributes.last_played ? ago(gEnt.attributes.last_played, t, L) : "";
    h += `<div class="sub">${esc(sub)}${sub && lastPlayed ? " · " : ""}${esc(lastPlayed)}</div><div class="row">`;

    if (running) {
      const run = num((this._st("sensor." + this._e("play_run")) || {}).state);
      const today = num((this._st("sensor." + this._e("play_today")) || {}).state);
      const total = num((this._st("sensor." + this._e("play_total")) || {}).state);
      if (run != null) h += `<div class="chip">${CLOCK}<div><span>${t.run}</span><b class="num">${dur(run)}</b></div></div>`;
      if (today != null) h += `<div class="chip">${CAL}<div><span>${t.today}</span><b class="num">${dur(today)}</b></div></div>`;
      if (total != null) h += `<div class="chip">${CLOCK}<div><span>${t.total}</span><b class="num">${dur(total * 60)}</b></div></div>`;
    } else if (gEnt && gEnt.attributes.played_hours != null) {
      h += `<div class="chip">${CLOCK}<div><span>${t.total}</span><b class="num">${dur(gEnt.attributes.played_hours * 60)}</b></div></div>`;
    }
    /* Trophies: the running game's from the progress sensor, otherwise the game entity's own. Both carry the
       same counts; the game entity names the set "set" and the trophy "last_id". */
    let tr = null;
    if (running && tp && ta.trophies) tr = Object.assign({}, ta, { progress: num(tp.state) });
    else if (gEnt && gEnt.attributes.trophies) {
      const a = gEnt.attributes;
      tr = Object.assign({}, a, { progress: num(a.progress), trophy_set: a.set, last_trophy_id: a.last_id });
    }
    const pr = tr && tr.progress;
    if (pr != null) {
      const c = 2 * Math.PI * 22, f = Math.max(0, Math.min(1, pr / 100));
      h += `<div class="prog"><div class="ring"><svg viewBox="0 0 54 54"><circle cx="27" cy="27" r="22" fill="none" stroke="rgba(255,255,255,.08)" stroke-width="6"/>` +
        `<circle cx="27" cy="27" r="22" fill="none" stroke="url(#ps5g)" stroke-width="6" stroke-linecap="round" stroke-dasharray="${c.toFixed(1)}" stroke-dashoffset="${(c * (1 - f)).toFixed(1)}"/>` +
        `<defs><linearGradient id="ps5g" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#f5c542"/><stop offset="1" stop-color="#f472b6"/></linearGradient></defs></svg>` +
        `<div class="pct num">${Math.round(pr)}%</div></div><div><span class="lbl2">${t.trophies}</span>` +
        `<div><b class="num" style="font-size:19px">${tr.earned != null ? tr.earned : "–"}</b><span style="color:#8e9bc4"> / ${tr.trophies}</span></div>` +
        `<div class="grades">${GRADES.map((g) => `<span><i class="gdot" style="background:${GRADE[g]};box-shadow:0 0 6px ${GRADE[g]}"></i><b class="num">${tr["earned_" + g] || 0}</b><s>/${tr[g] || 0}</s></span>`).join("")}</div></div></div>`;
    }
    h += `</div>`;
    if (tr && tr.last_trophy) {
      const pic = this._trophyPic(tr.trophy_set, tr.last_trophy_id);
      const col = GRADE[tr.last_grade] || GRADE.gold;
      /* ps5-ha sends trophy names in the console's language and, where it differs, in English (…_en). */
      const en = L === "en";
      h += `<div class="tro">${pic ? `<img src="${esc(pic)}" alt="">` : ""}<div style="min-width:0">` +
        `<div class="l">${t.latest} · ${esc(ago(tr.last_earned, t, L))}</div><div class="n">${esc((en && tr.last_trophy_en) || tr.last_trophy)}</div>` +
        `<div class="d">${esc((en && tr.last_description_en) || tr.last_description || "")}</div></div>` +
        `<span class="g" style="background:${col};box-shadow:0 0 14px ${col}">${esc(tr.last_grade || "")}</span></div>`;
    }
    const fps = num((this._st("sensor." + this._e("fps")) || {}).state);
    if (running && fps != null && this._config.show_fps !== false) {
      h += `<div class="fps"><div class="big num">${Math.round(fps)}</div><span>${t.fps}</span></div><svg class="spark" viewBox="0 0 300 46" preserveAspectRatio="none"></svg>`;
    }
    return `<ha-card>${h}</div></ha-card>`;
  }
  _after(hass) {
    const card = this.shadowRoot.querySelector("ha-card");
    card.addEventListener("click", () => this._moreInfo(this._clickId));
    const svg = this.shadowRoot.querySelector("svg.spark");
    if (svg) this._spark(hass, svg);
  }
  /* The last 30 minutes of the frame rate, read from the recorder at most once a minute. */
  async _spark(hass, svg) {
    const id = "sensor." + this._e("fps");
    if (!this._fpsAt || Date.now() - this._fpsAt > 60000) {
      this._fpsAt = Date.now();
      try {
        const r = await hass.callWS({ type: "history/history_during_period", entity_ids: [id], minimal_response: true,
          no_attributes: true, start_time: new Date(Date.now() - 30 * 60000).toISOString() });
        this._fpsPts = (r[id] || []).map((p) => num(p.s)).filter((v) => v != null);
      } catch (e) { this._fpsPts = []; }
    }
    const pts = (this._fpsPts || []).slice(-120);
    if (pts.length < 2 || !svg.isConnected) return;
    const max = Math.max(...pts, 1), min = Math.min(...pts, max - 1);
    const xy = pts.map((v, i) => [(i / (pts.length - 1)) * 300, 44 - ((v - min) / (max - min)) * 40]);
    const line = xy.map((p, i) => (i ? "L" : "M") + p[0].toFixed(1) + " " + p[1].toFixed(1)).join(" ");
    svg.innerHTML = `<defs><linearGradient id="ps5f" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#38e1ff" stop-opacity=".35"/><stop offset="1" stop-color="#38e1ff" stop-opacity="0"/></linearGradient>` +
      `<linearGradient id="ps5l" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#38e1ff"/><stop offset="1" stop-color="#8b5cf6"/></linearGradient></defs>` +
      `<path d="${line} L300 46 L0 46Z" fill="url(#ps5f)"/><path d="${line}" fill="none" stroke="url(#ps5l)" stroke-width="2" vector-effect="non-scaling-stroke"/>`;
  }
}

/* The latest trophies (image.<prefix>_trophy_history_1 … _10); retained at the broker, so shown while the console is off. */
class Ps5TrophyHistoryCard extends Ps5Card {
  static getStubConfig() { return { prefix: "ps5", count: 10 }; }
  getGridOptions() { return { columns: 6, rows: "auto", min_columns: 4 }; }
  getCardSize() { return 1 + Math.ceil((this._config && this._config.count || 10) * 0.9); }
  _ids() {
    const out = [];
    for (let i = 1; i <= Math.min(10, this._config.count || 10); i++) out.push("image." + this._e("trophy_history_" + i));
    return out.concat(this._hass ? this._gameIds() : []);
  }
  _css() {
    return `
.list{margin-top:12px;display:flex;flex-direction:column;gap:8px}
.t{display:flex;gap:12px;align-items:center;padding:8px;border-radius:14px;background:rgba(6,9,20,.45);border:1px solid rgba(148,163,255,.10);cursor:pointer}
.t:hover{border-color:rgba(148,163,255,.3)}
.t>img{width:46px;height:46px;border-radius:10px;object-fit:cover;flex-shrink:0;box-shadow:0 0 0 1px rgba(255,255,255,.08)}
.t .b{min-width:0;flex:1}
.t .n{font-weight:700;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.t .d{color:#8e9bc4;font-size:12px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.t .m{display:flex;align-items:center;gap:6px;color:#5c6890;font-size:11px;margin-top:2px;min-width:0}
.t .m img{width:16px;height:16px;border-radius:4px;flex-shrink:0}
.t .m span{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.t .g{width:10px;height:10px;border-radius:50%;flex-shrink:0;margin-right:4px}`;
  }
  _html(hass, t, L) {
    const rows = [];
    for (let i = 1; i <= Math.min(10, this._config.count || 10); i++) {
      const s = this._st("image." + this._e("trophy_history_" + i));
      if (!s || !s.attributes.trophy) continue;
      const a = s.attributes, g = a.game_entity && this._st(a.game_entity);
      const col = GRADE[a.grade] || GRADE.bronze;
      rows.push(`<div class="t" data-e="${esc(s.entity_id)}" title="${esc(a.grade || "")}"><img src="${esc(a.entity_picture)}" alt=""><div class="b">` +
        `<div class="n">${esc(a.trophy)}</div><div class="d">${esc(a.description || "")}</div>` +
        `<div class="m">${g && g.attributes.entity_picture ? `<img src="${esc(g.attributes.entity_picture)}" alt="">` : ""}<span>${esc(a.game || "")} · ${esc(ago(a.earned, t, L))}</span></div></div>` +
        `<i class="g" style="background:${col};box-shadow:0 0 10px ${col}"></i></div>`);
    }
    return `<ha-card><div class="in"><div class="head">${CUP}${esc(this._config.title || t.history)}</div>` +
      `<div class="list">${rows.join("") || `<div class="empty">${t.none}</div>`}</div></div></ha-card>`;
  }
  _after() {
    this.shadowRoot.querySelectorAll(".t").forEach((el) => el.addEventListener("click", () => this._moreInfo(el.dataset.e)));
  }
}

/* Every game entity (image.<prefix>_game_<key>): icon, trophy progress and play time.
   sort: recent (default), progress, played. count: how many, default all. */
class Ps5GamesCard extends Ps5Card {
  static getStubConfig() { return { prefix: "ps5", sort: "recent", count: 8 }; }
  getGridOptions() { return { columns: 12, rows: "auto", min_columns: 6 }; }
  _ids() { return this._hass ? this._gameIds() : []; }
  _css() {
    return `
.grid{margin-top:12px;display:grid;grid-template-columns:repeat(auto-fill,minmax(230px,1fr));gap:10px}
.g{display:flex;gap:12px;align-items:center;padding:9px;border-radius:14px;background:rgba(6,9,20,.45);border:1px solid rgba(148,163,255,.10);cursor:pointer;min-width:0}
.g:hover{border-color:rgba(148,163,255,.3)}
.g img{width:52px;height:52px;border-radius:11px;object-fit:cover;flex-shrink:0;box-shadow:0 0 0 1px rgba(255,255,255,.08)}
.g .b{min-width:0;flex:1}
.g .n{font-weight:700;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.g .m{color:#8e9bc4;font-size:12px;display:flex;gap:8px;white-space:nowrap}
.bar{height:5px;border-radius:3px;background:rgba(255,255,255,.07);margin-top:6px;overflow:hidden}
.bar div{height:100%;border-radius:3px;background:linear-gradient(90deg,#38e1ff,#8b5cf6)}
.bar.plat div{background:linear-gradient(90deg,#a5d8ff,#e0f2ff);box-shadow:0 0 8px #a5d8ff}
.p{font-size:10px;font-weight:800;letter-spacing:.08em;color:#0b1020;background:#a5d8ff;border-radius:999px;padding:1px 7px}`;
  }
  _html(hass, t) {
    const when = (a) => Math.max(a.last_played ? Date.parse(a.last_played) : 0, a.last_earned ? Date.parse(a.last_earned) : 0);
    const sorts = {
      recent: (x, y) => when(y.attributes) - when(x.attributes),
      progress: (x, y) => (y.attributes.progress || 0) - (x.attributes.progress || 0),
      played: (x, y) => (y.attributes.played_hours || 0) - (x.attributes.played_hours || 0),
    };
    const list = this._gameIds().map((id) => this._st(id)).filter((s) => s && s.attributes.name)
      .sort(sorts[this._config.sort] || sorts.recent).slice(0, this._config.count || 999);
    const cells = list.map((s) => {
      const a = s.attributes, plat = a.platinum_earned === true || a.platinum_earned === "true";
      const meta = [];
      if (a.played_hours != null) meta.push(dur(a.played_hours * 60) + " " + t.played);
      if (a.trophies) meta.push(`${a.earned || 0}/${a.trophies} ${CUP.replace('class="ico"', 'style="width:12px;height:12px;vertical-align:-1px"')}`);
      return `<div class="g" data-e="${esc(s.entity_id)}"><img src="${esc(a.entity_picture)}" alt=""><div class="b">` +
        `<div class="n">${esc(a.name)}</div><div class="m">${meta.join("<span>·</span>")}${plat ? ` <span class="p">PLAT</span>` : ""}</div>` +
        (a.trophies ? `<div class="bar${plat ? " plat" : ""}"><div style="width:${Math.max(0, Math.min(100, a.progress || 0))}%"></div></div>` : "") +
        `</div></div>`;
    });
    return `<ha-card><div class="in"><div class="head">${PAD}${esc(this._config.title || t.games)}<span class="r num">${list.length}</span></div>` +
      `<div class="grid">${cells.join("") || `<div class="empty">${t.nogames}</div>`}</div></div></ha-card>`;
  }
  _after() {
    this.shadowRoot.querySelectorAll(".g").forEach((el) => el.addEventListener("click", () => this._moreInfo(el.dataset.e)));
  }
}

const CARDS = [
  ["ps5-now-playing-card", Ps5NowPlayingCard, "PS5 now playing", "The running game with art, play time, trophies and frame rate; the last game when none runs."],
  ["ps5-trophy-history-card", Ps5TrophyHistoryCard, "PS5 trophy history", "The latest trophies with icons, also while the console is off."],
  ["ps5-games-card", Ps5GamesCard, "PS5 games", "Every game with icon, trophy progress and play time."],
];
window.customCards = window.customCards || [];
for (const [tag, cls, name, description] of CARDS) {
  if (!customElements.get(tag)) customElements.define(tag, cls);
  if (!window.customCards.some((c) => c.type === tag)) window.customCards.push({ type: tag, name, description, preview: true });
}
console.info("%c PS5-CARDS %c " + PS5_VERSION + " ", "background:#8b5cf6;color:#fff;font-weight:700", "background:#0b1020;color:#38e1ff");
