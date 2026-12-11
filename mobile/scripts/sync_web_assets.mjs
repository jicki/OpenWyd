#!/usr/bin/env node
/**
 * Sync prepared OpenWyd WASM web site (with index.html) + original mobile touch UI
 * into mobile/www for Capacitor Android/iOS packaging.
 */

import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, "../..");
const defaultSiteDir = path.join(repoRoot, "webclient/client-wasm/build/site");
const defaultPagesDir = path.join(repoRoot, "webclient/client-wasm/build/pages");
const mobileUiSrc = path.join(repoRoot, "webclient/mobile-ui");
const destDir = path.join(repoRoot, "mobile/www");

function copyRecursive(src, dst) {
  fs.mkdirSync(dst, { recursive: true });
  for (const entry of fs.readdirSync(src, { withFileTypes: true })) {
    const s = path.join(src, entry.name);
    const d = path.join(dst, entry.name);
    if (entry.isDirectory()) {
      if (entry.name === "test") continue;
      copyRecursive(s, d);
    } else if (entry.isFile()) {
      fs.copyFileSync(s, d);
    }
  }
}

export function syncMobileWebAssets({ sourceDir = null, targetDir = destDir } = {}) {
  const chosenSrc =
    sourceDir ||
    (fs.existsSync(defaultSiteDir)
      ? defaultSiteDir
      : fs.existsSync(defaultPagesDir)
        ? defaultPagesDir
        : null);

  if (!chosenSrc || !fs.existsSync(chosenSrc)) {
    throw new Error(
      `No prepared site found. Run prepare_pages_site.py (expected ${defaultSiteDir} or ${defaultPagesDir}).`,
    );
  }
  if (!fs.existsSync(path.join(chosenSrc, "index.html"))) {
    throw new Error(
      `Source directory ${chosenSrc} is missing index.html. Run prepare_pages_site.py instead of copying raw build/link.`,
    );
  }

  fs.rmSync(targetDir, { recursive: true, force: true });
  copyRecursive(chosenSrc, targetDir);
  if (fs.existsSync(mobileUiSrc)) {
    copyRecursive(mobileUiSrc, path.join(targetDir, "mobile-ui"));
  }
  return { sourceDir: chosenSrc, targetDir };
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const res = syncMobileWebAssets();
  console.log(`[mobile-sync] synced ${res.sourceDir} -> ${res.targetDir}`);
}
