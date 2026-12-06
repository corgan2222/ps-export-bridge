// Checks the time formatting of ps5-cards.js without a browser: node homeassistant/test-cards.mjs
import { readFileSync } from "node:fs";
import vm from "node:vm";
import assert from "node:assert/strict";

const src = readFileSync(new URL("./ps5-cards.js", import.meta.url), "utf8");
const ctx = { window: {}, console: { info() {} }, HTMLElement: class {}, Event: class {},
  customElements: { get() {}, define() {} } };
vm.runInNewContext(src, ctx);
const { dur, ago, TEXT } = { dur: ctx.dur, ago: ctx.ago, TEXT: vm.runInNewContext("TEXT", ctx) };
const before = (s) => new Date(Date.now() - s * 1000).toISOString();
const en = TEXT.en, de = TEXT.de;

assert.equal(dur(43), "43m");
assert.equal(dur(214.8), "3h 35m");
assert.equal(dur(null), "–");
assert.equal(ago(before(90), en, "en"), "2 min ago");
assert.equal(ago(before(90), de, "de"), "vor 2 Min.");
assert.equal(ago(before(5 * 3600), en, "en"), "5 h ago");
assert.equal(ago(before(30 * 3600), en, "en"), "yesterday");
assert.equal(ago(before(3 * 86400), de, "de"), "vor 3 Tagen");
// The console's clock runs ahead: a few seconds in the future still reads as now.
assert.equal(ago(before(-35), en, "en"), "1 min ago");
assert.equal(ago(before(-3600), en, "en"), "");
// From 30 days on a date, not "368 days ago".
assert.match(ago(before(368 * 86400), en, "en"), /\d/);
assert.ok(!ago(before(368 * 86400), en, "en").includes("ago"));
assert.equal(ago(undefined, en, "en"), "");
// Dates in the order chosen in the Home Assistant profile, in the server's time zone when that is set.
const day = "2026-12-06T23:30:00Z", hass = (date_format, time_zone) => ({ locale: { language: "en", date_format, time_zone }, config: { time_zone: "Europe/Berlin" } });
ctx.setLocale(hass("DMY", "server"));
assert.equal(ctx.fmtDate(day), "7/12/2026");
ctx.setLocale(hass("YMD", "server"));
assert.equal(ctx.fmtDate(day), "2026/12/7");
ctx.setLocale(hass("language", "server"));
assert.equal(ctx.fmtDate(day), "12/7/2026");
assert.equal(ctx.fmtDate(""), "");
// A game only the account has: grades and the latest trophy come from its list of trophies.
const gameRow = ctx.gameRow;
const fromAccount = gameRow({ name: "Old Road", platform: "PS4", trophies: 3, earned: 2, platinum: 0, gold: 0, silver: 0, bronze: 0, account_played_hours: 8.5, account_sessions: 4,
  trophy_list: { icon_base: "https://example.invalid/set/", trophies: [
    { id: 0, grade: "platinum", earned: false, name: "All" },
    { id: 1, grade: "bronze", earned: true, earned_at: "2018-08-27T17:48:54Z", name: "First", icon: "1.png" },
    { id: 2, grade: "bronze", earned: true, earned_at: "2019-01-02T10:00:00Z", name: "Second", icon: "2.png", rate: 12.5 }] } });
assert.deepEqual(JSON.parse(JSON.stringify(fromAccount.grades)), { platinum: [0, 1], gold: [0, 0], silver: [0, 0], bronze: [2, 2] });
assert.equal(fromAccount.lastTrophy.name, "Second");
assert.equal(fromAccount.lastTrophy.icon, "https://example.invalid/set/2.png");
assert.equal(fromAccount.played, 8.5);
assert.equal(fromAccount.sessions, 4);
assert.equal(fromAccount.platform, "PS4");
// A game of the console keeps its own numbers and latest trophy; the list adds that trophy's icon.
const fromConsole = gameRow({ title_id: "PPSA01111", platinum: 1, earned_platinum: 0, gold: 2, earned_gold: 1, silver: 0, bronze: 5, earned_bronze: 3,
  last_trophy: "Mine", last_id: 2, last_earned: "2026-12-04T10:00:00+00:00", last_grade: "gold", played_hours: 14, account_played_hours: 2,
  trophy_list: { icon_base: "b/", trophies: [{ id: 2, grade: "gold", earned: true, icon: "x.png" }] } });
assert.deepEqual(JSON.parse(JSON.stringify(fromConsole.grades.gold)), [1, 2]);
assert.equal(fromConsole.lastTrophy.name, "Mine");
assert.equal(fromConsole.lastTrophy.icon, "b/x.png");
assert.equal(fromConsole.played, 14);
assert.equal(fromConsole.platform, "PS5");
assert.equal(gameRow({ name: "No cups" }).lastTrophy, null);
// The PC version of a PS5 game is no console: it never shows as a platform.
assert.deepEqual(JSON.parse(JSON.stringify(gameRow({ platform: "PS5,PSPC" }).plats)), ["PS5"]);
assert.equal(gameRow({ platform: "PS5,PSPC" }).platform, "PS5");
assert.deepEqual(JSON.parse(JSON.stringify(gameRow({ title_id: "CUSA00001" }).plats)), ["PS4"]);
// Long play times read in weeks and days.
assert.equal(ctx.span(1096 * 60, "en"), "6w 3d");
assert.equal(ctx.span(1096 * 60, "de"), "6W 3T");
assert.equal(ctx.span(90.6 * 60, "en"), "3d 18h");
assert.equal(ctx.span(5.2 * 60, "en"), "5h 12m");
assert.equal(ctx.span(null, "en"), "–");
console.log("ps5-cards: all checks passed");
