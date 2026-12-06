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
console.log("ps5-cards: all checks passed");
