// Test server: reads the PlayStation Network through psn-api and the console through PS Export Bridge's local API, and
// serves both side by side. Listens on this computer only, because it holds the account's tokens.
//   node server.mjs            (settings in config.json, see config.example.json)
import http from "node:http";
import { readFile, writeFile, rm } from "node:fs/promises";
import * as psn from "psn-api";

const here = (name) => new URL(name, import.meta.url);
const readJson = async (name) => { try { return JSON.parse(await readFile(here(name), "utf8")); } catch { return null; } };
const config = (await readJson("config.json")) || {};
const PS5 = String(config.ps5 || process.env.PS_EXPORT_BRIDGE || "").replace(/\/$/, "");
const PORT = Number(config.port || process.env.PORT || 9170);
const TOKENS = ".tokens.json";

/* The access token lasts about an hour, the refresh token about two months: the NPSSO is only needed for the
   first sign-in and after the refresh token ran out. */
let tokens = null;
async function authorization() {
  const now = Date.now();
  if (tokens && tokens.expires > now + 60000) return tokens;
  const saved = tokens || (await readJson(TOKENS));
  let fresh = null;
  if (saved && saved.refreshToken && saved.refreshExpires > now + 60000) {
    try { fresh = await psn.exchangeRefreshTokenForAuthTokens(saved.refreshToken); } catch {}
    /* A refresh token the network rejects is of no use: forget it and sign in with the NPSSO. */
    if (!fresh || !fresh.accessToken) { fresh = null; tokens = null; await rm(here(TOKENS), { force: true }); }
  }
  if (!fresh) {
    const npsso = config.npsso || process.env.PSN_NPSSO;
    if (!npsso) throw new Error("No NPSSO in config.json. See the hint on the page.");
    fresh = await psn.exchangeAccessCodeForAuthTokens(await psn.exchangeNpssoForAccessCode(npsso));
  }
  if (!fresh || !fresh.accessToken) throw new Error("The PlayStation Network did not hand out a token. Is the NPSSO still valid?");
  tokens = { accessToken: fresh.accessToken, refreshToken: fresh.refreshToken, expires: now + fresh.expiresIn * 1000,
    refreshExpires: now + fresh.refreshTokenExpiresIn * 1000 };
  await writeFile(here(TOKENS), JSON.stringify(tokens));
  return tokens;
}

/* "PT228H56M33S" in seconds. */
export function seconds(iso) {
  const m = /^PT(?:(\d+)H)?(?:(\d+)M)?(?:(\d+(?:\.\d+)?)S)?$/.exec(iso || "");
  return m ? (+m[1] || 0) * 3600 + (+m[2] || 0) * 60 + Math.round(+m[3] || 0) : null;
}
const sum = (o) => (o ? (o.bronze || 0) + (o.silver || 0) + (o.gold || 0) + (o.platinum || 0) : null);

/* "PS5" or "PS4" from a title ID, as the console writes it; null when the ID does not say. */
const byTitleId = (id) => (/^PPSA/.test(id || "") ? "PS5" : /^CUSA/.test(id || "") ? "PS4" : null);
/* True when a row's platform ("PS5", "PS4,PS5", …) is among the wanted ones; every row passes without a wish. */
export const onPlatform = (platform, wanted) => !wanted || !wanted.length ||
  String(platform || "").split(",").some((p) => wanted.includes(p.trim()));

/* One row per trophy set (NPWR…_00), the ID both sides use; play time joins through the title ID. */
export function merge(consoleTrophies, consolePlay, psnTitles, psnPlayed) {
  const rows = new Map();
  const row = (set) => { if (!rows.has(set)) rows.set(set, { set }); return rows.get(set); };
  for (const g of consoleTrophies) Object.assign(row(g.set), { name: g.name, title_id: g.title_id || null,
    platform: g.platform || byTitleId(g.title_id),
    console: { progress: g.progress, earned: g.earned, trophies: g.trophies, last_earned: g.last_earned || null } });
  for (const t of psnTitles) {
    const r = row(t.npCommunicationId);
    r.name = r.name || t.trophyTitleName;
    r.icon = t.trophyTitleIconUrl;
    /* The network knows the platform of every set, also of games that are no longer installed. */
    r.platform = t.trophyTitlePlatform || r.platform || null;
    r.psn = { name: t.trophyTitleName, platform: t.trophyTitlePlatform, service: t.npServiceName, progress: t.progress,
      earned: sum(t.earnedTrophies), trophies: sum(t.definedTrophies), updated: t.lastUpdatedDateTime };
  }
  const bySet = new Map(), byTitle = new Map();
  for (const p of consolePlay) { if (p.set) bySet.set(p.set, p); byTitle.set(p.id, p); }
  for (const r of rows.values()) {
    const p = bySet.get(r.set) || byTitle.get(r.title_id);
    if (p) { r.title_id = r.title_id || p.id; r.console_play = { seconds: p.seconds, sessions: p.sessions, last: p.last ? new Date(p.last * 1000).toISOString() : null }; }
  }
  /* The network writes a title ID as "PPSA01603_00", the console as "PPSA01603". A game that is no longer
     installed has no title ID on the console's side: its play time joins by the name, letters and digits only. */
  const plain = (name) => String(name || "").toLowerCase().replace(/[^a-z0-9]+/g, "");
  const titleRow = new Map([...rows.values()].filter((r) => r.title_id).map((r) => [r.title_id, r]));
  const nameRow = new Map([...rows.values()].map((r) => [plain(r.name), r]));
  const unmatched = [];
  for (const g of psnPlayed) {
    const id = String(g.titleId || "").replace(/_\d\d$/, "");
    const play = { seconds: seconds(g.playDuration), sessions: g.playCount, first: g.firstPlayedDateTime, last: g.lastPlayedDateTime };
    const r = titleRow.get(id) || nameRow.get(plain(g.name));
    if (r && !r.psn_play) { r.psn_play = play; r.title_id = r.title_id || id; }
    else unmatched.push({ title_id: id, name: g.name, icon: g.imageUrl, category: g.category, platform: byTitleId(id), psn_play: play,
      console_play: byTitle.has(id) ? { seconds: byTitle.get(id).seconds, sessions: byTitle.get(id).sessions } : null });
  }
  for (const r of rows.values()) {
    const c = r.console, p = r.psn;
    r.platform = r.platform || byTitleId(r.title_id);
    r.status = c && p ? (c.earned === p.earned ? "same" : c.earned > p.earned ? "console ahead" : "psn ahead") : c ? "console only" : "psn only";
  }
  const when = (r) => Date.parse((r.psn && r.psn.updated) || (r.console && r.console.last_earned) || 0) || 0;
  return { games: [...rows.values()].sort((a, b) => when(b) - when(a)), played_without_trophies: unmatched };
}

async function fromConsole(path) {
  if (!PS5) throw new Error('No console address: set "ps5" in config.json.');
  const r = await fetch(PS5 + path, { signal: AbortSignal.timeout(8000) });
  if (!r.ok) throw new Error("The console answered " + r.status + " for " + path);
  return r.json();
}
const settled = async (work) => { try { return { ok: true, value: await work() }; } catch (e) { return { ok: false, error: String(e.message || e) }; } };

async function all() {
  const [trophies, play, state] = await Promise.all([settled(() => fromConsole("/api/trophy-games")),
    settled(() => fromConsole("/api/playtime")), settled(() => fromConsole("/api/state"))]);
  const auth = await settled(authorization);
  let summary = null, titles = { ok: false, error: auth.error }, played = titles, psnError = auth.ok ? null : auth.error;
  if (auth.ok) {
    [summary, titles, played] = await Promise.all([settled(() => psn.getUserTrophyProfileSummary(auth.value, "me")),
      settled(() => psn.getUserTitles(auth.value, "me", { limit: 800 })),
      settled(() => psn.getUserPlayedGames(auth.value, "me", { limit: 200 }))]);
    /* psn-api hands Sony's error object back instead of throwing. */
    for (const part of [summary, titles, played]) if (part.ok && part.value && part.value.error) { part.ok = false; part.error = part.value.error.message || JSON.stringify(part.value.error); }
    psnError = [summary, titles, played].filter((p) => !p.ok).map((p) => p.error).join("; ") || null;
  }
  const merged = merge(trophies.ok ? trophies.value.games || [] : [], play.ok ? play.value.games || [] : [],
    titles.ok ? titles.value.trophyTitles || [] : [], played.ok ? played.value.titles || [] : []);
  /* "platforms" in config.json, e.g. ["PS5"], limits what is taken over at all. */
  const wanted = Array.isArray(config.platforms) ? config.platforms : [];
  merged.games = merged.games.filter((g) => onPlatform(g.platform, wanted));
  merged.played_without_trophies = merged.played_without_trophies.filter((g) => onPlatform(g.platform, wanted));
  return { ps5: PS5, platforms: wanted, console: { ok: trophies.ok && play.ok, error: [trophies, play].filter((p) => !p.ok).map((p) => p.error).join("; ") || null,
      version: state.ok ? state.value.version : null, model: state.ok && state.value.console ? state.value.console.model : null },
    psn: { ok: auth.ok && !psnError, error: psnError, summary: summary && summary.ok ? summary.value : null,
      titles: titles.ok ? titles.value.totalItemCount : null, played: played.ok ? (played.value.titles || []).length : null }, ...merged };
}

/* A set's trophies from the network: names, rarity and what this account earned. */
async function psnTrophies(set, service) {
  const auth = await authorization(), options = { npServiceName: service === "trophy" ? "trophy" : "trophy2" };
  const [defined, earned] = await Promise.all([psn.getTitleTrophies(auth, set, "all", options),
    psn.getUserTrophiesEarnedForTitle(auth, "me", set, "all", options)]);
  if (defined.error || earned.error) throw new Error((defined.error || earned.error).message || "The network refused the trophy list.");
  const mine = new Map((earned.trophies || []).map((t) => [t.trophyId, t]));
  return (defined.trophies || []).map((t) => { const e = mine.get(t.trophyId) || {};
    return { id: t.trophyId, name: t.trophyName, detail: t.trophyDetail, grade: t.trophyType, icon: t.trophyIconUrl, hidden: !!t.trophyHidden,
      earned: !!e.earned, earned_at: e.earnedDateTime || null, rate: e.trophyEarnedRate != null ? Number(e.trophyEarnedRate) : null }; });
}

/* One list per set from both sides, by the trophy's id, which Sony numbers the same on the console and on the
   network. Each trophy says where it is earned: console, psn, or both. Either side may be missing (null). */
export function mergeTrophies(set, fromConsole, fromPsn, ps5) {
  const rows = new Map();
  for (const t of fromConsole || []) rows.set(t.id, { id: t.id, grade: t.grade, name: t.name || t.name_en || null,
    detail: t.description || t.description_en || null, name_en: t.name_en || null,
    icon: ps5 ? `${ps5}/api/trophy-icon/${set}/${t.id}` : null, console: { earned: !!t.earned, earned_at: t.earned_at || null } });
  for (const t of fromPsn || []) {
    const r = rows.get(t.id) || { id: t.id };
    rows.set(t.id, Object.assign(r, { grade: r.grade || t.grade, name: r.name || t.name, detail: r.detail || t.detail,
      icon: t.icon || r.icon, hidden: t.hidden, rate: t.rate, psn: { earned: t.earned, earned_at: t.earned_at } }));
  }
  const list = [...rows.values()].sort((a, b) => a.id - b.id);
  for (const r of list) {
    const c = r.console && r.console.earned, p = r.psn && r.psn.earned;
    r.earned = c || p || false;
    r.where = c && p ? "both" : c ? "console" : p ? "psn" : "none";
  }
  return list;
}

async function title(set, service) {
  const [c, p] = await Promise.all([settled(() => fromConsole("/api/trophies/" + set)), settled(() => psnTrophies(set, service))]);
  if (!c.ok && !p.ok) throw new Error("Console: " + c.error + " · Network: " + p.error);
  return { set, console_error: c.ok ? null : c.error, psn_error: p.ok ? null : p.error,
    trophies: mergeTrophies(set, c.ok ? c.value.trophies : null, p.ok ? p.value : null, PS5) };
}

const send = (res, code, body, type) => { res.writeHead(code, { "Content-Type": type || "application/json; charset=utf-8", "Cache-Control": "no-store" }); res.end(body); };
if (process.argv[1] && import.meta.url.endsWith(process.argv[1].replace(/\\/g, "/").split("/").pop())) {
  http.createServer(async (req, res) => {
    /* Only this computer, under its own name: a page elsewhere must not reach the account's data through a rebound name. */
    if (req.headers.host !== `127.0.0.1:${PORT}` && req.headers.host !== `localhost:${PORT}`) return send(res, 403, '{"error":"wrong host"}');
    const url = new URL(req.url, "http://localhost");
    try {
      if (url.pathname === "/") return send(res, 200, await readFile(here("index.html")), "text/html; charset=utf-8");
      if (url.pathname === "/api/all") return send(res, 200, JSON.stringify(await all()));
      if (url.pathname === "/api/title" && /^NPWR\d{5}_\d\d$/.test(url.searchParams.get("set") || ""))
        return send(res, 200, JSON.stringify(await title(url.searchParams.get("set"), url.searchParams.get("service"))));
      send(res, 404, '{"error":"not found"}');
    } catch (e) {
      send(res, 502, JSON.stringify({ error: String(e.message || e) }));
    }
  }).listen(PORT, "127.0.0.1", () => console.log(`psn-demo: http://127.0.0.1:${PORT}  console: ${PS5 || "not set"}`));
}
