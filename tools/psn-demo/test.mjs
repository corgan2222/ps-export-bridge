// Checks how console and network data are joined, without a network: node test.mjs
import assert from "node:assert/strict";
import { merge, seconds } from "./server.mjs";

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
console.log("psn-demo: all checks passed");
