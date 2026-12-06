// Checks how console and network data are joined, without a network: node test.mjs
import assert from "node:assert/strict";
import { merge, mergeTrophies, onPlatform, seconds } from "./server.mjs";

assert.equal(seconds("PT228H56M33S"), 228 * 3600 + 56 * 60 + 33);
assert.equal(seconds("PT5M"), 300);
assert.equal(seconds(""), null);

const out = merge(
  [{ set: "NPWR00001_00", name: "Both", title_id: "PPSA00001", progress: 10, earned: 3, trophies: 30 },
    { set: "NPWR00002_00", name: "Console only", title_id: "PPSA00002", progress: 0, earned: 0, trophies: 20 }],
  [{ id: "PPSA00001", set: "NPWR00001_00", seconds: 3600, sessions: 2, last: 1796540895 }, { id: "PPSA00009", seconds: 60, sessions: 1 }],
  [{ npCommunicationId: "NPWR00001_00", trophyTitleName: "Both", npServiceName: "trophy2", progress: 6,
      earnedTrophies: { bronze: 2, silver: 0, gold: 0, platinum: 0 }, definedTrophies: { bronze: 25, silver: 3, gold: 1, platinum: 1 }, lastUpdatedDateTime: "2026-12-01T00:00:00Z" },
    { npCommunicationId: "NPWR00003_00", trophyTitleName: "Network only", npServiceName: "trophy", progress: 100,
      earnedTrophies: { bronze: 1 }, definedTrophies: { bronze: 1 }, lastUpdatedDateTime: "2020-01-01T00:00:00Z" }],
  // The network's title IDs end in "_00"; a game without a title ID on the console joins by its name.
  [{ titleId: "PPSA00001_00", name: "Both", playDuration: "PT10H", playCount: 7 }, { titleId: "PPSA00009_00", name: "No trophies", playDuration: "PT1M", playCount: 1 },
    { titleId: "CUSA00003_00", name: "Network Only™", playDuration: "PT2H", playCount: 3 }]);

const by = Object.fromEntries(out.games.map((g) => [g.set, g]));
assert.equal(out.games[0].set, "NPWR00001_00", "newest first");
assert.equal(by.NPWR00001_00.status, "console ahead", "three on the console, two on the network: not synced yet");
assert.equal(by.NPWR00001_00.psn.trophies, 30);
assert.equal(by.NPWR00001_00.console_play.seconds, 3600);
assert.equal(by.NPWR00001_00.psn_play.seconds, 36000);
assert.equal(by.NPWR00002_00.status, "console only");
assert.equal(by.NPWR00003_00.status, "psn only");
assert.equal(by.NPWR00003_00.psn_play.seconds, 7200, "joined by name");
assert.equal(by.NPWR00003_00.title_id, "CUSA00003");
assert.deepEqual(out.played_without_trophies.map((g) => [g.title_id, g.console_play.seconds]), [["PPSA00009", 60]]);

// The platform is a field of its own: from the network, else from the console's title ID.
assert.equal(by.NPWR00001_00.platform, "PS5");
assert.equal(by.NPWR00002_00.platform, "PS5");
assert.equal(by.NPWR00003_00.platform, "PS4", "a set only the network knows gets it from the play time's title ID");
assert.equal(out.played_without_trophies[0].platform, "PS5");
assert.ok(onPlatform("PS4,PS5", ["PS5"]) && !onPlatform("PS4", ["PS5"]) && onPlatform("PS3", []) && !onPlatform(null, ["PS5"]));

// A set's trophies from both sides, by id; where each is earned.
const list = mergeTrophies("NPWR00001_00",
  [{ id: 0, grade: "platinum", earned: false, name: "Alles", description: "Hol alle" },
    { id: 1, grade: "bronze", earned: true, earned_at: "2026-12-04T02:42:06Z", name: "Erste", name_en: "First" },
    { id: 2, grade: "bronze", earned: true, earned_at: "2026-12-05T10:00:00Z", name: "Zweite" }],
  [{ id: 0, grade: "platinum", name: "Everything", detail: "Get all", icon: "https://example.invalid/0.png", hidden: false, earned: false, earned_at: null, rate: 1.9 },
    { id: 1, grade: "bronze", name: "First", detail: "", icon: "https://example.invalid/1.png", hidden: true, earned: true, earned_at: "2026-12-04T02:42:10Z", rate: 80.6 },
    { id: 3, grade: "gold", name: "Add-on", detail: "", icon: "https://example.invalid/3.png", hidden: false, earned: true, earned_at: "2025-01-01T00:00:00Z", rate: 5 }],
  "http://console.invalid");
assert.deepEqual(list.map((t) => [t.id, t.where]), [[0, "none"], [1, "both"], [2, "console"], [3, "psn"]]);
assert.equal(list[1].name, "Erste", "the console's name wins, in its own language");
assert.equal(list[1].rate, 80.6);
assert.equal(list[2].icon, "http://console.invalid/api/trophy-icon/NPWR00001_00/2", "a trophy the network does not know takes the console's icon");
assert.equal(list[3].console, undefined, "a trophy of an add-on the console's file lacks");
assert.deepEqual(mergeTrophies("NPWR00009_00", [{ id: 0, grade: "bronze", earned: true }], null, "").map((t) => t.where), ["console"]);
console.log("psn-demo: all checks passed");
