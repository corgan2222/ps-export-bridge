// The cards' one rule for lists (listed() in homeassistant/ps5-cards.js): only the ticked ones, or all but them.
//   node tests/test_cards_listed.js
const fs = require("fs");
const path = require("path");
const assert = require("assert");

const src = fs.readFileSync(path.join(__dirname, "..", "homeassistant", "ps5-cards.js"), "utf8");
const body = src.match(/function listed\(cfg, list, value, empty\) \{[\s\S]*?\n\}/)[0];
const listed = new Function(`${body}; return listed;`)();

assert.strictEqual(listed({}, "games", "a"), true, "an empty list lets everything pass");
assert.strictEqual(listed({}, "sections", "history", false), false, "unless the card says otherwise");
assert.strictEqual(listed({ games: ["a"] }, "games", "a"), true, "only: a ticked one passes");
assert.strictEqual(listed({ games: ["a"] }, "games", "b"), false, "only: the rest does not");
assert.strictEqual(listed({ games: ["a"], games_mode: "except" }, "games", "a"), false, "except: a ticked one is left out");
assert.strictEqual(listed({ games: ["a"], games_mode: "except" }, "games", "b"), true, "except: the rest passes");
console.log("listed: ok");
