/* ps5-cards.js: Lovelace cards for the entities ps5-ha sends to Home Assistant.
 *
 *   custom:ps5-now-playing-card     the running game (or the last one), play time, trophies, frame rate
 *   custom:ps5-trophy-history-card  the latest trophies, also while the console is off
 *   custom:ps5-games-card           every game Home Assistant has an entity for
 *   custom:ps5-dashboard-card       the whole page: header, now playing, live values, temperatures, storage,
 *                                   play time and trophies, laid out like ps5-ha's own web page
 *
 * One file, no build step, no other card needed. Every card has a visual editor; `device` picks the console
 * (else `prefix`, default "ps5", the start of the entity IDs). A missing entity hides its part of the card.
 */
const PS5_VERSION = "0.9.1";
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
/* A long play time in weeks, days and hours: "6w 3d", "3d 18h", below a day as dur(); German says W and T. */
function span(min, l) {
  if (min == null) return "–";
  const h = Math.floor(Math.max(0, Math.round(min)) / 60), d = Math.floor(h / 24), w = Math.floor(d / 7), de = l === "de";
  return w ? w + (de ? "W " : "w ") + (d % 7) + (de ? "T" : "d") : d ? d + (de ? "T " : "d ") + (h % 24) + "h" : dur(min);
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
  else return fmtDate(iso);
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
:host([preview]) ha-card{max-height:340px;overflow:hidden}
`;
/* ps5-ha's own mark, as on its web page and the integration's icon. */
const MARK = `<svg width="30" height="30" viewBox="0 0 64 64"><defs><linearGradient id="ps5mk" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#38e1ff"/><stop offset="1" stop-color="#8b5cf6"/></linearGradient></defs><path d="M14 44l18-26 18 26" fill="none" stroke="url(#ps5mk)" stroke-width="7" stroke-linecap="round" stroke-linejoin="round"/><circle cx="32" cy="48" r="5" fill="url(#ps5mk)"/></svg>`;
const PAD = `<svg class="ico" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><rect x="2" y="6" width="20" height="12" rx="4"/><path d="M6 12h4M8 10v4"/><circle cx="16" cy="11" r="1"/><circle cx="18" cy="13" r="1"/></svg>`;
const CUP = `<svg class="ico" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><path d="M8 4h8v5a4 4 0 0 1-8 0zM8 6H5a3 3 0 0 0 3 4M16 6h3a3 3 0 0 1-3 4M12 13v4M8 20h8"/></svg>`;
const CLOCK = `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/></svg>`;
const CAL = `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><rect x="3" y="5" width="18" height="16" rx="2"/><path d="M3 10h18M8 3v4M16 3v4"/></svg>`;

/* What a row of the games table shows beyond the plain attributes. A game of the console carries its grades
   and latest trophy itself; one that only the account has carries the list of its trophies (trophy_list, from
   ps5-ha 0.40), and both come out of that list. Play time is the longer of the console's and the account's. */
function gameRow(a) {
  const tl = a.trophy_list || {}, list = tl.trophies || [], base = tl.icon_base || "", grades = {};
  /* A game from the account alone carries zeros for its grades: then the list counts. */
  const own = GRADES.some((g) => a[g] > 0);
  GRADES.forEach((g) => {
    grades[g] = own ? [a["earned_" + g] || 0, a[g] || 0] : [list.filter((x) => x.grade === g && x.earned).length, list.filter((x) => x.grade === g).length];
  });
  const icon = (x) => (x && x.icon ? base + x.icon : "");
  let lastTrophy = null;
  if (a.last_trophy) {
    const mine = list.find((x) => String(x.id) === String(a.last_id));
    lastTrophy = { name: a.last_trophy, at: a.last_earned, grade: a.last_grade || (mine && mine.grade) || "", icon: icon(mine), own: true };
  } else {
    let newest = null;
    list.forEach((x) => { if (x.earned && x.earned_at && (!newest || Date.parse(x.earned_at) > Date.parse(newest.earned_at))) newest = x; });
    if (newest) lastTrophy = { name: newest.name, at: newest.earned_at, grade: newest.grade, icon: icon(newest), own: false };
  }
  /* The consoles a game is for; "PSPC" (the PC version of a PS5 game) is no console and never shows. */
  const id = a.title_id || "";
  const plats = String(a.platform || (id.startsWith("PPSA") ? "PS5" : id.startsWith("CUSA") ? "PS4" : "")).split(",").map((x) => x.trim()).filter((x) => x && x !== "PSPC");
  return { grades, lastTrophy, list, base, last: lastTrophy && lastTrophy.at ? Date.parse(lastTrophy.at) || 0 : 0,
    played: Math.max(a.played_hours || 0, a.account_played_hours || 0), sessions: a.account_sessions || a.sessions || 0,
    lastp: Date.parse(a.last_played || a.account_last_played || 0) || 0,
    platform: plats.join(","), plats };
}

class Ps5Card extends HTMLElement {
  /* Home Assistant sets this on a card shown in the "add card" dialog; the tall cards cut themselves short there. */
  set preview(on) { this.toggleAttribute("preview", !!on); }
  get preview() { return this.hasAttribute("preview"); }
  connectedCallback() {
    /* Older frontends set nothing: a card inside the picker is found by walking up through the shadow roots. */
    for (let n = this, i = 0; n && i < 12; i++) {
      const root = n.getRootNode && n.getRootNode(), host = root && root.host;
      if (host && host.tagName === "HUI-CARD-PICKER") { this.toggleAttribute("preview", true); break; }
      n = host;
    }
  }
  setConfig(config) {
    this._config = Object.assign({ prefix: "ps5" }, config || {});
    this._sig = null;
    if (this._hass) this.hass = this._hass;
  }
  set hass(hass) {
    this._hass = hass;
    if (!this._config) return;
    this._prefix = devicePrefix(hass, this._config);
    setLocale(hass);
    /* `off: hide` takes the card away while the console is off: ps5-ha's sensors are unavailable then. */
    this.style.display = this._config.off === "hide" && !ok(hass.states["binary_sensor." + this._e("game_running")]) ? "none" : "";
    /* Draw again only when one of the card's entities changed, so animations and images stay calm. */
    const sig = this._ids().map((id) => { const s = hass.states[id]; return s ? s.last_updated : "-"; }).join("|") + lang(hass);
    if (sig === this._sig) return;
    this._sig = sig;
    if (!this.shadowRoot) this.attachShadow({ mode: "open" });
    this.shadowRoot.innerHTML = "<style>" + BASE_CSS + this._css() + "</style>" + this._html(hass, TEXT[lang(hass)], lang(hass));
    this._after(hass);
  }
  _e(suffix) { return (this._prefix || this._config.prefix) + "_" + suffix; }
  _st(id) { return this._hass.states[id]; }
  /* Entity IDs of every game entity: image.<prefix>_game_<key>, not the running game's art. */
  _gameIds() {
    const p = "image." + this._e("game_");
    return Object.keys(this._hass.states).filter((id) => id.startsWith(p) && id !== p + "art");
  }
  /* A game entity passes the card's `platforms` wish (["PS5"], ["PS4"]); every game passes without one. The
     platform comes from ps5-ha 0.30.0 as an attribute, else from the title ID; a game with neither is left out
     once a wish is set. */
  _onPlatform(s) {
    if (!(this._config.platforms || []).length) return true;
    const a = s.attributes, id = a.title_id || "";
    return String(a.platform || (id.startsWith("PPSA") ? "PS5" : id.startsWith("CUSA") ? "PS4" : "")).split(",").some((x) => listed(this._config, "platforms", x.trim()));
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
.tro .d{color:#8e9bc4;font-size:13px;overflow:hidden;display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical}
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
    if (!running && this._config.idle === "hide") return "";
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

    const part = (x) => listed(this._config, "parts", x);
    const badge = running ? `<span class="badge on"><i></i>${t.ingame}</span>` : `<span class="badge"><i></i>${consoleOn ? t.idle : t.off}</span>`;
    let h = (bg ? `<div class="art${bgIcon ? " icon" : ""}" style="background-image:url('${esc(bg)}')"></div>` : "") +
      `<div class="in"><div class="head">${PAD}${running ? t.now : t.last}<span class="r">${badge}</span></div>` +
      `<div class="title">${esc(name || "—")}</div>`;
    const sub = titleId || (gEnt && gEnt.attributes.title_id) || "";
    const lastPlayed = !running && gEnt && gEnt.attributes.last_played ? ago(gEnt.attributes.last_played, t, L) : "";
    const subText = [part("id") ? sub : "", lastPlayed].filter(Boolean).join(" · ");
    h += `<div class="sub">${esc(subText)}</div><div class="row">`;

    if (running) {
      const run = num((this._st("sensor." + this._e("play_run")) || {}).state);
      const today = num((this._st("sensor." + this._e("play_today")) || {}).state);
      const total = num((this._st("sensor." + this._e("play_total")) || {}).state);
      if (run != null && part("run")) h += `<div class="chip">${CLOCK}<div><span>${t.run}</span><b class="num">${dur(run)}</b></div></div>`;
      if (today != null && part("today")) h += `<div class="chip">${CAL}<div><span>${t.today}</span><b class="num">${dur(today)}</b></div></div>`;
      if (total != null && part("total")) h += `<div class="chip">${CLOCK}<div><span>${t.total}</span><b class="num">${dur(total * 60)}</b></div></div>`;
    } else if (gEnt && gEnt.attributes.played_hours != null && part("total")) {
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
    if (pr != null && part("trophies")) {
      const c = 2 * Math.PI * 22, f = Math.max(0, Math.min(1, pr / 100));
      h += `<div class="prog"><div class="ring"><svg viewBox="0 0 54 54"><circle cx="27" cy="27" r="22" fill="none" stroke="rgba(255,255,255,.08)" stroke-width="6"/>` +
        `<circle cx="27" cy="27" r="22" fill="none" stroke="url(#ps5g)" stroke-width="6" stroke-linecap="round" stroke-dasharray="${c.toFixed(1)}" stroke-dashoffset="${(c * (1 - f)).toFixed(1)}"/>` +
        `<defs><linearGradient id="ps5g" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#f5c542"/><stop offset="1" stop-color="#f472b6"/></linearGradient></defs></svg>` +
        `<div class="pct num">${Math.round(pr)}%</div></div><div><span class="lbl2">${t.trophies}</span>` +
        `<div><b class="num" style="font-size:19px">${tr.earned != null ? tr.earned : "–"}</b><span style="color:#8e9bc4"> / ${tr.trophies}</span></div>` +
        `<div class="grades">${GRADES.map((g) => `<span><i class="gdot" style="background:${GRADE[g]};box-shadow:0 0 6px ${GRADE[g]}"></i><b class="num">${tr["earned_" + g] || 0}</b><s>/${tr[g] || 0}</s></span>`).join("")}</div></div></div>`;
    }
    h += `</div>`;
    if (tr && tr.last_trophy && part("latest")) {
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
    if (running && fps != null && this._config.show_fps !== false && (part("fps") || part("curve"))) {
      h += (part("fps") ? `<div class="fps"><div class="big num">${Math.round(fps)}</div><span>${t.fps}</span></div>` : "") +
        (part("curve") ? `<svg class="spark" viewBox="0 0 300 46" preserveAspectRatio="none"></svg>` : "");
    }
    return `<ha-card>${h}</div></ha-card>`;
  }
  _after(hass) {
    const card = this.shadowRoot.querySelector("ha-card");
    if (!card) return;
    card.addEventListener("click", () => this._moreInfo(this._clickId));
    const svg = this.shadowRoot.querySelector("svg.spark");
    if (svg) this._spark(hass, svg);
  }
  /* The frame rate of the last 30 minutes (fps_minutes), read from the recorder at most once a minute. */
  async _spark(hass, svg) {
    const id = "sensor." + this._e("fps");
    if (!this._fpsAt || Date.now() - this._fpsAt > 60000) {
      this._fpsAt = Date.now();
      try {
        const r = await hass.callWS({ type: "history/history_during_period", entity_ids: [id], minimal_response: true,
          no_attributes: true, start_time: new Date(Date.now() - (parseInt(this._config.fps_minutes, 10) || 30) * 60000).toISOString() });
        this._fpsPts = (r[id] || []).map((p) => num(p.s)).filter((v) => v != null);
      } catch (e) { this._fpsPts = []; }
    }
    const pts = thin(this._fpsPts || []);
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
      if (g && !this._onPlatform(g)) continue;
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
    const list = this._gameIds().map((id) => this._st(id)).filter((s) => s && s.attributes.name && this._onPlatform(s))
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

/* ---- the device choice, the editors' forms and the whole-page card ---- */

/* The start of a console's entity IDs, from the device picked in the editor: what stands between
   "binary_sensor." and "_game_running" on that device. Without a device: `prefix`, else "ps5". */
/* A card's list (sections, columns, games, platforms) with its <list>_mode: "only" shows the ticked ones, "except"
   all but them. An empty list lets everything pass; `empty` says otherwise where a card needs it. */
function listed(cfg, list, value, empty) {
  const l = cfg[list] || [];
  if (!l.length) return empty === undefined ? true : empty;
  return cfg[list + "_mode"] === "except" ? !l.includes(value) : l.includes(value);
}
function devicePrefix(hass, cfg) {
  const ents = hass.entities || {};
  const hit = cfg.device && Object.keys(ents).find((id) => ents[id].device_id === cfg.device &&
    id.startsWith("binary_sensor.") && id.endsWith("_game_running"));
  return hit ? hit.slice(14, -13) : cfg.prefix || "ps5";
}
/* At most 120 points of a curve, evenly picked. */
function thin(a) {
  const step = Math.ceil(a.length / 120);
  return step > 1 ? a.filter((_, i) => i % step === 0 || i === a.length - 1) : a;
}
/* Numeric history of some entities over the last minutes, from the recorder. */
async function history(hass, ids, minutes, end) {
  const out = {};
  try {
    /* end: the curves of the minutes before that moment, for a console that is off. */
    const query = { type: "history/history_during_period", entity_ids: ids, minimal_response: true,
      no_attributes: true, start_time: new Date((end || Date.now()) - minutes * 60000).toISOString() };
    if (end) query.end_time = new Date(end).toISOString();
    const r = await hass.callWS(query);
    ids.forEach((id) => { out[id] = thin((r[id] || []).map((p) => num(p.s)).filter((v) => v != null)); });
  } catch (e) { /* no recorder: the curves stay empty */ }
  return out;
}
function heat(t) { return t >= 85 ? "#f87171" : t >= 70 ? "#fbbf24" : t >= 55 ? "#a78bfa" : "#38e1ff"; }
function fix(v, d) { return v == null ? "–" : v.toFixed(d); }

/* Dates as the user set them in Home Assistant's profile: by language, by the browser ("system") or in a fixed
   order of day, month and year; in the server's time zone when that is chosen. */
let LOCALE = null;
function setLocale(hass) {
  LOCALE = hass && hass.locale ? Object.assign({ server_tz: hass.config && hass.config.time_zone }, hass.locale) : null;
}
function fmtDate(iso) {
  if (!iso) return "";
  const lc = LOCALE || {}, how = lc.date_format || "language", opt = { year: "numeric", month: "numeric", day: "numeric" };
  if (lc.time_zone === "server" && lc.server_tz) opt.timeZone = lc.server_tz;
  const fmt = new Intl.DateTimeFormat(how === "system" ? undefined : lc.language || "en", opt), d = new Date(iso);
  const order = { DMY: ["day", "month", "year"], MDY: ["month", "day", "year"], YMD: ["year", "month", "day"] }[how];
  if (!order) return fmt.format(d);
  const parts = fmt.formatToParts(d), sep = (parts.find((p) => p.type === "literal") || { value: "/" }).value;
  return order.map((k) => (parts.find((p) => p.type === k) || {}).value).join(sep);
}

Object.assign(TEXT.en, {
  live: "Live", temps: "Temperatures", storage: "Storage", playtime: "Play time", games: "Games", offline: "PS5 is off", since: "since", valuesfrom: "values from", platform: "Platform", fall: "All", fmissing: "Only trophies still to earn", allearned: "Every trophy of this game is earned.", fstate: { all: "All", done: "100%", open: "Started", none: "Not started", played: "Played" }, ofplayers: "of players", nolist: "The trophy list comes with \"Use the account\" on ps5-ha’s web page.", free: "free", absent: "not connected", ext: "Extended",
  game: "Game", playedH: "Played", sessions: "Sessions", per: "Per session", lastp: "Last played", progress: "Progress",
  earned: "Earned", lasttr: "Last trophy", changed: "Changed", up: "up", firmware: "firmware", page: "Console page",
  level: "Level", total: "in total", ngames: "games", offline: "offline", last3h: "last 3 hours", rails: "Power rails", cores: "logical cores", of: "of",
  tile: { temperature: "Temperature", power: "Power", cpu_load: "CPU load", fan: "Fan", gpu_clock: "GPU clock", gpu_power: "GPU power" },
  temp: { temp_cpu: "CPU", temp_soc_max: "SoC hottest", temp_soc_avg: "SoC average" },
  disk: { free_space: "Internal", free_ext: "Extended storage", free_usb: "USB" },
  col: { platform: "Platform", trophies: "Trophies", grades: "Trophies by grade", last: "Latest trophy", played: "Play time", sessions: "Sessions", lastp: "Last played" },
  offopt: { keep: "Show the last values", hide: "Hide", shrink: "Shrink to one line" },
  mode: { only: "Show only the ticked ones", except: "Show all except the ticked ones" },
  part: { id: "Title ID", run: "Playing for", today: "Today", total: "In total", trophies: "Trophy progress", latest: "Latest trophy", fps: "Frame rate", curve: "Frame rate curve" },
  form: { device: "PS5 (ps5-ha)", off: "While the PS5 is off", columns: "Columns of the games table (none ticked: all)", account: "Account in the header from", psn_device: "Device of the PlayStation Network integration", sections: "Boxes (none ticked: all but the trophy history)", games: "Games (empty: all)", platforms: "Platforms (none ticked: all)",
    sections_mode: "Boxes", columns_mode: "Columns", games_mode: "Games", platforms_mode: "Platforms",
    parts_mode: "Parts", parts: "Parts of the card (none ticked: all)", blocks_mode: "Blocks", blocks: "Blocks below the row (none ticked: both)",
    trophy_sort: "Sort trophies by", idle: "While no game runs", fps_minutes: "Frame rate curve", count: "Number", sort: "Sort by", title: "Title" },
  help: { account: "ps5-ha sends the account itself once \"Use the account\" is on at its web page.", psn_device: "Only for \"PlayStation Network integration\" above.", games: "The game entities, image.…_game_…" },
  opt: { games: "Games (play time and trophies)", mqtt: "ps5-ha (MQTT)", integration: "PlayStation Network integration", none: "Do not show", now: "Now playing", live: "Live", temps: "Temperatures", cpu: "CPU and power rails (extended values)", storage: "Storage", playtime: "Play time", trophies: "Trophies",
    history: "Trophy history", progress: "Progress", recent: "Most recent", name: "Name", played: "Play time",
    last: "Show the last game", hide: "Hide the box", 10: "10 minutes", 30: "30 minutes", 60: "1 hour", 180: "3 hours" },
});
Object.assign(TEXT.de, {
  live: "Live", temps: "Temperaturen", storage: "Speicher", playtime: "Spielzeit", games: "Spiele", offline: "PS5 ist aus", since: "seit", valuesfrom: "Werte von", platform: "Plattform", fall: "Alle", fmissing: "Nur fehlende Trophäen", allearned: "Alle Trophäen dieses Spiels sind geholt.", fstate: { all: "Alle", done: "100 %", open: "Angefangen", none: "Nicht begonnen", played: "Gespielt" }, ofplayers: "der Spieler", nolist: "Die Trophäen-Liste kommt mit \"Use the account\" auf der Webseite von ps5-ha.", free: "frei", absent: "nicht angesteckt", ext: "Erweitert",
  game: "Spiel", playedH: "Gespielt", sessions: "Sitzungen", per: "Je Sitzung", lastp: "Zuletzt gespielt", progress: "Fortschritt",
  earned: "Erhalten", lasttr: "Letzte Trophäe", changed: "Geändert", up: "läuft seit", firmware: "Firmware", page: "Seite der Konsole",
  level: "Level", total: "insgesamt", ngames: "Spiele", offline: "aus", last3h: "letzte 3 Stunden", rails: "Stromschienen", cores: "logische Kerne", of: "von",
  tile: { temperature: "Temperatur", power: "Leistung", cpu_load: "CPU-Last", fan: "Lüfter", gpu_clock: "GPU-Takt", gpu_power: "GPU-Leistung" },
  temp: { temp_cpu: "CPU", temp_soc_max: "SoC heißester", temp_soc_avg: "SoC Mittel" },
  disk: { free_space: "Intern", free_ext: "Erweiterter Speicher", free_usb: "USB" },
  col: { platform: "Plattform", trophies: "Trophäen", grades: "Trophäen nach Stufe", last: "Neueste Trophäe", played: "Spielzeit", sessions: "Starts", lastp: "Zuletzt gespielt" },
  offopt: { keep: "Letzte Werte zeigen", hide: "Ausblenden", shrink: "Auf eine Zeile verkleinern" },
  mode: { only: "Nur die angehakten zeigen", except: "Alle außer den angehakten zeigen" },
  part: { id: "Title ID", run: "Am Stück", today: "Heute", total: "Insgesamt", trophies: "Trophäen-Fortschritt", latest: "Neueste Trophäe", fps: "Bildrate", curve: "Bildraten-Kurve" },
  form: { device: "PS5 (ps5-ha)", off: "Wenn die PS5 aus ist", columns: "Spalten der Spiele-Tabelle (keine angehakt: alle)", account: "Konto in der Kopfzeile aus", psn_device: "Gerät der PlayStation-Network-Integration", sections: "Kästen (keiner angehakt: alle außer Trophäen-Verlauf)", games: "Spiele (leer: alle)", platforms: "Plattformen (keine angehakt: alle)",
    sections_mode: "Kästen", columns_mode: "Spalten", games_mode: "Spiele", platforms_mode: "Plattformen",
    parts_mode: "Teile", parts: "Teile der Karte (keiner angehakt: alle)", blocks_mode: "Blöcke", blocks: "Blöcke unter der Zeile (keiner angehakt: beide)",
    trophy_sort: "Trophäen sortieren nach", idle: "Ohne laufendes Spiel", fps_minutes: "FPS-Kurve", count: "Anzahl", sort: "Sortieren nach", title: "Titel" },
  help: { account: "ps5-ha sendet das Konto selbst, sobald auf seiner Webseite \"Use the account\" an ist.", psn_device: "Nur für \"PlayStation-Network-Integration\" oben.", games: "Die Spiel-Entitäten, image.…_game_…" },
  opt: { games: "Spiele (Spielzeit und Trophäen)", mqtt: "ps5-ha (MQTT)", integration: "PlayStation-Network-Integration", none: "Nicht anzeigen", now: "Läuft gerade", live: "Live", temps: "Temperaturen", cpu: "CPU und Stromschienen (erweiterte Werte)", storage: "Speicher", playtime: "Spielzeit", trophies: "Trophäen",
    history: "Trophäen-Verlauf", progress: "Fortschritt", recent: "Zuletzt", name: "Name", played: "Spielzeit",
    last: "Letztes Spiel zeigen", hide: "Kasten ausblenden", 10: "10 Minuten", 30: "30 Minuten", 60: "1 Stunde", 180: "3 Stunden" },
});

/* The editors: Home Assistant draws them from these forms, in the language of its interface. */
const uiText = () => { const h = document.querySelector("home-assistant"); return TEXT[lang(h && h.hass)]; };
const F_DEVICE = { name: "device", selector: { device: { filter: [{ integration: "mqtt", manufacturer: "Sony Interactive Entertainment" }, { integration: "ha_ps5" }] } } };
const F_GAMES_LIST = { name: "games", selector: { entity: { multiple: true, filter: [{ domain: "image", integration: "mqtt" }, { domain: "image", integration: "ha_ps5" }] } } };
/* labels: the name of another set of labels in TEXT than "opt", where a value means something else there. */
const pick = (name, values, more, labels) => ({ name, selector: { select: Object.assign({ mode: "dropdown",
  options: values.map((v) => ({ value: String(v), label: uiText()[labels || "opt"][v] || String(v) })) }, more) } });
const form = (fields) => () => ({ schema: fields().flat(), computeLabel: (s) => uiText().form[s.name] || s.name,
  computeHelper: (s) => uiText().help[s.name] });
const F_IDLE = () => pick("idle", ["last", "hide"]);
const F_FPS = () => pick("fps_minutes", [10, 30, 60, 180]);
/* Every list comes with its mode, right above it: only the ticked ones, or all but them. */
const F_MODE = (list) => pick(list + "_mode", ["only", "except"], null, "mode");
const F_PLATFORMS = () => [F_MODE("platforms"), pick("platforms", ["PS5", "PS4", "PS3"], { multiple: true, mode: "list" })];
const F_COLUMNS = () => [F_MODE("columns"), pick("columns", GAME_COLUMNS, { multiple: true, mode: "list" }, "col")];
const F_GAMES = [F_MODE("games"), F_GAMES_LIST];
const F_SECTIONS = () => [F_MODE("sections"), pick("sections", SECTIONS, { multiple: true, mode: "list" })];
/* What a card does while the console is off; only the boxes of the whole page can shrink to a line. */
const F_OFF = (shrink) => pick("off", shrink ? ["keep", "hide", "shrink"] : ["keep", "hide"], null, "offopt");
const NOW_PARTS = ["id", "run", "today", "total", "trophies", "latest", "fps", "curve"];
Ps5NowPlayingCard.getConfigForm = form(() => [F_DEVICE, F_OFF(), F_IDLE(), F_FPS(),
  F_MODE("parts"), pick("parts", NOW_PARTS, { multiple: true, mode: "list" }, "part")]);
Ps5TrophyHistoryCard.getConfigForm = form(() => [F_DEVICE, F_PLATFORMS(), { name: "count", selector: { number: { min: 1, max: 10, mode: "slider" } } },
  { name: "title", selector: { text: {} } }]);
Ps5GamesCard.getConfigForm = form(() => [F_DEVICE, F_PLATFORMS(), pick("sort", ["recent", "progress", "played"]),
  { name: "count", selector: { number: { min: 1, max: 50, mode: "box" } } }, { name: "title", selector: { text: {} } }]);

const SECTIONS = ["now", "live", "temps", "cpu", "storage", "games", "history"];
/* The columns of the games table besides the game itself; `columns` in a card's config picks some of them. */
const GAME_COLUMNS = ["platform", "trophies", "grades", "last", "played", "sessions", "lastp"];
const svg = (p, s) => `<svg viewBox="0 0 24 24" width="${s || 16}" height="${s || 16}" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">${p}</svg>`;
const I = {
  ps5: '<path d="M7 3c-1.5 3-2 9-1.5 14.5L6 21h3l.5-4M17 3c1.500 3 2 9 1.500 14.500L18 21h-3l-.5-4"/><path d="M9.500 6h5v11h-5z"/>',
  live: '<path d="M3 12h4l2-6 4 12 2-6h6"/>',
  temperature: '<path d="M10 14V5a2 2 0 1 1 4 0v9a4 4 0 1 1-4 0z"/>',
  power: '<path d="M13 2 4 14h7l-1 8 9-12h-7z"/>',
  cpu_load: '<rect x="6" y="6" width="12" height="12" rx="2"/><path d="M9 2v4M15 2v4M9 18v4M15 18v4M2 9h4M2 15h4M18 9h4M18 15h4"/>',
  fan: '<circle cx="12" cy="12" r="2"/><path d="M12 10c0-4 1-7 4-7s2 5-2 7M14 12c4 0 7 1 7 4s-5 2-7-2M12 14c0 4-1 7-4 7s-2-5 2-7M10 12c-4 0-7-1-7-4s5-2 7 2"/>',
  gpu_clock: '<circle cx="12" cy="13" r="8"/><path d="M12 13V9M9 2h6"/>',
  gpu_power: '<rect x="2" y="7" width="20" height="10" rx="2"/><path d="M6 11h3M6 13h3M14 10v4M17 10v4"/>',
  storage: '<rect x="3" y="4" width="18" height="7" rx="2"/><rect x="3" y="13" width="18" height="7" rx="2"/><path d="M7 7.500h.01M7 16.500h.01"/>',
  playtime: '<path d="M6 2h12M6 22h12M7 2c0 5 10 5 10 10S7 17 7 22M17 2c0 5-10 5-10 10s10 5 10 10"/>',
  trophies: '<path d="M8 4h8v5a4 4 0 0 1-8 0zM8 6H5a3 3 0 0 0 3 4M16 6h3a3 3 0 0 1-3 4M12 13v4M8 20h8"/>',
};
/* key, unit, decimals, full scale of the ring, colour (null: by temperature) */
const TILES = [["temperature", "°C", 0, 100, null], ["power", "W", 1, 250, "#f472b6"], ["cpu_load", "%", 0, 100, "#38e1ff"],
  ["fan", "%", 0, 100, "#34d399"], ["gpu_clock", "MHz", 0, 2500, "#8b5cf6"], ["gpu_power", "W", 1, 200, "#fbbf24"]];
const TEMPS = [["temp_cpu", "#f472b6"], ["temp_soc_max", "#fbbf24"], ["temp_soc_avg", "#38e1ff"]];

const DASH_CSS = `
ha-card{cursor:default;background:#060914;background-image:radial-gradient(60% 50% at 5% 0%,rgba(37,72,170,.42),transparent 70%),radial-gradient(55% 45% at 100% 15%,rgba(91,33,182,.40),transparent 70%),radial-gradient(50% 40% at 45% 110%,rgba(14,116,144,.32),transparent 70%)}
.wrap{max-width:1360px;margin:0 auto;padding:24px 22px 10px}
header{display:flex;align-items:center;gap:14px;flex-wrap:wrap;margin-bottom:22px}
.logo{width:52px;height:52px;border-radius:16px;background:#0b1020;display:grid;place-items:center;color:#7dd3fc;box-shadow:0 0 0 1px rgba(148,163,255,.12),0 10px 40px -10px rgba(56,225,255,.45)}
.brand b{display:block;font-size:22px;font-weight:800;letter-spacing:-.02em}
.brand span{color:#8e9bc4;font-size:13px}
.sp{flex:1}
.chip{display:inline-flex;align-items:center;gap:6px;padding:6px 11px;border-radius:10px;background:rgba(255,255,255,.035);border:1px solid rgba(148,163,255,.12);color:#8e9bc4;font-size:12px;text-decoration:none}
.chip b{color:#e7ecff;font-weight:600;font-family:ui-monospace,Consolas,monospace}
.pill{display:inline-flex;align-items:center;gap:11px;padding:6px 14px 6px 7px;border-radius:999px;background:rgba(18,24,44,.78);border:1px solid rgba(148,163,255,.12);cursor:pointer;font-size:12px;color:#8e9bc4}
.pill img{width:30px;height:30px;border-radius:50%;object-fit:cover}
.pill .nm{color:#e7ecff;font-weight:700;font-size:13px}
.pill .lv{display:block;width:140px;height:4px;border-radius:2px;background:rgba(255,255,255,.08);margin-top:4px;overflow:hidden}
.pill .lv i{display:block;height:100%;background:linear-gradient(135deg,#38e1ff,#8b5cf6)}
.pill .on{width:9px;height:9px;border-radius:50%;background:#5c6890}.pill .on.y{background:#34d399;box-shadow:0 0 8px #34d399}
.g2{display:grid;gap:18px;grid-template-columns:1fr 1fr;margin-bottom:18px}
.g2.solo{grid-template-columns:1fr}
.wrap[data-off="hide"] .g2,.wrap[data-off="shrink"] .g2{grid-template-columns:1fr}
.wrap[data-off="hide"] :is(#live,#temps,#cpu,#storage),.wrap[data-off="shrink"] :is(#live,#temps,#cpu,#storage){display:none}
.wrap[data-off="hide"] .g2:not(:has(#now)),.wrap[data-off="shrink"] .g2:not(:has(#now)){display:none}
#offbar{display:flex;align-items:center;gap:10px;padding:10px 16px;margin-bottom:18px;border-radius:14px;background:rgba(18,24,44,.78);border:1px solid rgba(148,163,255,.12);color:#8e9bc4;font-size:13px}
#offbar:empty{display:none}#offbar b{color:#e7ecff}.bare #offbar{margin:0}
.od{width:9px;height:9px;border-radius:50%;background:#5c6890}
.chip.offc{color:#fbbf24;border-color:rgba(251,191,36,.3)}
.g2>*{min-width:0}
@container (max-width:1000px){.g2{grid-template-columns:1fr}}
.card{background:rgba(18,24,44,.78);border:1px solid rgba(148,163,255,.12);border-radius:22px;padding:20px;margin-bottom:18px;box-shadow:0 20px 60px -30px rgba(0,0,0,.8),inset 0 1px 0 rgba(255,255,255,.04)}
.g2 .card{margin-bottom:0}
h2{margin:0 0 14px;font-size:13px;letter-spacing:.14em;text-transform:uppercase;color:#8e9bc4;font-weight:700;display:flex;align-items:center;gap:10px}
h2 svg{color:#38e1ff;opacity:.85;flex-shrink:0}
h2 small{letter-spacing:0;text-transform:none;font-weight:500;color:#5c6890}
.tiles{display:grid;grid-template-columns:repeat(3,1fr);gap:14px}
@container (max-width:560px){.tiles{grid-template-columns:repeat(2,1fr)}}
.tile{background:rgba(255,255,255,.035);border:1px solid rgba(148,163,255,.12);border-radius:18px;padding:14px 14px 10px;display:grid;grid-template-columns:64px 1fr;gap:12px;align-items:center;overflow:hidden;cursor:pointer;min-width:0}
.ring{width:64px;height:64px}
.ring circle{fill:none;stroke-width:7}
.ring .tr{stroke:rgba(255,255,255,.06)}
.ring .va{stroke-linecap:round;transition:stroke-dashoffset .8s cubic-bezier(.2,.8,.2,1)}
.tile .lb{color:#8e9bc4;font-size:12px;white-space:nowrap;display:flex;align-items:center;gap:6px}
.tile .lb svg{color:#38e1ff;flex-shrink:0}
.tile .vl{font-size:22px;font-weight:800;letter-spacing:-.01em;white-space:nowrap}
.tile .vl small{font-size:12px;color:#8e9bc4;font-weight:600;margin-left:3px}
svg.sp2{grid-column:1/-1;height:34px;width:100%;margin-top:2px;display:block}
.tsum{display:grid;grid-template-columns:repeat(3,1fr);gap:10px}
.tsum div{padding:12px;border-radius:14px;background:rgba(255,255,255,.035);border:1px solid rgba(148,163,255,.12);cursor:pointer}
.tsum span{display:block;color:#8e9bc4;font-size:12px}
.tsum b{font-size:22px}
svg.tch{display:block;width:100%;height:110px;margin-top:14px}
.cap{color:#5c6890;font-size:11px;margin-top:4px}
.disk{display:flex;justify-content:space-between;align-items:center;padding:14px;border-radius:16px;background:rgba(255,255,255,.035);border:1px solid rgba(148,163,255,.12);margin-bottom:12px;cursor:pointer}
.disk:last-child{margin-bottom:0}
.disk span{color:#8e9bc4;font-size:12px}
.disk b{font-size:18px}
.scroll{overflow-x:auto}
table{width:100%;border-collapse:collapse;font-size:13px}
th{color:#5c6890;font-weight:600;text-align:left;font-size:11px;letter-spacing:.08em;text-transform:uppercase;padding:0 8px 8px;white-space:nowrap}
td{padding:8px;border-top:1px solid rgba(148,163,255,.12);white-space:nowrap}
td.r,th.r{text-align:right}
tr[data-e]{cursor:pointer}
tr[data-e]:hover td,tr[data-g]:hover td{background:rgba(255,255,255,.025)}
tr[data-g],th[data-s]{cursor:pointer}th[data-s]:hover{color:#e7ecff}
.fr{display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-bottom:12px}.fs{width:12px}
.fc{border:1px solid rgba(148,163,255,.12);background:rgba(255,255,255,.04);color:#8e9bc4;padding:5px 12px;border-radius:999px;cursor:pointer;font:inherit;font-size:12px}
.fc.ic{padding:4px 10px;display:inline-flex;align-items:center}.fc.ic svg{stroke-dasharray:2.6 2.2}
.fc.on{color:#06101f;background:linear-gradient(135deg,#38e1ff,#8b5cf6);border-color:transparent;font-weight:700}
.bar.full .tk i{background:linear-gradient(90deg,#a5d8ff,#e0f2ff);box-shadow:0 0 8px #a5d8ff}
.bar.pl .tk i{background:linear-gradient(90deg,#f5c542,#f472b6)}
.bar.wide{min-width:170px}.bar.wide .tk{height:20px;border-radius:10px;position:relative}.bar.wide .tk i{height:100%;border-radius:10px}
.bar.wide span{position:absolute;inset:0;display:grid;place-items:center;font-size:11px;font-weight:700;color:#fff;text-shadow:0 1px 2px rgba(0,0,0,.8)}
.bar.wide.full span{color:#0b1020;text-shadow:none}
.cups{display:flex;gap:4px}
.cup{display:inline-flex;align-items:center;gap:3px;padding:1px 6px;border-radius:999px;font-size:11px;background:color-mix(in srgb,var(--g) 12%,transparent);border:1px solid color-mix(in srgb,var(--g) 35%,transparent)}
.cup i{width:6px;height:6px;border-radius:50%;background:var(--g);flex-shrink:0}.cup u{text-decoration:none;color:#5c6890}
.cup.zero{opacity:.4}.cup.none{visibility:hidden}
.cup.all{background:color-mix(in srgb,var(--g) 30%,transparent);box-shadow:0 0 8px color-mix(in srgb,var(--g) 45%,transparent)}.cup.all u{color:inherit}
.pf{font-size:10px;font-weight:900;letter-spacing:.04em;padding:3px 7px;border-radius:6px;font-style:italic;margin-right:4px}
.pf.PS5{background:#fff;color:#0b1020}.pf.PS4{background:#1d4ed8;color:#fff}.pf.PS3{background:#111;color:#e5e7eb;border:1px solid #444}.pf.o{background:rgba(142,155,196,.2);color:#8e9bc4}
.tc{display:flex;align-items:center;gap:8px;white-space:normal;max-width:260px}.tc img{width:28px;height:28px;border-radius:6px;flex-shrink:0}
tr.tl td{white-space:normal;border-top:0;padding-top:0}
.tg{display:grid;grid-template-columns:repeat(auto-fill,minmax(280px,1fr));gap:8px;padding:2px 0 12px}
.tt{display:flex;gap:10px;align-items:center;padding:8px;border-radius:12px;background:rgba(6,9,20,.45);border:1px solid rgba(148,163,255,.12)}
.tt.no{opacity:.45}.tt img{width:44px;height:44px;border-radius:9px;flex-shrink:0}
.tt .n{font-weight:700}.tt .d{color:#8e9bc4;font-size:12px}.tt .m,.tg>.m{color:#5c6890;font-size:11px;margin-top:2px}
.gc{display:flex;align-items:center;gap:10px;white-space:normal;min-width:180px}
.gc img{width:40px;height:40px;border-radius:9px;object-fit:cover;flex-shrink:0;background:rgba(255,255,255,.04)}
.gc small,.tc small{display:block;color:#5c6890;font-size:12px;font-family:ui-monospace,Consolas,monospace}
.tc{display:flex;align-items:center;gap:10px;white-space:normal}
.tc img{width:30px;height:30px;border-radius:6px;object-fit:cover;flex-shrink:0}
.tc small{font-family:inherit}
.bar{display:flex;align-items:center;gap:12px;min-width:170px}
.bar .tk{flex:1;height:9px;border-radius:9px;background:rgba(255,255,255,.06);overflow:hidden}
.bar .tk i{display:block;height:100%;border-radius:9px;background:linear-gradient(135deg,#38e1ff,#8b5cf6)}
.bar b{font-weight:600;min-width:52px;text-align:right}
.heat{display:grid;grid-template-columns:repeat(8,1fr);gap:6px;margin-top:12px}
.heat div{border-radius:10px;padding:8px 4px;text-align:center;font-size:12px;font-weight:700;color:#06101f;cursor:pointer}
.heat small{display:block;font-size:10px;font-weight:600;opacity:.75}
.cores{display:grid;grid-template-columns:repeat(8,1fr);gap:8px}
.core{height:76px;border-radius:12px;background:rgba(255,255,255,.035);border:1px solid rgba(148,163,255,.12);position:relative;overflow:hidden;display:flex;align-items:flex-end;justify-content:center;cursor:pointer}
.core i{position:absolute;left:0;right:0;bottom:0;background:linear-gradient(0deg,rgba(56,225,255,.75),rgba(139,92,246,.55));transition:height .7s}
.core span{position:relative;font-size:11px;font-weight:700;padding-bottom:6px;text-shadow:0 1px 4px rgba(0,0,0,.6)}
.rail{display:grid;grid-template-columns:minmax(70px,130px) 1fr 74px;gap:12px;align-items:center;font-size:13px;margin-bottom:10px;cursor:pointer}
.rail span{color:#8e9bc4}
.rail .tk{height:9px;border-radius:9px;background:rgba(255,255,255,.06);overflow:hidden}
.rail .tk i{display:block;height:100%;border-radius:9px;background:linear-gradient(90deg,#fbbf24,#f472b6)}
.rail b{text-align:right;font-weight:600}
.solo .disks{display:grid;grid-template-columns:repeat(3,1fr);gap:12px}
.solo .disks .disk{margin-bottom:0}
@container (max-width:700px){.solo .disks{grid-template-columns:1fr}}
ha-card{container-type:inline-size}
.pill{flex-wrap:wrap}
.pill .num{white-space:nowrap}
.heat,.cores{grid-template-columns:repeat(8,minmax(0,1fr))}
.disk.full{display:block}
.disk.full .top{display:flex;justify-content:space-between;align-items:baseline;gap:10px;flex-wrap:wrap}
.disk .tk{height:10px;border-radius:10px;background:rgba(255,255,255,.06);overflow:hidden;margin-top:9px}
.disk .tk i{display:block;height:100%;border-radius:10px;background:linear-gradient(135deg,#38e1ff,#8b5cf6)}
.bare{padding:0;max-width:none}
.bare header{margin:0;padding:16px 18px}
.bare .card{margin:0;border:0;border-radius:0;background:none;box-shadow:none}
.bare .g2{margin:0}
@container (max-width:560px){
.wrap{padding:16px 10px 4px}
.wrap.bare{padding:0}
.card{padding:16px 14px;border-radius:18px}
.tile{grid-template-columns:44px 1fr;gap:10px;padding:12px 10px 8px}
.ring{width:44px;height:44px}
.tile .lb{white-space:normal;font-size:11px}
.tile .vl{font-size:18px}
.tsum b{font-size:17px}
.tsum div{padding:10px 8px}
.heat div{font-size:11px;padding:6px 2px}
.heat small{font-size:9px}
.core{height:60px}
.core span{font-size:10px}
}
@container (max-width:700px){
table,tbody{display:block}
tr:first-child{display:none}
tr[data-g]{display:grid;grid-template-columns:minmax(0,1fr) auto;gap:10px 12px;align-items:center;padding:14px 12px;margin-bottom:10px;border-radius:16px;background:rgba(255,255,255,.03);border:1px solid rgba(148,163,255,.12)}
tr[data-g]:hover td{background:none}
tr[data-g] td{display:block;border:0;padding:0;white-space:normal;min-width:0}
tr[data-g] td:empty{display:none}
td.c-g{grid-column:1;order:1}td.c-pf{grid-column:2;justify-self:end;order:2}
td.c-tr{order:3}td.c-gr,td.c-pl{order:4}td.c-lt{order:5}td.c-se,td.c-lp{order:6}
td.c-g:last-child,td.c-g:only-child{grid-column:1/-1}
td.c-tr,td.c-lt{grid-column:1/-1}
td.c-gr{grid-column:1}
td.c-pl{grid-column:2;justify-self:end;display:flex!important;align-items:baseline;gap:6px}
td.c-pl:empty{display:none!important}
tr[data-g]:not(:has(td.c-pl)) td.c-gr{grid-column:1/-1}
td.c-se,td.c-lp{font-size:12px;color:#8e9bc4}
td.c-se{grid-column:1;text-align:left}td.c-lp{grid-column:2;justify-self:end}
td.c-se:last-child{grid-column:1/-1}
td.c-se[data-l]::before,td.c-lp[data-l]::before,td.c-pl[data-l]::before{content:attr(data-l) " ";color:#5c6890;font-size:10px;letter-spacing:.06em;text-transform:uppercase}
td.c-pl .bar{display:inline-flex;min-width:0;gap:0}td.c-pl .tk{display:none}td.c-pl .bar b{min-width:0;font-weight:800;font-size:15px;color:#e7ecff}
.bar,.bar.wide{min-width:0;width:100%}
.gc{min-width:0}.gc img{width:46px;height:46px;border-radius:11px}.gc b{font-size:15px}
.tc{max-width:none;padding:8px 10px;border-radius:12px;background:rgba(6,9,20,.45);border:1px solid rgba(148,163,255,.10)}
.cups{flex-wrap:wrap}.cup.none{display:none}
tr.tl{display:block}tr.tl td{display:block;padding:0 0 6px}
.tg{grid-template-columns:1fr}
}
#now:empty,#history:empty{display:none}`;

/* The whole page in one card, for a view of type "panel". `sections` chooses the boxes, `games` the game
   entities (empty: all), `psn_device` adds the PlayStation Network account to the header. */
class Ps5DashboardCard extends Ps5Card {
  static getStubConfig() { return {}; }
  getCardSize() { return 20; }
  getGridOptions() { return { columns: "full", rows: "auto" }; }
  setConfig(config) {
    this._config = Object.assign({ prefix: "ps5", trophy_sort: "progress" }, config || {});
    this._built = false;
    if (this._hass) this.hass = this._hass;
  }
  /* "games" is the one table that took over from "playtime" and "trophies": a config naming those still shows it. */
  _has(s) {
    const c = this._config, here = (x) => listed(c, "sections", x, x !== "history");
    return here(s) || (s === "games" && c.sections_mode !== "except" && (here("playtime") || here("trophies")));
  }
  set hass(hass) {
    this._hass = hass;
    if (!this._config) return;
    this._prefix = devicePrefix(hass, this._config);
    setLocale(hass);
    const L = lang(hass);
    /* The CPU box needs the per-core or per-rail sensors, which ps5-ha only sends with extended values. */
    const ext = this._has("cpu") && !!(this._list("cpu_core_").length || this._list("power_rail_").length);
    if (!this._built || this._L !== L || this._ext !== ext) { this._ext = ext; this._build(L); }
    this._kids.forEach((k) => { k.hass = hass; });
    const mine = "." + this._prefix + "_";
    const psn = this._psnIds();
    const sig = Object.keys(hass.states).filter((id) => id.includes(mine)).concat(Object.values(psn))
      .map((id) => (hass.states[id] || {}).last_updated).join("|");
    if (sig === this._sig) return;
    this._sig = sig;
    this._fill();
    if (!this._hAt || Date.now() - this._hAt > 60000) this._curves();
  }
  /* The account's entities by what they are (translation_key), whatever their IDs were named. */
  _psnIds() {
    const d = this._config.psn_device, ents = this._hass.entities || {}, out = {};
    if (d) Object.keys(ents).forEach((id) => { if (ents[id].device_id === d && ents[id].translation_key) out[ents[id].translation_key] = id; });
    return out;
  }
  _kid(tag, config, host) {
    const el = document.createElement(tag);
    el.setConfig(config);
    this.shadowRoot.getElementById(host).appendChild(el);
    this._kids.push(el);
  }
  _build(L) {
    const c = this._config, t = TEXT[L], box = (id, icon, title) => this._has(id) ? `<div class="card" id="${id}"><h2>${svg(I[icon || id])}${title}<small></small></h2><div class="bd"></div></div>` : "";
    if (!this.shadowRoot) {
      this.attachShadow({ mode: "open" });
      this.shadowRoot.addEventListener("click", (e) => {
        const at = (sel) => e.target.closest && e.target.closest(sel);
        const head = at("th[data-s]"), game = at("tr[data-g]"), el = at("[data-e]"), filter = at("button[data-f]");
        if (filter && this._gf) {
          /* A filter of the games table: "plat:PS4" or "state:done". */
          const at2 = filter.dataset.f.indexOf(":");
          this._gf[filter.dataset.f.slice(0, at2)] = filter.dataset.f.slice(at2 + 1);
          this._fill();
        } else if (head && this._gs) {
          /* A click on a heading of the games table sorts by it, a second one turns the order around. */
          const key = head.dataset.s;
          this._gs = { key, dir: this._gs.key === key ? -this._gs.dir : key === "name" || key === "platform" ? 1 : -1 };
          this._fill();
        } else if (game) {
          /* A click on a game opens its trophies below it. */
          this._open[game.dataset.g] = !this._open[game.dataset.g];
          this._fill();
        } else if (el) this._moreInfo(el.dataset.e);
      });
    }
    const hero = [this._has("now") ? `<div id="now"></div>` : "", box("live", "live", t.live)].filter(Boolean);
    const cpu = this._ext ? box("cpu", "cpu_load", "CPU") : "", disks = box("storage", "storage", t.storage);
    const mid = [box("temps", "temperature", t.temps), cpu || disks].filter(Boolean);
    const row = (cells, id) => cells.length ? `<div class="g2${cells.length < 2 ? " solo" : ""}" id="${id}">${cells.join("")}</div>` : "";
    this.shadowRoot.innerHTML = `<style>${BASE_CSS}${DASH_CSS}</style><ha-card><div class="wrap${c.bare ? " bare" : ""}">${c.bare && !c.head ? "" : "<header></header>"}<div id="offbar"></div>` +
      row(hero, "hero") + row(mid, "mid") + (cpu && disks ? row([disks], "low") : "") + box("games", "playtime", t.games) +
      (this._has("history") ? `<div id="history"></div>` : "") + `</div></ha-card>`;
    this._kids = [];
    const base = { device: c.device, prefix: c.prefix, platforms: c.platforms, platforms_mode: c.platforms_mode };
    if (this._has("now")) this._kid("ps5-now-playing-card", Object.assign({ idle: c.idle, fps_minutes: c.fps_minutes }, base), "now");
    if (this._has("history")) this._kid("ps5-trophy-history-card", Object.assign({ count: 10 }, base), "history");
    this._built = true; this._L = L; this._sig = null; this._html = {};
  }
  /* Writes a part of the page only when its text changed. */
  _set(sel, html) {
    if (this._html[sel] === html) return;
    this._html[sel] = html;
    const el = this.shadowRoot.querySelector(sel);
    if (el) el.innerHTML = html;
  }
  /* While the console is off and `off` is "keep" (the default), a sensor reads as it last did before. */
  _st(id) {
    const s = this._hass.states[id];
    return this._keep && s && !ok(s) && this._kept && this._kept[id] ? this._kept[id] : s;
  }
  /* The last values before the console went off, from the recorder: the quarter of an hour before its sensors
     turned unavailable. Without a recorder the tiles stay empty. */
  async _lastValues(end) {
    this._kept = {};
    const mine = "sensor." + this._prefix + "_", ids = Object.keys(this._hass.states).filter((id) => id.startsWith(mine));
    try {
      const r = await this._hass.callWS({ type: "history/history_during_period", entity_ids: ids,
        start_time: new Date(end - 15 * 60000).toISOString(), end_time: new Date(end).toISOString() });
      ids.forEach((id) => {
        const good = (r[id] || []).map((p) => ({ state: p.s != null ? p.s : p.state, attributes: p.a || p.attributes || {} }))
          .filter((p) => p.state != null && p.state !== "unavailable" && p.state !== "unknown").pop();
        if (good) this._kept[id] = Object.assign({ entity_id: id }, good);
      });
    } catch (e) { /* no recorder */ }
    this._html = {};
    this._curves();
  }
  _num(key) { return num((this._st("sensor." + this._e(key)) || {}).state); }
  /* The numbered sensors of a family, sensor.<prefix>_<base>0, 1, …, as far as they exist. */
  _list(base) {
    const out = [];
    for (let i = 0, s; (s = this._st("sensor." + this._e(base + i))); i++) out.push(s);
    return out;
  }
  _games() {
    return this._gameIds().filter((id) => listed(this._config, "games", id)).map((id) => this._st(id)).filter((s) => s && s.attributes.name && this._onPlatform(s));
  }
  _spark(key, color) {
    const h = (this._h || {})["sensor." + this._e(key)] || [];
    if (h.length < 2) return `<svg class="sp2"></svg>`;
    const min = Math.min(...h), span = Math.max(...h) - min || 1;
    const pts = h.map((v, i) => (i / (h.length - 1) * 200).toFixed(1) + "," + (31 - (v - min) / span * 26).toFixed(1)).join(" ");
    return `<svg class="sp2" viewBox="0 0 200 34" preserveAspectRatio="none"><defs><linearGradient id="s${key}" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${color}" stop-opacity=".35"/><stop offset="1" stop-color="${color}" stop-opacity="0"/></linearGradient></defs>` +
      `<polygon fill="url(#s${key})" points="0,34 ${pts} 200,34"/><polyline fill="none" stroke="${color}" stroke-width="1.8" stroke-linejoin="round" vector-effect="non-scaling-stroke" points="${pts}"/></svg>`;
  }
  async _curves() {
    this._hAt = Date.now();
    const id = (k) => "sensor." + this._e(k);
    const [a, b] = await Promise.all([
      this._has("live") ? history(this._hass, TILES.map((x) => id(x[0])), 60, this._keep && this._offAt) : {},
      this._has("temps") ? history(this._hass, TEMPS.map((x) => id(x[0])), 180, this._keep && this._offAt) : {}]);
    this._h = Object.assign({}, a, b);
    this._fill();
  }
  _fill() {
    const hass = this._hass, c = this._config, L = this._L, t = TEXT[L], e = (k) => "sensor." + this._e(k);
    const date = fmtDate;
    const power = hass.states["binary_sensor." + this._e("game_running")], running = (power || {}).state === "on";
    /* The console is off when ps5-ha's sensors are unavailable. `off` says what the boxes that need it do then:
       keep their last values, go, or shrink to one line. Boxes that live on without it (games, history) stay. */
    const off = !ok(power), offMode = off ? ({ hide: "hide", shrink: "shrink" }[c.off] || "keep") : "";
    this._offAt = off && power && power.last_changed ? Date.parse(power.last_changed) : 0;
    this._keep = offMode === "keep";
    if (this._keep && !this._kept) this._lastValues(this._offAt || Date.now());
    if (!off) this._kept = null;
    const wrap = this.shadowRoot.querySelector(".wrap"), since = this._offAt ? fmtDate(new Date(this._offAt).toISOString()) + " " + new Date(this._offAt).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" }) : "";
    if (wrap) wrap.dataset.off = offMode;
    const needs = ["live", "temps", "cpu", "storage"].some((x) => this._has(x)), lives = ["now", "games", "history"].some((x) => this._has(x));
    this.style.display = offMode === "hide" && needs && !lives ? "none" : "";
    this._set("#offbar", offMode === "shrink" && needs ? `<span class="od"></span><b>${t.offline}</b>${since ? `<span>${t.since} ${esc(since)}</span>` : ""}` : "");

    /* header: the console, its page, the account */
    const dev = (hass.devices || {})[c.device] || {};
    const up = this._num("uptime"), ip = this._st(e("ip_address"));
    const sub = [dev.model, dev.sw_version && t.firmware + " " + dev.sw_version, up != null && t.up + " " + dur(up / 60)].filter(Boolean).join(" · ");
    let hd = `<div class="logo">${MARK}</div><div class="brand"><b>${esc(dev.name_by_user || dev.name || "PS5")}</b><span>${esc(sub)}</span></div><span class="sp"></span>`;
    if (ok(ip)) hd += `<span class="chip">IP <b>${esc(ip.state)}</b></span>`;
    if (off) hd += `<span class="chip offc">${t.offline}${offMode === "keep" && since ? " · " + t.valuesfrom + " " + esc(since) : ""}</span>`;
    if (dev.configuration_url) hd += `<a class="chip" href="${esc(dev.configuration_url)}" target="_blank" rel="noopener">${t.page} ↗</a>`;
    const p = this._psnIds(), ps = (k) => this._st(p[k]) || { state: "", attributes: {} };
    const mode = c.account || (c.psn_device ? "integration" : "mqtt"), own = this._st("sensor." + this._e("psn_account"));
    if (mode === "mqtt" && ok(own)) {
      const o = own.attributes;
      hd += `<span class="pill" data-e="${esc(own.entity_id)}">${o.avatar ? `<img src="${esc(o.avatar)}" alt="">` : ""}<span><span class="nm">${esc(o.online_id || "PSN")}</span> · ${t.level} ${esc(own.state)}` +
        `<span class="lv"><i style="width:${num(o.progress) || 0}%"></i></span></span>` +
        `<span class="num">${GRADES.map((g) => `<i class="gdot" style="background:${GRADE[g]};margin-left:8px"></i>${esc(o[g])}`).join("")}</span></span>`;
    } else if (mode === "integration" && p.trophy_level) {
      const av = ps("avatar").attributes.entity_picture, online = ps("online_status").state;
      hd += `<span class="pill" data-e="${esc(p.trophy_level)}">${av ? `<img src="${esc(av)}" alt="">` : ""}<span><span class="nm">${esc(ok(ps("online_id")) ? ps("online_id").state : "PSN")}</span> · ${t.level} ${esc(ps("trophy_level").state)}` +
        `<span class="lv"><i style="width:${num(ps("trophy_level_progress").state) || 0}%"></i></span></span>` +
        `<span class="num">${GRADES.map((g) => `<i class="gdot" style="background:${GRADE[g]};margin-left:8px"></i>${esc(ps("earned_trophies_" + g).state)}`).join("")}</span>` +
        `<i class="on${online && online !== "offline" ? " y" : ""}" title="${esc(online)}"></i></span>`;
    }
    this._set("header", hd);
    const hero = this.shadowRoot.getElementById("hero");
    if (hero && this._has("now") && this._has("live")) hero.classList.toggle("solo", !running && c.idle === "hide");

    if (this._has("live")) {
      this._set("#live .bd", `<div class="tiles">` + TILES.map(([k, unit, d, full, col]) => {
        const v = this._num(k), color = col || heat(v || 0), r = 26, circ = 2 * Math.PI * r, f = Math.max(0, Math.min(1, (v || 0) / full));
        return `<div class="tile" data-e="${e(k)}"><svg class="ring" viewBox="0 0 64 64"><circle class="tr" cx="32" cy="32" r="${r}"/><circle class="va" cx="32" cy="32" r="${r}" stroke="${color}" stroke-dasharray="${circ.toFixed(1)}" stroke-dashoffset="${(circ * (1 - f)).toFixed(1)}" transform="rotate(-90 32 32)"/></svg>` +
          `<div><div class="lb">${svg(I[k], 14)}${t.tile[k]}</div><div class="vl num">${fix(v, d)}<small>${unit}</small></div></div>${this._spark(k, color)}</div>`;
      }).join("") + `</div>`);
    }
    if (this._has("temps")) {
      const series = TEMPS.map(([k, col]) => [(this._h || {})[e(k)] || [], col]).filter((s) => s[0].length > 1);
      const grid = this._list("temp_soc").map((s, i) => { const v = num(s.state), f = Math.max(0, Math.min(1, ((v || 30) - 30) / 60));
        return `<div data-e="${s.entity_id}" style="background:hsl(${(190 - f * 190).toFixed(0)},85%,${(62 - f * 8).toFixed(0)}%)">${v == null ? "–" : v.toFixed(0) + "°"}<small>soc${i}</small></div>`; }).join("");
      let chart = "";
      if (series.length) {
        const all = [].concat(...series.map((s) => s[0])), min = Math.min(...all), span = Math.max(...all) - min || 1;
        chart = `<svg class="tch" viewBox="0 0 300 110" preserveAspectRatio="none">` + series.map(([h, col]) =>
          `<polyline fill="none" stroke="${col}" stroke-width="2" stroke-linejoin="round" vector-effect="non-scaling-stroke" points="${h.map((v, i) => (i / (h.length - 1) * 300).toFixed(1) + "," + (104 - (v - min) / span * 98).toFixed(1)).join(" ")}"/>`).join("") +
          `</svg><div class="cap">${t.last3h}</div>`;
      }
      this._set("#temps .bd", `<div class="tsum">` + TEMPS.map(([k, col]) => { const v = this._num(k);
        return `<div data-e="${e(k)}"><span><i class="gdot" style="background:${col}"></i>${t.temp[k]}</span><b class="num" style="color:${v == null ? "#8e9bc4" : heat(v)}">${v == null ? "–" : v.toFixed(0) + " °C"}</b></div>`; }).join("") + `</div>` + (grid ? `<div class="heat">${grid}</div>` : "") + chart);
    }
    if (this._has("storage")) {
      this._set("#storage .bd", `<div class="disks">` + ["free_space", "free_ext", "free_usb"].map((k) => { const v = this._num(k), tot = num(((this._st(e(k)) || {}).attributes || {}).total), gb = (n) => n >= 1000 ? (n / 1000).toFixed(2) + " TB" : n.toFixed(0) + " GB";
        /* ps5-ha 0.29.0 sends the drive's size as the attribute "total"; with it, how full the drive is. */
        if (v != null && tot) return `<div class="disk full" data-e="${e(k)}"><div class="top"><b style="font-size:14px">${t.disk[k]}</b><span>${gb(v)} ${t.free} ${t.of} ${gb(tot)}</span></div><div class="tk"><i style="width:${Math.max(0, Math.min(100, 100 * (1 - v / tot))).toFixed(1)}%"></i></div></div>`;
        return `<div class="disk" data-e="${e(k)}"><div><b style="font-size:14px">${t.disk[k]}</b><br><span>${v == null ? t.absent : t.free}</span></div><b class="num">${v == null ? "–" : v >= 1000 ? (v / 1000).toFixed(2) + " TB" : v.toFixed(0) + " GB"}</b></div>`; }).join("") + `</div>`);
    }
    if (this._ext) {
      const cores = this._list("cpu_core_"), rails = this._list("power_rail_").map((s) => { const n = s.attributes.friendly_name || "", a = n.indexOf("("), b = n.indexOf(")");
        return [a >= 0 && b > a ? n.slice(a + 1, b) : s.entity_id, num(s.state) || 0, s.entity_id]; }).sort((x, y) => y[1] - x[1]);
      const mhz = this._num("cpu_frequency"), top = Math.max(...rails.map((r) => r[1]), 1);
      this._set("#cpu h2 small", `${cores.length} ${t.cores}${mhz ? " · " + (mhz / 1000).toFixed(2) + " GHz" : ""}`);
      this._set("#cpu .bd", `<div class="cores">` + cores.map((s) => { const v = num(s.state) || 0;
        return `<div class="core" data-e="${s.entity_id}"><i style="height:${v.toFixed(0)}%"></i><span class="num">${v.toFixed(0)}%</span></div>`; }).join("") + `</div>` +
        (rails.length ? `<h2 style="margin-top:20px">${svg(I.power)}${t.rails}<small>${fix(this._num("power"), 1)} W</small></h2>` + rails.map(([name, v, id]) =>
          `<div class="rail" data-e="${id}"><span>${esc(name)}</span><div class="tk"><i style="width:${(100 * v / top).toFixed(1)}%"></i></div><b class="num">${v.toFixed(1)} W</b></div>`).join("") : ""));
    }
    if (this._has("games")) {
      /* One table for play time and trophies. A game the console does not have comes from the account with its
         list of trophies only: its grades and its latest trophy are worked out from that list (gameRow). */
      const all = this._games().map((s) => Object.assign({ s, a: s.attributes, name: s.attributes.name, progress: s.attributes.trophies ? s.attributes.progress || 0 : -1 }, gameRow(s.attributes)));
      const gs = this._gs || (this._gs = { key: { progress: "progress", recent: "last", name: "name" }[c.trophy_sort] || "lastp", dir: c.trophy_sort === "name" ? 1 : -1 });
      const gf = this._gf || (this._gf = { plat: "all", state: "all", missing: "no" });
      /* The filters: by platform, and by how far a game is. */
      const STATES = { all: () => true, done: (r) => r.progress >= 100, open: (r) => r.progress > 0 && r.progress < 100, none: (r) => r.progress <= 0, played: (r) => r.played > 0 };
      const plats = {};
      all.forEach((r) => r.plats.forEach((p) => { plats[p] = (plats[p] || 0) + 1; }));
      const onPlat = (r) => gf.plat === "all" || r.plats.includes(gf.plat);
      const rows = all.filter((r) => onPlat(r) && (STATES[gf.state] || STATES.all)(r));
      rows.sort((x, y) => (typeof x[gs.key] === "string" ? x[gs.key].localeCompare(y[gs.key]) : (x[gs.key] || 0) - (y[gs.key] || 0)) * gs.dir);
      const sum = rows.reduce((n, r) => n + r.played, 0), top = Math.max(...rows.map((r) => r.played), 0.1), en = L === "en";
      const has = (k) => listed(c, "columns", k), count = 1 + GAME_COLUMNS.filter(has).length;
      const th = (key, label, right) => `<th data-s="${key}"${right ? ' class="r"' : ""}>${label}${gs.key === key ? (gs.dir > 0 ? " ▲" : " ▼") : ""}</th>`;
      const chip = (kind, value, label, n) => `<button type="button" class="fc${gf[kind] === value ? " on" : ""}" data-f="${kind}:${esc(value)}">${label}${n == null ? "" : " " + n}</button>`;
      const open = this._open || (this._open = {});
      this._set("#games h2 small", `${rows.length} ${t.ngames} · ${span(sum * 60, L)} ${t.total}`);
      this._set("#games .bd", `<div class="fr">${chip("plat", "all", t.fall, all.length)}${Object.keys(plats).sort().reverse().map((p) => chip("plat", p, esc(p), plats[p])).join("")}` +
        `<span class="fs"></span>${["all", "done", "open", "none", "played"].map((k) => chip("state", k, t.fstate[k], k === "all" ? null : all.filter((r) => onPlat(r) && STATES[k](r)).length)).join("")}` +
        /* Last in the row: the opened lists show only the trophies that are still to earn. */
        `<span class="fs"></span><button type="button" class="fc ic${gf.missing === "yes" ? " on" : ""}" data-f="missing:${gf.missing === "yes" ? "no" : "yes"}" title="${t.fmissing}" aria-label="${t.fmissing}">${svg(I.trophies, 16)}</button></div>` +
        `<div class="scroll"><table><tr>${th("name", t.game)}${has("platform") ? th("platform", t.platform) : ""}${has("trophies") ? th("progress", t.trophies) : ""}${has("grades") ? `<th>P · G · S · B</th>` : ""}` +
        `${has("last") ? th("last", t.lasttr) : ""}${has("played") ? th("played", t.playedH) : ""}${has("sessions") ? th("sessions", t.sessions, 1) : ""}${has("lastp") ? th("lastp", t.lastp, 1) : ""}</tr>` +
        rows.map((r) => { const a = r.a, lt = r.lastTrophy, id = esc(r.s.entity_id);
          let h = `<tr data-g="${id}"><td class="c-g"><div class="gc"><img loading="lazy" src="${esc(a.entity_picture)}" alt=""><div><b>${esc(a.name)}</b><small>${esc(a.title_id || a.set || "")}</small></div></div></td>` +
            (has("platform") ? `<td class="c-pf">${r.plats.map((p) => `<span class="pf ${/^PS[345]$/.test(p) ? p : "o"}">${esc(p)}</span>`).join("")}</td>` : "") +
            (has("trophies") ? `<td class="c-tr" data-l="${t.trophies}">${a.trophies ? `<div class="bar wide${r.progress >= 100 ? " full" : ""}"><div class="tk"><i style="width:${Math.max(0, Math.min(100, a.progress || 0))}%"></i><span class="num">${a.earned || 0} / ${a.trophies} · ${a.progress || 0}%</span></div></div>` : ""}</td>` : "") +
            (has("grades") ? `<td class="c-gr" data-l="P/G/S/B">${a.trophies ? `<div class="cups">${GRADES.map((g) => { const e = r.grades[g][0], n = r.grades[g][1];
              return n ? `<span class="cup${e >= n ? " all" : e ? "" : " zero"}" style="--g:${GRADE[g]}" title="${g}"><i></i><b class="num">${e}</b><u class="num">/${n}</u></span>` : `<span class="cup none"></span>`; }).join("")}</div>` : ""}</td>` : "") +
            (has("last") ? `<td class="c-lt" data-l="${t.lasttr}">${lt ? `<div class="tc">${lt.icon ? `<img loading="lazy" src="${esc(lt.icon)}" alt="">` : ""}<div>${esc((en && a.last_trophy_en && lt.own) ? a.last_trophy_en : lt.name)}<small>${esc(date(lt.at))}${lt.grade ? " · " + esc(lt.grade) : ""}</small></div></div>` : ""}</td>` : "") +
            (has("played") ? `<td class="c-pl" data-l="${t.playedH}">${r.played ? `<div class="bar pl"><div class="tk"><i style="width:${(100 * r.played / top).toFixed(1)}%"></i></div><b class="num">${span(r.played * 60, L)}</b></div>` : ""}</td>` : "") +
            (has("sessions") ? `<td class="r num c-se" data-l="${t.sessions}">${r.sessions || ""}</td>` : "") +
            (has("lastp") ? `<td class="r num c-lp" data-l="${t.lastp}">${esc(date(a.last_played || a.account_last_played))}</td>` : "") + `</tr>`;
          const shown = gf.missing === "yes" ? r.list.filter((x) => !x.earned) : r.list;
          if (open[r.s.entity_id]) h += `<tr class="tl"><td colspan="${count}"><div class="tg">` + (r.list.length && !shown.length ? `<div class="m">${t.allearned}</div>` : r.list.length ? shown.map((x) =>
            `<div class="tt${x.earned ? "" : " no"}">${x.icon ? `<img loading="lazy" src="${esc(r.base + x.icon)}" alt="">` : ""}<div><div class="n"><i class="gdot" style="background:${GRADE[x.grade] || "#888"}"></i>${esc(x.name || "Trophy " + x.id)}</div>` +
            `<div class="d">${esc(x.description || "")}</div><div class="m">${[x.earned ? "✓ " + esc(date(x.earned_at)) : "", x.rate != null ? x.rate + "% " + t.ofplayers : ""].filter(Boolean).join(" · ")}</div></div></div>`).join("") :
            `<div class="m">${t.nolist}</div>`) + `</div></td></tr>`;
          return h; }).join("") + `</table></div>`);
    }
  }
}
/* The account in the header comes from ps5-ha itself (sensor.<prefix>_psn_account, with "Use the account" on its
   web page) or from Home Assistant's PlayStation Network integration; psn_device only counts for the latter. */
Ps5DashboardCard.getConfigForm = form(() => [F_DEVICE, F_OFF(true), pick("account", ["mqtt", "integration", "none"]),
  { name: "psn_device", selector: { device: { filter: [{ integration: "playstation_network" }] } } },
  F_SECTIONS(), F_COLUMNS(), F_GAMES, F_PLATFORMS(),
  pick("trophy_sort", ["progress", "recent", "name"]), F_IDLE(), F_FPS()]);

/* One box of the page as a card of its own. */
const part = (section, size) => class extends Ps5DashboardCard {
  setConfig(config) { super.setConfig(Object.assign({}, config, { sections: [section], sections_mode: "only", bare: true })); }
  getCardSize() { return size; }
  getGridOptions() { return { columns: 12, rows: "auto", min_columns: 6 }; }
};
const Ps5LiveCard = part("live", 5), Ps5TemperaturesCard = part("temps", 5), Ps5CpuCard = part("cpu", 5),
  Ps5StorageCard = part("storage", 4), Ps5PlayTimeCard = part("playtime", 6), Ps5TrophiesCard = part("trophies", 8);
/* The page's header alone: the console with its uptime and address, and the account. */
class Ps5HeaderCard extends Ps5DashboardCard {
  setConfig(config) { super.setConfig(Object.assign({}, config, { sections: ["header"], sections_mode: "only", bare: true, head: true })); }
  getCardSize() { return 2; }
  getGridOptions() { return { columns: 12, rows: "auto", min_columns: 6 }; }
}
Ps5HeaderCard.getConfigForm = form(() => [F_DEVICE, pick("account", ["mqtt", "integration", "none"]),
  { name: "psn_device", selector: { device: { filter: [{ integration: "playstation_network" }] } } }]);
[Ps5LiveCard, Ps5TemperaturesCard, Ps5CpuCard, Ps5StorageCard].forEach((c) => { c.getConfigForm = form(() => [F_DEVICE, F_OFF(true)]); });
Ps5PlayTimeCard.getConfigForm = form(() => [F_DEVICE, F_COLUMNS(), F_GAMES, F_PLATFORMS()]);
Ps5TrophiesCard.getConfigForm = form(() => [F_DEVICE, F_COLUMNS(), F_GAMES, F_PLATFORMS(), pick("trophy_sort", ["progress", "recent", "name"])]);

/* The running game in one row, with gauges for frame rate, GPU power, CPU load and total power: small enough
   to sit among other cards. While no game runs: the game played last, the gauges of the console as it is. */
class Ps5CompactCard extends Ps5Card {
  static getStubConfig() { return {}; }
  getCardSize() { return 2; }
  getGridOptions() { return { columns: 12, rows: "auto", min_columns: 6 }; }
  _ids() {
    const s = (k) => "sensor." + this._e(k);
    return ["binary_sensor." + this._e("game_running"), "image." + this._e("game_art"), s("game"), s("fps"), s("gpu_power"),
      s("cpu_load"), s("power")].concat(this._gameIds());
  }
  _css() {
    return `
.art{position:absolute;inset:0;background-size:cover;background-position:center 30%;opacity:.5}
.art.icon{filter:blur(18px) saturate(1.3);transform:scale(1.2);opacity:.4}
.art::after{content:"";position:absolute;inset:0;background:linear-gradient(90deg,rgba(6,9,20,.35),rgba(6,9,20,.8))}
.c{display:flex;align-items:center;gap:14px 18px;flex-wrap:wrap;padding:14px 18px}
.l{flex:1 1 220px;min-width:0;cursor:pointer}
.title{font-size:20px;font-weight:800;letter-spacing:-.02em;line-height:1.15;margin:6px 0 8px;overflow:hidden;white-space:nowrap;text-overflow:ellipsis;text-shadow:0 2px 12px rgba(0,0,0,.6)}
.gs{display:flex;gap:6px;flex:0 0 auto}
.ga{width:60px;text-align:center;cursor:pointer}
.rg{position:relative;width:52px;height:52px;margin:0 auto 3px}
.rg svg{width:52px;height:52px;transform:rotate(-90deg)}
.rg b{position:absolute;inset:0;display:grid;place-items:center;font-size:14px;font-weight:800}
.ga span{font-size:10px;letter-spacing:.06em;text-transform:uppercase;color:#8e9bc4;white-space:nowrap}`;
  }
  _html(hass, t) {
    const run = this._st("binary_sensor." + this._e("game_running")), on = ok(run), running = on && run.state === "on";
    const game = this._st("sensor." + this._e("game")), art = this._st("image." + this._e("game_art"));
    const last = running ? null : this._gameIds().map((id) => this._st(id)).filter((s) => s && s.attributes.last_played)
      .sort((x, y) => Date.parse(y.attributes.last_played) - Date.parse(x.attributes.last_played))[0];
    const name = running ? (ok(game) ? game.state : "—") : last ? last.attributes.name : "—";
    const bg = running ? art && art.attributes.entity_picture : last && last.attributes.entity_picture;
    const gauge = (key, label, unit, full, color) => {
      const id = "sensor." + this._e(key), v = on ? num((this._st(id) || {}).state) : null, c = 2 * Math.PI * 21, f = Math.max(0, Math.min(1, (v || 0) / full));
      return `<div class="ga" data-e="${id}"><div class="rg"><svg viewBox="0 0 52 52"><circle cx="26" cy="26" r="21" fill="none" stroke="rgba(255,255,255,.08)" stroke-width="5"/><circle cx="26" cy="26" r="21" fill="none" stroke="${color}" stroke-width="5" stroke-linecap="round" stroke-dasharray="${c.toFixed(1)}" stroke-dashoffset="${(c * (1 - f)).toFixed(1)}"/></svg><b class="num">${v == null ? "–" : Math.round(v)}</b></div><span>${label}${unit ? " " + unit : ""}</span></div>`;
    };
    const fps = num((this._st("sensor." + this._e("fps")) || {}).state) || 0;
    return `<ha-card>${bg ? `<div class="art${running ? "" : " icon"}" style="background-image:url('${esc(bg)}')"></div>` : ""}<div class="in c"><div class="l" data-e="${running ? "sensor." + this._e("game") : last ? last.entity_id : ""}"><div class="head">${PAD}${running ? t.now : t.last}</div><div class="title" title="${esc(name)}">${esc(name)}</div>` +
      `<span class="badge${running ? " on" : ""}"><i></i>${running ? t.ingame : on ? t.idle : t.off}</span></div><div class="gs">` +
      gauge("fps", "FPS", "", fps > 60 ? 120 : 60, "#38e1ff") + gauge("gpu_power", "GPU", "W", 200, "#fbbf24") +
      gauge("cpu_load", "CPU", "%", 100, "#34d399") + gauge("power", t.tile.power, "W", 250, "#f472b6") + `</div></div>${this._below(t, on)}</ha-card>`;
  }
  _below() { return ""; }
  _after() {
    this.shadowRoot.querySelectorAll("[data-e]").forEach((el) => el.addEventListener("click", () => el.dataset.e && this._moreInfo(el.dataset.e)));
  }
}
Ps5CompactCard.getConfigForm = form(() => [F_DEVICE, F_OFF()]);

/* The compact card with two more blocks below its row: the three temperatures and the three drives, each a slim
   bar with its figure. `blocks` (with `blocks_mode`) chooses between them. */
class Ps5CompactPlusCard extends Ps5CompactCard {
  getCardSize() { return 4; }
  _ids() {
    const s = (k) => "sensor." + this._e(k);
    return super._ids().concat(TEMPS.map((x) => s(x[0])), ["free_space", "free_ext", "free_usb"].map(s));
  }
  _css() {
    return super._css() + `
ha-card{container-type:inline-size}
.x{display:grid;grid-template-columns:1fr 1fr;gap:0;padding:0;border-top:1px solid rgba(148,163,255,.12);background:rgba(6,9,20,.55)}
.x.one{grid-template-columns:1fr}
.bk{padding:12px 18px 14px;min-width:0}
.bk + .bk{border-left:1px solid rgba(148,163,255,.12)}
.bk h3{margin:0 0 8px;font-size:10px;letter-spacing:.14em;text-transform:uppercase;color:#5c6890;font-weight:700;display:flex;align-items:center;gap:7px}
.bk h3 svg{color:#38e1ff;opacity:.85}
.ln{display:grid;grid-template-columns:minmax(64px,auto) 1fr auto;gap:10px;align-items:center;padding:4px 0;cursor:pointer;font-size:12px}
.ln span{color:#8e9bc4;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.ln .tk{height:6px;border-radius:6px;background:rgba(255,255,255,.07);overflow:hidden}
.ln .tk i{display:block;height:100%;border-radius:6px}
.ln b{font-weight:800;font-size:13px;min-width:54px;text-align:right;white-space:nowrap}
.ln b small{font-weight:600;color:#8e9bc4;font-size:10px;margin-left:2px}
@container (max-width:460px){.x{grid-template-columns:1fr}.bk + .bk{border-left:0;border-top:1px solid rgba(148,163,255,.12)}}`;
  }
  _below(t, on) {
    const id = (k) => "sensor." + this._e(k), val = (k) => (on ? num((this._st(id(k)) || {}).state) : null);
    const blocks = [];
    if (listed(this._config, "blocks", "temps")) {
      blocks.push(`<div class="bk"><h3>${svg(I.temperature, 13)}${t.temps}</h3>` + TEMPS.map(([k]) => {
        const v = val(k), f = v == null ? 0 : Math.max(0.04, Math.min(1, (v - 30) / 65)), col = heat(v || 0);
        return `<div class="ln" data-e="${id(k)}"><span>${t.temp[k]}</span><div class="tk"><i style="width:${(f * 100).toFixed(0)}%;background:${col};box-shadow:0 0 8px ${col}"></i></div><b class="num" style="color:${v == null ? "#8e9bc4" : col}">${v == null ? "–" : v.toFixed(0)}<small>°C</small></b></div>`;
      }).join("") + `</div>`);
    }
    if (listed(this._config, "blocks", "storage")) {
      const gb = (n) => (n >= 1000 ? (n / 1000).toFixed(2) : n.toFixed(0)), unit = (n) => (n >= 1000 ? "TB" : "GB");
      blocks.push(`<div class="bk"><h3>${svg(I.storage, 13)}${t.storage}</h3>` + ["free_space", "free_ext", "free_usb"].map((k) => {
        const st = this._st(id(k)), v = num((st || {}).state), tot = num(((st || {}).attributes || {}).total);
        const used = v != null && tot ? Math.max(0, Math.min(1, 1 - v / tot)) : 0, col = used > 0.9 ? "#f87171" : used > 0.75 ? "#fbbf24" : "";
        return `<div class="ln" data-e="${id(k)}"><span>${k === "free_ext" ? t.ext : t.disk[k]}</span><div class="tk"><i style="width:${(used * 100).toFixed(0)}%;background:${col || "linear-gradient(90deg,#38e1ff,#8b5cf6)"}"></i></div><b class="num">${v == null ? "–" : gb(v)}<small>${v == null ? "" : unit(v) + " " + t.free}</small></b></div>`;
      }).join("") + `</div>`);
    }
    return blocks.length ? `<div class="in x${blocks.length < 2 ? " one" : ""}">${blocks.join("")}</div>` : "";
  }
}
Ps5CompactPlusCard.getConfigForm = form(() => [F_DEVICE, F_OFF(), F_MODE("blocks"), pick("blocks", ["temps", "storage"], { multiple: true, mode: "list" })]);

const CARDS = [
  ["ps5-compact-card", Ps5CompactCard, "PS5 compact", "The running game in one row with gauges for frame rate, GPU, CPU and power."],
  ["ps5-compact-plus-card", Ps5CompactPlusCard, "PS5 compact plus", "The compact row, and below it the temperatures and the free space of the drives as slim bars."],
  ["ps5-header-card", Ps5HeaderCard, "PS5 header", "The console with uptime and address, and the PlayStation Network account with level and trophies."],
  ["ps5-live-card", Ps5LiveCard, "PS5 live values", "Temperature, power, CPU load, fan, GPU clock and GPU power with curves."],
  ["ps5-temperatures-card", Ps5TemperaturesCard, "PS5 temperatures", "CPU and SoC temperatures with a curve, the single sensors with extended values."],
  ["ps5-cpu-card", Ps5CpuCard, "PS5 CPU and power rails", "Load per core and power per rail; needs extended values in ps5-ha."],
  ["ps5-storage-card", Ps5StorageCard, "PS5 storage", "Free space on the internal, extended and USB storage."],
  ["ps5-play-time-card", Ps5PlayTimeCard, "PS5 play time", "Play time, sessions and the last day played per game."],
  ["ps5-trophies-card", Ps5TrophiesCard, "PS5 trophies", "Trophy progress per game with the latest trophy."],
  ["ps5-dashboard-card", Ps5DashboardCard, "PS5 dashboard", "The whole page: now playing, live values, temperatures, storage, play time and trophies."],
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
