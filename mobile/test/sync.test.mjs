import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { syncMobileWebAssets } from "../scripts/sync_web_assets.mjs";

test("syncMobileWebAssets refuses raw link directory without index.html and copies prepared site cleanly", () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "openwyd-mobile-sync-"));
  try {
    const rawLink = path.join(tmpDir, "raw-link");
    const goodSite = path.join(tmpDir, "site");
    const outWww = path.join(tmpDir, "www");
    fs.mkdirSync(rawLink, { recursive: true });
    fs.writeFileSync(path.join(rawLink, "startup_harness.html"), "<html></html>");

    assert.throws(
      () => syncMobileWebAssets({ sourceDir: rawLink, targetDir: outWww }),
      /index\.html/,
    );

    fs.mkdirSync(goodSite, { recursive: true });
    fs.writeFileSync(path.join(goodSite, "index.html"), "<!doctype html>");
    fs.writeFileSync(path.join(goodSite, "startup_harness.html"), "<!doctype html>");
    const res = syncMobileWebAssets({ sourceDir: goodSite, targetDir: outWww });
    assert.equal(res.targetDir, outWww);
    assert.equal(fs.existsSync(path.join(outWww, "index.html")), true);
    assert.equal(fs.existsSync(path.join(outWww, "mobile-ui/index.mjs")), true);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
