// Syntax check for the inline <script> blocks of web/index.html: each block goes through `node --check`.
// Usage: node .github/scripts/check-web-script.mjs [web/index.html]
import { readFileSync, writeFileSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { spawnSync } from "node:child_process";

const file = process.argv[2] || "web/index.html";
const html = readFileSync(file, "utf8");
const blocks = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((m) => m[1]);
if (blocks.length === 0) {
  console.error(`${file}: no inline <script> found`);
  process.exit(1);
}
const dir = mkdtempSync(join(tmpdir(), "web-script-"));
let failed = false;
blocks.forEach((code, i) => {
  const js = join(dir, `script-${i}.js`);
  writeFileSync(js, code);
  const r = spawnSync(process.execPath, ["--check", js], { stdio: "inherit" });
  if (r.status !== 0) failed = true;
});
rmSync(dir, { recursive: true, force: true });
console.log(`${file}: ${blocks.length} script block(s) ${failed ? "FAILED" : "ok"}`);
process.exit(failed ? 1 : 0);
